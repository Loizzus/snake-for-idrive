/* Snake on a BMW NBT Evo head unit: ties the game to the display, the iDrive controller and the car. */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "../common/link.h"
#include "audio.h"
#include "carbus.h"
#include "display.h"
#include "draw.h"
#include "game.h"
#include "most.h"
#include "sfx.h"
#include "unpack.h"

#ifndef LOG_FILE
#define LOG_FILE "/dev/shmem/nbt-snake.log"
#endif
#define FRAME_MS 16
#define SAVE_EVERY_MS 60000     /* turning the car off ends the game without warning */
#define SAVE_MAGIC 0x31574C47u

enum { EXIT_FAILED = 1, EXIT_NO_DISPLAY = 4 };          /* the menu page explains these */

/* ---- settings: snake.conf in the home folder ---- */

static struct { int degrees, invert; } conf = { 15, 0 };

/* A person may have written anything into the file. */
static int yes(const char *value, int otherwise)
{
    static const char *const words[] = { "0", "off", "no", "false", "1", "on", "yes", "true" };
    for (int i = 0; i < 8; ++i) if (!strcasecmp(value, words[i])) return i > 3;
    return otherwise;
}

static void read_conf(const char *home)
{
    char path[512], line[400];
    snprintf(path, sizeof path, "%s/snake.conf", home);
    FILE *f = fopen(path, "r");
    if (!f) return;
    while (fgets(line, sizeof line, f)) {
        char *value = strchr(line, '=');
        for (int c = 0; !strchr(line, '\n') && c != '\n' && c != EOF;) c = fgetc(f);     /* the rest of a line too long */
        line[strcspn(line, "\r\n")] = 0;
        if (line[0] == '#' || !value) continue;
        *value++ = 0;
        if (!strcmp(line, "TURN_DEGREES") && atoi(value) >= 5 && atoi(value) <= 45) conf.degrees = atoi(value);
        else if (!strcmp(line, "INVERT_TURN")) conf.invert = yes(value, conf.invert);
        else fprintf(stderr, "snake.conf: ignored %s=%s\n", line, value);
    }
    fclose(f);
}

/* ---- what is kept: the best results, the choice of sound, and the game that was left ---- */

static char data_folder[430];
static struct { int score, length, sound; } best;
static struct save { uint32_t magic, size, sum; struct game game; } save;
struct game game;               /* this and view are not static: the tests look at them */

static const char *data_path(const char *name)
{
    static char path[2][460];
    static int i;
    i ^= 1;
    snprintf(path[i], sizeof path[i], "%s/%s", data_folder, name);
    return path[i];
}

/* Written beside the old one and then put in its place: the car may lose power at any moment. */
static void write_file(const char *name, const void *data, size_t size)
{
    char fresh[40];
    snprintf(fresh, sizeof fresh, "%s.new", name);
    FILE *f = fopen(data_path(fresh), "wb");
    int bad = !f || fwrite(data, 1, size, f) != size;
    if (f && fclose(f)) bad = 1;
    if (bad || rename(data_path(fresh), data_path(name))) fprintf(stderr, "cannot write %s (errno %d)\n", name, errno);
}

static void load_best(void)
{
    int score, length, sound;
    FILE *f = fopen(data_path("best"), "r");
    if (f && fscanf(f, "%d %d %d", &score, &length, &sound) == 3 && score >= 0 && length >= 0) {
        best.score = score;
        best.length = length;
        best.sound = sound == 1;
    }
    if (f) fclose(f);
}

static void keep_best(void)
{
    char text[64];
    int n = snprintf(text, sizeof text, "%d %d %d\n", best.score, best.length, best.sound);
    write_file("best", text, (size_t)n);
}

static uint32_t sum_of(const struct game *g)
{
    const uint8_t *p = (const uint8_t *)g;
    uint32_t sum = 2166136261u;
    for (size_t i = 0; i < sizeof *g; ++i) sum = (sum ^ p[i]) * 16777619u;
    return sum;
}

static void save_game(void)
{
    save.magic = SAVE_MAGIC;
    save.size = sizeof game;
    save.sum = sum_of(&game);
    save.game = game;
    write_file("game", &save, sizeof save);
}

