// The menu page's own code against a pretend iDrive: focus, buttons that make iDrive leave, crashes and slow saves.
#include <map>
#include <string>
#include <vector>
#include <stdio.h>
#include <stdlib.h>
static std::map<std::string, void*> symbols;
static void* fake_dlsym(void*, const char* n) { return symbols.count(n) ? symbols[n] : 0; }
static unsigned clock_ms = 100000;
#include <dlfcn.h>
#include <signal.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
static int fake_clock(int, struct timespec* t) { t->tv_sec = clock_ms / 1000; t->tv_nsec = clock_ms % 1000 * 1000000; return 0; }
static std::vector<std::pair<pid_t, int> > kills;
static int fake_kill(pid_t p, int s) { kills.push_back(std::make_pair(p, s)); return 0; }
static bool child_ended; static int child_status;
static pid_t fake_waitpid(pid_t p, int* s, int) { if (!child_ended) return 0; *s = child_status; child_ended = false; return p; }
#define clock_gettime fake_clock
#define kill fake_kill
#define waitpid fake_waitpid
#undef dlopen
#undef dlsym
#define dlopen(a, b) ((void*)1)
#define dlsym fake_dlsym
static bool from_store;
static int fake_access(const char* path, int) { return from_store && strstr(path, "/nbtapp/apps/") ? 0 : -1; }
#define access fake_access
#include "../src/plugin/bmw_list.h"
namespace bmw {      // iDrive's strings
template <> BasicString<char>::BasicString(const char* s) : m_data(strdup(s)) {}
template <> BasicString<char>::BasicString(const BasicString& o) : m_data(strdup(o.m_data)) {}
template <> BasicString<char>::~BasicString() { free(m_data); }
template <> BasicString<unsigned short>::BasicString(const unsigned short* s) : m_data(const_cast<unsigned short*>(s)) {}
template <> BasicString<unsigned short>::~BasicString() {}
}
#include "../src/plugin/snake_plugin.cpp"

static int failures;
#define CHECK(x) do { if (!(x)) { printf("FAILED %s:%d %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)

static int spawned;
pid_t spawn(const char* path, int, const int*, const struct inheritance*, char* const* argv, char* const*) {
    CHECK(!strcmp(path, from_store ? "/var/opt/nbtapp/apps/com.github.loizzus.snake/nbt-snake" : "/var/opt/nbt-snake/nbt-snake") && !strcmp(path, argv[0]));
    CHECK(!strcmp(argv[1], "--child") && !strcmp(argv[2], "--home") && !argv[4]);
    CHECK(!strcmp(argv[3], from_store ? "/var/opt/nbtapp/data/com.github.loizzus.snake" : "/var/opt/nbt-snake"));
    return 500 + ++spawned;
}

