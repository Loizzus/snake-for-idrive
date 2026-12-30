// Snake's page in iDrive, under My Vehicle. Opening the page starts the game in a process of its own, leaving it ends the
// game. While it runs, the page passes on the gear and the speed that iDrive publishes ("CDS").
// iDrive loads this at every boot, so nothing happens here before the page is opened for the first time.
//
// The plugin interface and the way of starting a worker follow ID6 Apps' road_jet.cpp, plugin_factory.h and
// diagnostic_worker.h: MIT License, Copyright (c) 2026 ID6 Apps contributors (see THIRD-PARTY.md).
#include "bmw_list.h"
#include "../common/link.h"

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

// Where the program is, and the folder for its settings and saved games: installed from the NBTApps store, or by package/snake.sh.
#define STORE_ID "com.github.loizzus.snake"      // as in package/store.json
#define STORE "/var/opt/nbtapp"
#define FOLDER "/var/opt/nbt-snake"

struct PluginAppInfo {
    unsigned abiVersion;
    const char* name;
    const char* vendor;
    unsigned interfaceVersion;
    bmw::PluginApp* (*create)(bmw::IDispatcher&, const char*, const bmw::Bundle&, const bmw::Bundle&);
    void (*destroy)(bmw::PluginApp*);
};
#ifdef __arm__
typedef char check_info[sizeof(PluginAppInfo) == 24 ? 1 : -1];
typedef char check_app[sizeof(bmw::PluginApp) == 352 ? 1 : -1];
#endif

namespace {

const struct Place { const char *program, *home; } kPlaces[2] = {
    {STORE "/apps/" STORE_ID "/nbt-snake", STORE "/data/" STORE_ID}, {FOLDER "/nbt-snake", FOLDER}};
const unsigned kPoll = 0x534E4B45u;
const unsigned kPage = 100, kText = 52, kBackToPage = 60;   // Snake.xml
const unsigned kPollMs = 100;
const unsigned kDecideMs = 400;         // a lost page and the button that caused it arrive in either order
const unsigned kPressMs = 2000;         // a button this recent explains why iDrive left the page
// iDrive refuses to go back during a burst of buttons and while something opens, and hears no more than about ten requests
// from a page that is not shown. So: ask at once, then slowly.
const unsigned kReturnMs = 7000;
const unsigned kRetryMs = 900;
// OPTION opens a panel over the page, which stays visible under it and only loses the focus. It takes longer to go away.
const unsigned kPanelPressMs = 6000, kPanelReturnMs = 20000;
const unsigned kFocus = 1, kVisible = 11;       // what iDrive reports of a page
const unsigned kStopMs = 9000;          // for saving the game and giving the radio back; then the process is ended by force

unsigned now_ms() {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000u + static_cast<unsigned>(t.tv_nsec) / 1000000u;
}

// The number after "key": in {"steeringWheel":{"angle":-12.5}}, times scale. The text is UTF-16.
int field(const unsigned short* text, const char* key, int scale) {
    char s[200];
    unsigned n = 0;
    for (; text && text[n] && n < sizeof s - 1; ++n) s[n] = text[n] < 128 ? static_cast<char>(text[n]) : '?';
    s[n] = 0;
    const size_t length = strlen(key);
    for (const char* p = s; (p = strstr(p, key)) != 0; p += length) {
        if (p == s || p[-1] != '"' || p[length] != '"') continue;
        const char* v = p + length + 1;
        while (*v == ' ' || *v == ':') ++v;
        const bool negative = *v == '-';
        if (negative) ++v;
        if (*v < '0' || *v > '9') continue;     // an object of the same name: its field comes next
        int value = 0;
        for (; *v >= '0' && *v <= '9' && value < 100000; ++v) value = value * 10 + (*v - '0');
        value *= scale;
        if (*v == '.') for (int unit = scale / 10; ++v, *v >= '0' && *v <= '9' && unit; unit /= 10) value += (*v - '0') * unit;
        return negative ? -value : value;
    }
    return UNKNOWN;
}

// iDrive's car data calls. Looked up at run time, so that a firmware without them still loads the page.
typedef bmw::BasicString<unsigned short> WideText;
struct CarHandler { void* object; bool (*call)(void*, const WideText&); };
typedef void (*Subscribe)(bmw::PluginApp*, bmw::BasicString<char>&, unsigned, const CarHandler&);
typedef void (*Request)(bmw::PluginApp*, bmw::BasicString<char>&, const CarHandler&);

}  // namespace

class Snake : public bmw::PluginApp {
    pid_t child_;
    bool focused_, visible_, away_, wanted_, stopping_, subscribed_, polling_;
    unsigned lost_at_, asked_at_, stop_at_;
    int car_file_, keys_file_, log_file_;
    unsigned log_lines_;
    const char* text_;
    link_car car_;

    void note(const char* what, unsigned value) {
        char line[80];
        if (log_file_ < 0 || log_lines_ >= 400) return;         // it lives in memory
        ++log_lines_;
        const int n = snprintf(line, sizeof line, "%u page: %s %u\n", now_ms(), what, value);
        if (write(log_file_, line, n) < 0) {}
    }