static int load_game(void)
{
    FILE *f = fopen(data_path("game"), "rb");
    if (!f) return 0;
    int good = fread(&save, 1, sizeof save, f) == sizeof save && save.magic == SAVE_MAGIC && save.size == sizeof game &&
               save.sum == sum_of(&save.game) && game_valid(&save.game);
    fclose(f);
    if (!good) fprintf(stderr, "the saved game cannot be used\n");
    for (int k = 0; good && k < SNAKES; ++k) save.game.snake[k].colour = k;    /* older versions gave several the same */
    return good;
}

/* ---- the car: messages arrive on the MOST thread, the game reads them on its own ---- */

static pthread_mutex_t lock;
static struct carbus bus;
static struct input_event inputs[64];
static unsigned input_count;
static volatile sig_atomic_t stop;
static int keys_file = -1;
static const char *volatile blocked = NULL;
static int child;
static uint32_t started;

static uint32_t now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)t.tv_sec * 1000u + (uint32_t)(t.tv_nsec / 1000000);
}

static void add_input(struct input_event e)
{
    if (input_count < sizeof inputs / sizeof inputs[0]) inputs[input_count++] = e;
    else inputs[input_count - 1].kind = IN_RELEASE_ALL;     /* events were lost: let go of everything */
}

static void write_keys(uint32_t at)
{
    struct link_keys k = { LINK_MAGIC, at };
    if (keys_file < 0) return;
    lseek(keys_file, 0, SEEK_SET);
    if (write(keys_file, &k, sizeof k) != sizeof k) fprintf(stderr, "cannot reach the menu page\n");
}

/* iDrive acts on these buttons as well and leaves the game's page. The menu page goes straight back when it sees here that
 * the press was meant for the game, and ends the game when it was not: BACK, and whoever wants the map or the radio. */
static void tell_menu_page(enum input_kind kind)
{
    if (kind == IN_OPTION || kind == IN_LEFT) write_keys(blocked ? 0 : now_ms() | 1);
    else if (kind >= IN_NAV) {
        write_keys(0);
        if (kind == IN_LEAVE && keys_file < 0) stop = 1;    /* started from a shell: no menu page will end the game */
    }
}

/* iDrive may answer a change of the sound source with a screen of its own. That is no reason to end the game either. */
static void on_sound_switch(void) { if (!stop && !blocked) write_keys(now_ms() | 1); }

static void on_message(uint8_t fblock, uint8_t inst, uint16_t fkt, uint8_t op, const uint8_t *d, size_t n)
{
    struct input_event e[CARBUS_EVENTS];
    pthread_mutex_lock(&lock);
    int count = carbus_message(&bus, fblock, inst, fkt, op, d, n, e);
    for (int i = 0; i < count; ++i) add_input(e[i]);
    pthread_mutex_unlock(&lock);
    for (int i = 0; i < count; ++i) if (e[i].value) tell_menu_page(e[i].kind);
}

static void on_link(int up)
{
    struct input_event release = { IN_RELEASE_ALL, 0 };
    pthread_mutex_lock(&lock);
    if (!up) { bus.push = bus.tilt = bus.keys = 0; bus.pos_new = bus.pos_old = -1; }
    add_input(release);
    pthread_mutex_unlock(&lock);
}

static void on_signal(int sig) { (void)sig; stop = 1; }

/* ---- the game's course ---- */

struct view view;
static int held, turned, pushed, optioned, tilted_up, tilted_down;    /* what the controller brought since the last picture */
static uint32_t page_since, saved_at;
static int saved, rival_ticks;

static void take_inputs(int use)
{
    struct input_event batch[sizeof inputs / sizeof inputs[0]];
    pthread_mutex_lock(&lock);
    unsigned count = input_count;
    memcpy(batch, inputs, count * sizeof batch[0]);
    input_count = 0;
    pthread_mutex_unlock(&lock);
    turned = pushed = optioned = tilted_up = tilted_down = 0;
    for (unsigned i = 0; i < count; ++i) {
        struct input_event e = batch[i];
        if (e.kind == IN_ROTATE) turned += e.value;
        else if (e.kind == IN_PUSH) { held = e.value; pushed |= e.value; }
        else if (e.kind == IN_OPTION) optioned |= e.value;
        else if (e.kind == IN_UP) tilted_up |= e.value;
        else if (e.kind == IN_DOWN) tilted_down |= e.value;
        else if (e.kind == IN_RELEASE_ALL) held = 0;
    }
    if (!use) held = turned = pushed = optioned = tilted_up = tilted_down = 0;
}