// ---- iDrive ----
static std::string shown;
static bool parcel_bool;
static std::vector<std::pair<unsigned, unsigned> > posted;      // when, generation of the post
static std::vector<unsigned> events;
static bmw::Delegate<bool, const bmw::Parcel&> focus_handler, visible_handler;
static std::map<std::string, CarHandler> car;
namespace bmw {
Parcel::Parcel() {}
Parcel::~Parcel() {}
bool Parcel::readBool(bool& b) const { b = parcel_bool; return true; }
void Parcel::writeUInt32(unsigned) {}
Message::Message(unsigned, const Parcel&) {}
Message::~Message() {}
PluginApp::PluginApp(IDispatcher&, BasicString<char>, unsigned, unsigned, RHMIInterfaceVersion, const Bundle&, const Bundle&) {}
PluginApp::~PluginApp() {}
void PluginApp::updateModel(unsigned id, const BasicString<char>& s) { CHECK(id == 52); shown = *reinterpret_cast<char* const*>(&s); }
void PluginApp::addHandler(unsigned state, unsigned event, const Delegate<bool, const Parcel&>& d) { CHECK(state == 100 && (event == 1 || event == 11)); (event == 1 ? focus_handler : visible_handler) = d; }
void PluginApp::triggerEvent(unsigned e) { events.push_back(e); }
void PluginApp::post(const Message&, unsigned delay) { posted.push_back(std::make_pair(clock_ms + delay, 0u)); }
bool PluginApp::start() { return true; } bool PluginApp::stop() { return true; } bool PluginApp::activate() { return true; }
bool PluginApp::deactivate() { return true; } bool PluginApp::init() { return true; } bool PluginApp::finalize() { return true; }
void PluginApp::post(const Message&) {} void PluginApp::post(Runnable*) {} void PluginApp::post(Runnable*, unsigned) {}
bool PluginApp::getName() const { return true; } bool PluginApp::getResourceFile(ResourceType::ResourceTypes) const { return true; }
bool PluginApp::getVersion(unsigned&, unsigned&, unsigned&) const { return true; } bool PluginApp::getRhmiVersion(RHMIInterfaceVersion&) const { return true; }
bool PluginApp::invokeCommand(unsigned, const Parcel&) { return true; } bool PluginApp::updateModel(unsigned, const Parcel&, unsigned char) { return true; }
bool PluginApp::handleEvent(unsigned, unsigned, const Parcel&) { return true; } bool PluginApp::invokeDataUpdate(unsigned, const Parcel&) { return true; }
bool PluginApp::requestDataValue(unsigned) { return true; } bool PluginApp::onError(unsigned, const BasicString<char>&) { return true; }
bool PluginApp::onInit() { return true; } bool PluginApp::onFinalize() { return true; } bool PluginApp::getCapabilities(const std::string&) { return true; }
bool PluginApp::onCheckAppAvailable() { return true; } bool PluginApp::handleMessage(const Message&) { return true; }
bool PluginApp::invokeCommandWithMap(unsigned, const Map<unsigned, Variant>&) { return true; } bool PluginApp::updateModelWithMap(unsigned, const Map<unsigned, Variant>&) { return true; }
bool PluginApp::handleEventWithMap(unsigned, unsigned, const Map<unsigned, Variant>&) { return true; }
bool PluginApp::invokeCDSUpdate(BasicString<char>&, BasicString<unsigned short>&) { return true; } bool PluginApp::invokeVoiceStateChanged(unsigned short) { return true; }
bool PluginApp::invokeAppManagerUpdate(const BasicString<char>&) { return true; } bool PluginApp::invokeSdsEvent(unsigned, const Map<unsigned, Variant>&) { return true; }
}
static void fake_subscribe(bmw::PluginApp*, bmw::BasicString<char>& n, unsigned, const CarHandler& h) { car[*reinterpret_cast<char**>(&n)] = h; }

static Snake* page;
static void focus(bool f) { parcel_bool = f; bmw::Parcel p; focus_handler.m_exec(focus_handler.m_obj, p); }
static void visible(bool v) { parcel_bool = v; bmw::Parcel p; visible_handler.m_exec(visible_handler.m_obj, p); }
static void pass(unsigned ms) {         // iDrive's message loop
    const unsigned end = clock_ms + ms;
    bmw::Parcel p;
    while (clock_ms < end) {
        clock_ms += 10;
        CHECK(posted.size() <= 1);      // one timer, never a growing number
        if (!posted.empty() && posted[0].first <= clock_ms) { posted.clear(); page->invokeDataUpdate(kPoll, p); }
    }
}
static void game_key(unsigned at) { const link_keys k = {LINK_MAGIC, at}; int f = open(LINK_KEYS_FILE, O_WRONLY); CHECK(pwrite(f, &k, sizeof k, 0) == sizeof k); close(f); }
static void ends(int status) { child_ended = true; child_status = status; }
static link_car sent() { link_car c; memset(&c, 0, sizeof c); int f = open(LINK_CAR_FILE, O_RDONLY); CHECK(read(f, &c, sizeof c) == sizeof c); close(f); return c; }
static void says(const char* property, const char* json) {
    static unsigned short wide[300];
    unsigned i = 0;
    for (; json[i]; ++i) wide[i] = json[i];
    wide[i] = 0;
    WideText t(wide);
    CHECK(car.count(property) == 1);
    car[property].call(car[property].object, t);
}