    void show(const char* text) {
        if (text == text_) return;
        text_ = text;
        updateModel(kText, bmw::BasicString<char>(text));
    }

    void poll() {
        if (polling_) return;
        polling_ = true;
        bmw::Parcel data;
        data.writeUInt32(kPoll);
        post(bmw::Message(0x40000003u, data), kPollMs);
    }

    void send() {
        if (car_file_ < 0) return;
        lseek(car_file_, 0, SEEK_SET);
        if (write(car_file_, &car_, sizeof car_) < 0) return;   // the game then keeps the last values
    }

    void set(int32_t link_car::*member, int value) {
        if (car_.*member == value) return;
        car_.*member = value;
        if (child_ > 0) send();
    }

    static const unsigned short* raw(const WideText& t) { return *reinterpret_cast<const unsigned short* const*>(&t); }
    static Snake* self(void* p) { return static_cast<Snake*>(p); }
    static bool onGear(void* p, const WideText& t) {
        const int v = field(raw(t), "gear", 1);
        self(p)->set(&link_car::gear, v >= 1 && v <= 14 ? v : UNKNOWN);
        return true;
    }
    static bool onSpeed(void* p, const WideText& t) {
        const int v = field(raw(t), "speedActual", 1);
        self(p)->set(&link_car::speed, v >= 0 && v < 500 ? v : UNKNOWN);
        return true;
    }

    void subscribe() {
        static const struct { const char* name; bool (*call)(void*, const WideText&); } wanted[] = {
            {"driving.gear", onGear}, {"driving.speedActual", onSpeed}
        };
        if (subscribed_) return;
        subscribed_ = true;
        void* framework = dlopen("libAppFramework.A.so", RTLD_NOW);
        if (!framework) return;
        const Subscribe subscribe = reinterpret_cast<Subscribe>(dlsym(framework,
            "_ZN3bmw9PluginApp33cdsAddPropertyChangedEventHandlerERNS_11BasicStringIcEEjRKNS_8DelegateIbRKNS1_ItEEvvvEE"));
        const Request request = reinterpret_cast<Request>(dlsym(framework,
            "_ZN3bmw9PluginApp19cdsGetPropertyAsyncERNS_11BasicStringIcEERKNS_8DelegateIbRKNS1_ItEEvvvEE"));
        for (unsigned i = 0; i < sizeof wanted / sizeof wanted[0]; ++i) {
            bmw::BasicString<char> name(wanted[i].name);
            const CarHandler handler = {this, wanted[i].call};
            if (subscribe) subscribe(this, name, 0, handler);
            if (request) request(this, name, handler);      // the value now, not only its next change
        }
    }

    void launch() {
        close_files();
        car_file_ = creat(LINK_CAR_FILE, 0644);
        if (car_file_ >= 0) fcntl(car_file_, F_SETFD, FD_CLOEXEC);
        send();
        const link_keys none = {LINK_MAGIC, 0};
        const int fresh = creat(LINK_KEYS_FILE, 0644);
        if (fresh >= 0) {
            if (write(fresh, &none, sizeof none) < 0) {}
            close(fresh);
        }
        keys_file_ = open(LINK_KEYS_FILE, O_RDONLY);
        if (keys_file_ >= 0) fcntl(keys_file_, F_SETFD, FD_CLOEXEC);

        if (log_file_ >= 0) close(log_file_);
        log_lines_ = 0;
        log_file_ = creat(LINK_PAGE_LOG, 0644);
        if (log_file_ >= 0) fcntl(log_file_, F_SETFD, FD_CLOEXEC);
        note("opened", 0);

        const int null = open("/dev/null", O_RDWR);
        if (null < 0) { show("Snake could not be started."); return; }
        const int files[3] = {null, null, null};
        struct inheritance flags;
        memset(&flags, 0, sizeof flags);
        flags.flags = SPAWN_SETSIGDEF | SPAWN_SETSIGMASK;
        sigfillset(&flags.sigdefault);
        sigemptyset(&flags.sigmask);
        const Place& place = kPlaces[access(kPlaces[0].program, R_OK) != 0];
        const char* args[] = {place.program, "--child", "--home", place.home, 0};
        const char* environment[] = {"LD_LIBRARY_PATH=" CAR_LIBRARIES, "GRAPHICS_ROOT=" CAR_GRAPHICS, 0};
        child_ = spawn(place.program, 3, files, &flags, const_cast<char* const*>(args), const_cast<char* const*>(environment));
        close(null);
        stopping_ = false;
        show(child_ > 0 ? "Starting..." : "Snake could not be started. Is the program still installed?");
    }

    void close_files() {
        if (car_file_ >= 0) close(car_file_);
        if (keys_file_ >= 0) close(keys_file_);
        car_file_ = keys_file_ = -1;
    }