static void go(enum page page)
{
    view.page = page;
    page_since = now_ms();
    held = 0;                   /* the push that brought us here is not a boost */
}

static void start_new(void)
{
    remove(data_path("game"));
    saved = 0;
    game_new(&game, now_ms() * 2654435761u ^ (uint32_t)game.random, 0);
    draw_cut(&game);
    rival_ticks = 0;
    saved_at = now_ms();
    go(PAGE_PLAY);
}

static void count_down(void)
{
    view.number = 0;
    go(PAGE_COUNT);
}

/* Into the state in which the game can be left, or can wait for the car. */
static void set_aside(void)
{
    if (view.page != PAGE_PLAY && view.page != PAGE_COUNT) return;
    save_game();
    saved = 1;
    go(PAGE_PAUSE);
}

static void died(void)
{
    remove(data_path("game"));
    saved = 0;
    view.new_best = best.score && game.score > best.score;
    if (game.score > best.score) best.score = game.score;
    if (game.longest > best.length) best.length = game.longest;
    keep_best();
    go(PAGE_DEAD);
}

static void play(int ticks)
{
    if (turned) game_steer(&game, turned * (conf.invert ? -1 : 1) * conf.degrees * (3.14159265f / 180));
    for (int i = 0; i < ticks; ++i) {
        int said = game_step(&game, held);
        if (said & SAID_RIVAL) { rival_ticks = 2 * TICKS; sfx_play(SFX_RIVAL); }
        else if (said & SAID_EAT) sfx_play(SFX_EAT);
        if (rival_ticks) --rival_ticks;
        if (said & SAID_DEAD) { sfx_play(SFX_DEAD); died(); break; }
    }
    if (view.page == PAGE_PLAY && now_ms() - saved_at > SAVE_EVERY_MS) { saved_at = now_ms(); save_game(); saved = 1; }
}

static void step(int ticks)
{
    uint32_t here = now_ms() - page_since;
    switch (view.page) {
    case PAGE_TITLE:
        for (int i = 0; i < ticks; ++i) game_step(&game, 0);
        if (tilted_up) { best.sound = !best.sound; keep_best(); }
        if (pushed && saved) { game = save.game; draw_cut(&game); count_down(); }
        else if (pushed || (saved && tilted_down)) start_new();
        break;
    case PAGE_COUNT: {
        int number = 3 - (int)(here / 700);
        if (turned) game_steer(&game, turned * (conf.invert ? -1 : 1) * conf.degrees * (3.14159265f / 180));
        if (number != view.number) sfx_play(number > 0 ? SFX_COUNT : SFX_GO);
        view.number = number;
        if (number <= 0) { int down = held; go(PAGE_PLAY); held = down; saved_at = now_ms(); }
        break;
    }
    case PAGE_PLAY:
        if (optioned) set_aside(); else play(ticks);
        break;
    case PAGE_DEAD:             /* the others go on */
        for (int i = 0; i < ticks; ++i) game_step(&game, 0);
        if (pushed && here > 900) start_new();          /* not by the push for more speed that was still held */
        break;
    case PAGE_PAUSE:
        if (pushed || optioned) count_down();
        break;
    }
}

static void start_log(void)
{
    int fd = child ? creat(LOG_FILE, 0644) : -1;
    if (fd < 0) return;
    dup2(fd, 2);
    close(fd);
}

/* For snake.sh, which runs each part on its own: one that crashes must not hide the others. */
static int check(const char *part)
{
    int bad = 0;
    printf("%s ...\n", part);
    fflush(stdout);
    if (!strcmp(part, "display")) bad = display_check();
    else if (!strcmp(part, "controller")) bad = most_check();
    else if (!strcmp(part, "sound")) bad = audio_check();
    else if (strcmp(part, "program")) return 2;
    if (!bad) printf("%s: ok\n", part);
    return bad ? EXIT_FAILED : 0;
}