int main() {
    symbols["_ZN3bmw9PluginApp33cdsAddPropertyChangedEventHandlerERNS_11BasicStringIcEEjRKNS_8DelegateIbRKNS1_ItEEvvvEE"] = (void*)fake_subscribe;
    int none = 0;
    page = static_cast<Snake*>(pluginAppInfo.create(*(bmw::IDispatcher*)&none, "Snake", *(bmw::Bundle*)&none, *(bmw::Bundle*)&none));
    page->onInit();
    pass(1000);
    CHECK(!spawned && car.empty() && posted.empty());       // nothing at boot

    focus(true); CHECK(spawned == 1 && car.size() == 2);
    says("driving.gear", "{\"gear\":3}");
    says("driving.speedActual", "{\"speedActual\":0}");
    link_car c = sent();
    CHECK(c.magic == LINK_MAGIC && c.gear == 3 && c.speed == 0);
    says("driving.speedActual", "{\"speedActual\": 57.5}"); CHECK(sent().speed == 57);
    says("driving.gear", "{}"); CHECK(sent().gear == UNKNOWN);
    pass(5000); CHECK(kills.empty() && spawned == 1);

    // MEDIA: iDrive opens its media page, the press is reported just after. Back to the page, the game never stops.
    focus(false); pass(50); game_key(clock_ms); pass(150);
    CHECK(events.size() == 1 && events[0] == 60 && kills.empty());
    pass(900); CHECK(events.size() == 2);                   // refused so far: asked again, not constantly
    focus(true); pass(5000); CHECK(kills.empty() && spawned == 1 && events.size() == 2);

    // iDrive never comes back: give up and end the game rather than play over another page.
    focus(false); game_key(clock_ms); pass(6000); CHECK(kills.empty()); pass(1500); CHECK(events.size() <= 10 && kills.size() == 1 && kills[0].second == SIGTERM);
    ends(0); pass(300); CHECK(shown.find("has ended") != std::string::npos && posted.empty() && spawned == 1);

    // BACK: leaves. Opened again while the game is still saving: one start, after the old one has gone.
    kills.clear(); events.clear();
    focus(true); CHECK(spawned == 2); pass(1000);
    game_key(clock_ms); pass(100); game_key(0); focus(false); pass(600);
    CHECK(events.empty() && kills.size() == 1);
    focus(true); pass(500); CHECK(spawned == 2);
    ends(0); pass(200); CHECK(spawned == 3);

    // OPTION: a panel over the page, which stays visible. iDrive will not close it for ten seconds: the game goes on.
    kills.clear(); events.clear(); visible(true);
    game_key(clock_ms); pass(100); focus(false); pass(10000); CHECK(kills.empty() && events.size() >= 10 && events.size() <= 13);
    focus(true); pass(2000);
    // It closed too early and opens once more, 4 s after the press. BACK then ends the game even under the panel.
    game_key(clock_ms); focus(false); focus(true); pass(4000); events.clear(); focus(false); pass(300);
    CHECK(events.size() == 1 && kills.empty());
    game_key(0); pass(600); CHECK(kills.size() == 1);
    ends(0); pass(200); from_store = true; focus(true); pass(200); CHECK(spawned == 4); from_store = false;
    // A panel that comes up by itself, a warning perhaps, is no reason to stay.
    kills.clear(); events.clear(); pass(8000); focus(false); pass(600); CHECK(events.empty() && kills.size() == 1);
    ends(0); pass(200); focus(true); pass(200); CHECK(spawned == 5);
    visible(false);

    // A crash shows a message and is not restarted over and over.
    ends(SIGSEGV); pass(3000); CHECK(spawned == 5 && shown.find("error") != std::string::npos);
    focus(false); focus(true); CHECK(spawned == 6);
    ends(4 << 8); pass(200); CHECK(shown.find("display") != std::string::npos);

    // One that hangs is ended by force.
    kills.clear(); focus(false); focus(true); CHECK(spawned == 7); focus(false); pass(8000);
    CHECK(kills.size() == 1);           // still saving, and giving the radio back
    pass(4000);
    CHECK(kills.size() >= 2 && kills[0].second == SIGTERM && kills.back().second == SIGKILL);
    ends(SIGKILL); pass(200);
    kills.clear(); focus(true); page->onFinalize(); CHECK(kills.size() == 1 && kills[0].second == SIGTERM);
    pluginAppInfo.destroy(page); CHECK(kills.size() == 1);
    puts(failures ? "FAILED" : "ok   menu page");
    return failures != 0;
}