    void end_game() {
        if (child_ <= 0 || stopping_) return;
        stopping_ = true;
        stop_at_ = now_ms();
        note("ending the game", 0);
        kill(child_, SIGTERM);
    }

    // The button that took iDrive away from the page: was it pressed for the game? BACK says no at any time.
    bool pressed_for_game() const {
        link_keys k;
        if (keys_file_ < 0) return false;
        lseek(keys_file_, 0, SEEK_SET);
        return read(keys_file_, &k, sizeof k) == static_cast<ssize_t>(sizeof k) && k.magic == LINK_MAGIC && k.game_key_ms &&
               static_cast<int>(lost_at_ - k.game_key_ms) < static_cast<int>(visible_ ? kPanelPressMs : kPressMs);     // or after it
    }

    void reap() {
        int status = 0;
        if (child_ <= 0) return;
        const pid_t ended = waitpid(child_, &status, WNOHANG);
        if (ended == 0 || (ended < 0 && errno == EINTR)) return;
        child_ = -1;
        close_files();
        wanted_ = wanted_ && stopping_;         // opened again while the last game was still saving: start another
        if (ended > 0 && WIFEXITED(status) && WEXITSTATUS(status) == 0) show("Snake has ended. Open this page again to play.");
        else if (ended > 0 && WIFEXITED(status) && WEXITSTATUS(status) == 4) show("Snake could not open the display.");
        else show("Snake stopped with an error. See /dev/shmem/nbt-snake.log.");
    }

    void look_after() {
        const unsigned now = now_ms();
        reap();
        if (child_ > 0 && stopping_) {
            if (now - stop_at_ > kStopMs) { kill(child_, SIGKILL); stop_at_ = now; }
        } else if (child_ > 0 && away_) {
            const unsigned away = now - lost_at_;
            if (away < (visible_ ? kPanelReturnMs : kReturnMs) && pressed_for_game()) {
                if (now - asked_at_ >= kRetryMs) { asked_at_ = now; note("asking to come back after ms", away); triggerEvent(kBackToPage); }
            } else if (away >= kDecideMs) {
                wanted_ = false;
                end_game();
            }
        } else if (child_ <= 0 && focused_ && wanted_) {
            launch();
        }
        if (child_ > 0) poll();
    }

    bool visible(const bmw::Parcel& event) {
        bool now;
        if (!event.readBool(now)) return true;
        visible_ = now;
        note("visible", now);
        return true;
    }

    bool focus(const bmw::Parcel& event) {
        bool now;
        if (!event.readBool(now) || now == focused_) return true;
        focused_ = now;
        note("focus", now);
        if (now) {
            away_ = false;
            if (child_ > 0 && !stopping_) return true;      // back from a button that was meant for the game
            wanted_ = true;
            subscribe();
        } else {
            away_ = true;
            lost_at_ = now_ms();
            asked_at_ = lost_at_ - kRetryMs;
        }
        look_after();
        return true;
    }

public:
    Snake(bmw::IDispatcher& d, bmw::BasicString<char> name, unsigned major, unsigned minor, bmw::RHMIInterfaceVersion version,
         const bmw::Bundle& config, const bmw::Bundle& resources)
        : PluginApp(d, name, major, minor, version, config, resources), child_(-1), focused_(false), visible_(false), away_(false), wanted_(false),
          stopping_(false), subscribed_(false), polling_(false), lost_at_(0), asked_at_(0), stop_at_(0), car_file_(-1),
          keys_file_(-1), log_file_(-1), log_lines_(0), text_(0) {
        const link_car nothing = {LINK_MAGIC, UNKNOWN, UNKNOWN};
        car_ = nothing;
    }
    virtual ~Snake() { end_game(); close_files(); if (log_file_ >= 0) close(log_file_); }
    virtual bool onFinalize() { end_game(); return true; }

    virtual bool onInit() {
        typedef bmw::Delegate<bool, const bmw::Parcel&> Action;
        Action action;
        action.m_obj = this;
        action.m_exec = &Action::execImpl<Snake, &Snake::focus>;
        addHandler(kPage, kFocus, action);
        action.m_exec = &Action::execImpl<Snake, &Snake::visible>;
        addHandler(kPage, kVisible, action);
        return true;
    }

    virtual bool invokeDataUpdate(unsigned key, const bmw::Parcel& data) {
        if (key != kPoll) return PluginApp::invokeDataUpdate(key, data);
        polling_ = false;
        look_after();
        return true;
    }
};

static bmw::PluginApp* create(bmw::IDispatcher& dispatcher, const char* name, const bmw::Bundle& config,
                              const bmw::Bundle& resources) {
    const bmw::RHMIInterfaceVersion version = {1};
    return new Snake(dispatcher, bmw::BasicString<char>(name), 1u, 0u, version, config, resources);
}
static void destroy(bmw::PluginApp* app) { delete app; }

extern "C" __attribute__((visibility("default"))) PluginAppInfo pluginAppInfo;
PluginAppInfo pluginAppInfo = {1, "Snake", "nbt-snake", 1, create, destroy};