/* 0, or -1 when the display is lost. */
static int run(pid_t parent)
{
    const char *shown = NULL;
    uint32_t last = now_ms(), frames = 0, drawing = 0, left = 0;
    while (!stop && (!child || getppid() == parent)) {
        uint32_t begun = now_ms();
        audio_want(best.sound && !blocked);
        if (blocked) {
            set_aside();
            take_inputs(0);
            sfx_boost(0);
            if (shown != blocked) draw_message(blocked, saved ? "Your game is saved. Press BACK to leave" : "Press BACK to leave");
            shown = blocked;
            draw_copy(display_frame());
            if (display_post()) return -1;
            usleep(100000);
            last = now_ms();
            left = 0;
            continue;
        }
        shown = NULL;
        take_inputs(1);
        left += (begun - last) * TICKS;         /* in 1/1000 of a step */
        last = begun;
        int ticks = (int)(left / 1000);
        left %= 1000;
        step(ticks > 6 ? 6 : ticks);            /* after a hitch, rather slow than a leap */
        sfx_boost(view.page == PAGE_PLAY && game.snake[0].boost);
        view.saved = saved;
        view.best_score = best.score;
        view.best_length = best.length;
        view.sound = best.sound;
        view.silent = !most_messages() && begun - started > 9000;
        view.score_shown = rival_ticks;
        draw_scene(&game, &view);
        draw_copy(display_frame());
        if (display_post()) return -1;
        uint32_t took = now_ms() - begun;
        drawing += took;
        if (++frames == 600) fprintf(stderr, "speed: %u ms for a picture\n", drawing / frames);
        if (took < FRAME_MS) usleep((FRAME_MS - took) * 1000);
    }
    fprintf(stderr, "leaving: %s\n", stop ? "asked to" : "iDrive is gone");
    return 0;
}

int main(int argc, char **argv)
{
    static char home[400];
    const char *slash = strrchr(argv[0], '/');
    if (argc == 3 && !strcmp(argv[1], "--unpack")) return unpack(argv[0], argv[2]);
    if (argc == 3 && !strcmp(argv[1], "--check")) return check(argv[2]);
    snprintf(home, sizeof home, "%.*s", slash ? (int)(slash - argv[0]) : 1, slash ? argv[0] : ".");
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--child")) child = 1;     /* started by the menu page */
        else if (!strcmp(argv[i], "--home") && i + 1 < argc) snprintf(home, sizeof home, "%s", argv[++i]);
        else { fprintf(stderr, "usage: %s [--home DIR]\n", argv[0]); return 2; }
    }
    start_log();
    mkdir(home, 0755);
    read_conf(home);
    snprintf(data_folder, sizeof data_folder, "%s/data", home);
    mkdir(data_folder, 0755);
    load_best();

    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);
    signal(SIGHUP, on_signal);
    signal(SIGPIPE, SIG_IGN);
    pid_t parent = getppid();
    started = now_ms();
    if (child) {
        keys_file = creat(LINK_KEYS_FILE, 0644);
    }
    pthread_mutex_init(&lock, NULL);
    carbus_init(&bus);
    game_init();
    if (most_start(on_message, on_link)) fprintf(stderr, "the iDrive controller will not work\n");
    if (display_open()) return EXIT_NO_DISPLAY;
    struct frame f = display_frame();
    if (draw_init(f.width, f.height)) { display_close(); return EXIT_NO_DISPLAY; }

    saved = load_game();
    game_new(&game, started * 2654435761u, 1);          /* plays by itself behind the title */
    draw_cut(&game);
    go(PAGE_TITLE);
    audio_want(0);
    audio_start(sfx_render, on_sound_switch);
    int lost = run(parent);

    audio_end();
    display_close();            /* at once, for the camera or whatever comes next */
    set_aside();
    most_report();
    audio_wait_end();
    return lost ? EXIT_FAILED : 0;
}
