/* Stands in for the head unit, so that the real game code runs on a PC: libscreen, the LayerManager, the DSI library and
 * its MOST messages. Follows a script (argument of SNAKE_SCRIPT): "MS most FB INST FKT HEX", "MS car GEAR
 * SPEED" (- is unknown), "MS state", "MS shot FILE", "MS term". Times count from the first picture. */
#include "../src/common/link.h"
#include "../src/snake/most.h"
#include "../src/snake/screen_abi.h"
#include "../src/snake/draw.h"
#include <dlfcn.h>
#include <fcntl.h>
#include <pthread.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static int width = 1280, height = 480, posted, destroyed;
static uint32_t *pixels[2], *front;
static int listening, notified;          /* notified: the server sends messages only to whoever asked with SetNotification */
static pthread_mutex_t screen_lock = PTHREAD_MUTEX_INITIALIZER;
#define PAD 16

static void fail(const char *why) { printf("FAKE CAR: %s\n", why); fflush(stdout); _exit(99); }

int screen_create_context(screen_context_t *c, int f) { (void)f; *c = &width; return 0; }
int screen_destroy_context(screen_context_t c) { return !c; }
int screen_create_window_type(screen_window_t *w, screen_context_t c, int t) { (void)t; *w = &height; return !c; }
int screen_destroy_window(screen_window_t w) { destroyed = 1; return w != &height; }
int screen_create_window_group(screen_window_t w, const char *n) { return !w || !*n; }
int screen_create_window_buffers(screen_window_t w, int n)
{
    if (!w || n != 2) fail("buffers");
    for (int i = 0; i < 2; ++i) pixels[i] = malloc((width + PAD) * height * 4);
    return 0;
}
int screen_get_context_property_iv(screen_context_t c, int p, int *v) { (void)c; if (p != SCREEN_PROPERTY_DISPLAY_COUNT) fail("property"); *v = 1; return 0; }
int screen_get_context_property_pv(screen_context_t c, int p, void **v) { (void)c; (void)p; v[0] = &posted; return 0; }
int screen_set_window_property_iv(screen_window_t w, int p, const int *v)
{
    if (p == SCREEN_PROPERTY_BUFFER_SIZE && (v[0] != width || v[1] != height)) fail("size");
    return !w;
}
int screen_set_window_property_cv(screen_window_t w, int p, int n, const char *v) { (void)p; if (n != 4 || strcmp(v, "1294")) fail("id"); return !w; }
int screen_set_window_property_pv(screen_window_t w, int p, void **v) { (void)p; return !w || !*v; }
int screen_get_window_property_pv(screen_window_t w, int p, void **v) { (void)p; v[0] = &pixels[0]; v[1] = &pixels[1]; return !w; }
int screen_get_buffer_property_pv(screen_buffer_t b, int p, void **v) { (void)p; *v = *(uint32_t **)b; return 0; }
int screen_get_buffer_property_iv(screen_buffer_t b, int p, int *v) { (void)b; (void)p; *v = (width + PAD) * 4; return 0; }
/* "MS do WHAT": things a tester cannot reach by playing for a few seconds. Between two pictures, on the game's own thread. */
static char wish[40];
extern struct game game;
extern struct view view;
static void grant_wish(void)
{
    int n;
    struct snake *me = &game.snake[0], *other = &game.snake[1];
    if (!*wish) return;
    if (sscanf(wish, "mass %d", &n) == 1) me->mass = n;
    else if (!strcmp(wish, "edge")) { me->x = ARENA - 60; me->y = 0; me->dir = me->want = 0; }
    else if (!strcmp(wish, "rival")) {          /* one that is about to run into the player's side */
        struct point p;
        if (!snake_at(me, 60, &p)) fail("too short");
        other->x = p.x - sine(me->dir) * 60; other->y = p.y + cosine(me->dir) * 60;
        other->dir = other->want = direction(p.x - other->x, p.y - other->y);
        other->alive = 1; other->safe = 0; other->think = 1000; me->safe = 0;
    } else fail(wish);
    *wish = 0;
}

int screen_post_window(screen_window_t w, screen_buffer_t b, int n, const int *r, int f)
{
    (void)w; (void)f;
    grant_wish();
    if (destroyed || n != 1 || r[2] != width || r[3] != height) fail("post");
    pthread_mutex_lock(&screen_lock);
    front = *(uint32_t **)b;
    if (++posted > 100 && !listening) fail("Snake never asked for the controller's messages");
    pthread_mutex_unlock(&screen_lock);
    return 0;
}

static void shot(const char *name)
{
    pthread_mutex_lock(&screen_lock);
    uint32_t *copy = malloc((width + PAD) * height * 4);
    memcpy(copy, front, (width + PAD) * height * 4);
    pthread_mutex_unlock(&screen_lock);
    FILE *f = fopen(name, "wb");
    if (!f) fail("shot");
    uint8_t *rgb = malloc(width * height * 3), *to = rgb;       /* one write: the script must not fall behind */
    for (int i = 0; i < width * height; ++i) {
        uint32_t p = copy[i / width * (width + PAD) + i % width];
        *to++ = p >> 16; *to++ = p >> 8; *to++ = p;
        if (p >> 24 != 255) fail("a pixel is not opaque");
    }
    fprintf(f, "P6 %d %d 255\n", width, height);
    fwrite(rgb, 3, width * height, f);
    free(rgb);
    fclose(f);
    free(copy);
}

/* ---- the speakers: a device that plays at the right speed into sound.raw, heard only while audioconn has connected it ---- */
static int connected, underruns, frames_heard, pcm_state;          /* state: 0 closed, 1 open, 2 set up, 3 prepared */
static FILE *sound_file;

static int f_PcmOpen(void **pcm, int *card, int *device, int mode)
{
    if (!card || !device || mode != 1 || pcm_state) fail("sound open");
    pcm_state = 1;
    *pcm = &pcm_state;
    return 0;
}
static int f_PcmClose(void *pcm) { if (pcm != &pcm_state || !pcm_state) fail("sound close"); pcm_state = 0; return 0; }
/* The offsets are those that NBT-AAD's released program uses on the car. */
static int f_PcmParams(void *pcm, const int32_t *p)
{
    static const struct { int offset, value; } want[] = { { 0, 0 }, { 4, 1 }, { 24, 1 }, { 28, 4 }, { 32, 44100 }, { 36, 2 },
        { 472, 2 }, { 476, 1 }, { 488, 4096 }, { 492, 1 }, { 496, 5 } };
    unsigned nonzero = 0;
    if (pcm != &pcm_state || pcm_state != 1) fail("sound setup");
    for (unsigned i = 0; i < sizeof want / sizeof want[0]; ++i) if (p[want[i].offset / 4] != want[i].value) fail("sound record");
    for (int i = 0; i < 752 / 4; ++i) nonzero += p[i] != 0;
    if (nonzero != 10) fail("sound record: reserved parts must be zero");
    pcm_state = 2;
    return 0;
}
static int f_PcmPrepare(void *pcm, int channel) { if (pcm != &pcm_state || channel || pcm_state < 2) fail("sound prepare"); pcm_state = 3; return 0; }
static int f_PcmStatus(void *pcm, int32_t *s) { if (pcm != &pcm_state || s[0]) fail("sound status"); s[2] = 4; return 0; }
static ssize_t f_PcmWrite(void *pcm, const void *data, size_t n)
{
    static struct timespec t0;
    static int64_t written;
    struct timespec t;
    if (pcm != &pcm_state || pcm_state != 3 || n % 4 || n > 4096) fail("sound write");
    if (!connected) fail("sound without the speakers");
    clock_gettime(CLOCK_MONOTONIC, &t);
    int64_t due = ((t.tv_sec - t0.tv_sec) * 1000000ll + (t.tv_nsec - t0.tv_nsec) / 1000) * 44100 / 1000000;
    if (!t0.tv_sec || due > written) {          /* the start, or it ran dry */
        if (t0.tv_sec && ++underruns == 1) { pcm_state = 2; t0.tv_sec = 0; return 0; }
        t0 = t;
        written = due = 0;
    }
    written += n / 4;
    if (written - due > 5 * 1024) usleep((written - due - 5 * 1024) * 1000000 / 44100);
    if (!sound_file && !(sound_file = fopen(link_path("sound.raw"), "wb"))) fail("sound file");
    fwrite(data, 1, n, sound_file);
    fflush(sound_file);
    frames_heard += n / 4;
    return n;
}

/* LayerManagerControl: just enough of its text output, with a warning above iDrive that must stay above Snake. */
static char order[200] = "0x500(1280), 0x100(256), 0x20(32)";
static int visible;
static int next_pid = 1000, statuses[256];              /* two threads start programs */
static pthread_mutex_t pid_lock = PTHREAD_MUTEX_INITIALIZER;
pid_t spawn(const char *path, int n, const int *map, const struct inheritance *i, char *const *argv, char *const *envp)
{
    char all[400] = "", out[900] = "";
    int last_status = 0;
    (void)i; (void)envp;
    if (n == 3 && !strcmp(path, "/opt/mm/bin/audioconn")) {
        static int refusals = -1;
        if (refusals < 0) refusals = getenv("SNAKE_REFUSE") != NULL;
        if (!argv[1] || !argv[2] || argv[3] || strcmp(argv[2], "0xb8")) fail("audioconn");
        usleep(300000);
        if (!strcmp(argv[1], "-b") && refusals > 0) { --refusals; last_status = 256; }
        else if (!strcmp(argv[1], "-b")) connected = 1;
        else if (!strcmp(argv[1], "-r")) connected = 0;
        else fail("audioconn");
        printf("audioconn %s %d\n", argv[1], last_status);
        fflush(stdout);
        goto done;
    }
    if (n != 3 || strcmp(path, "/opt/sys/bin/LayerManagerControl")) fail("spawn");
    for (int k = 1; argv[k]; ++k) { strcat(all, argv[k]); strcat(all, " "); }
    if (!strcmp(all, "get layer 0x80000000 ")) snprintf(out, sizeof out, "layer 2147483648\n- original size:      x=%d, y=%d\n- surface render order:  %s\n", width, height, order);
    else if (!strcmp(all, "get surface 1294 ")) snprintf(out, sizeof out, "surface 1294\n- native surface:     %u\n", posted && !destroyed ? 17u : 4294967295u);
    else if (!strncmp(all, "set layer 0x80000000 render order ", 34)) { snprintf(order, sizeof order, "%s", argv[6]); }
    else if (!strncmp(all, "set surface 1294 visibility ", 28)) { visible = atoi(argv[5]); }
    else if (strncmp(all, "set surface 1294 ", 17)) { printf("LayerManager: %s\n", all); last_status = 256; }
    if (*out && write(map[1], out, strlen(out)) < 0) fail("pipe");
done:
    pthread_mutex_lock(&pid_lock);
    int pid = ++next_pid;
    statuses[pid % 256] = last_status;
    pthread_mutex_unlock(&pid_lock);
    return pid;
}
pid_t waitpid(pid_t p, int *s, int o) { (void)o; if (p <= 1000 || p > next_pid) fail("waitpid"); *s = statuses[p % 256]; return p; }
int access(const char *path, int mode)
{
    if (!strcmp(path, "/opt/sys/bin/LayerManagerControl") || !strcmp(path, "/opt/mm/bin/audioconn")) return 0;
    int fd = open(path, mode == R_OK ? O_RDONLY : O_RDWR);
    if (fd >= 0) close(fd);
    return fd >= 0 ? 0 : -1;
}

/* ---- the DSI library ---- */
struct stream { int fields[5]; int error; int rest[10]; };
typedef char stream_size[sizeof(struct stream) == 64 ? 1 : -1];
static uint8_t record[256];
static size_t length, at;
static void put(const void *p, size_t n) { memcpy(record + length, p, n); length += n; }

static void f_Init(void) {}
static int f_ClientInit(void *a, const char *s, const char *u, int x, int y) { (void)a; if (strcmp(s, "DSYSMOSTServer") || strcmp(u, "MOSTSubSystem") || x != 4 || y != 5) fail("server"); return 0; }
static void f_Nothing(void *a) { (void)a; }
static int f_Register(void *a, const uint32_t *i, int n, uint32_t s) { (void)a; (void)i; (void)s; return n - n; }
static int f_Notify(void *a, uint32_t i) { (void)a; if (i == 0x80000001u && !getenv("SNAKE_SILENT")) notified = 1; return 0; }
static int f_Request(void *a, uint32_t id, uint32_t s, void *st) { (void)a; (void)s; (void)st; if (id == 1) listening = 1; else if (id != 0x0F) fail("Snake sent something to the car"); return 0; }
static int second;                      /* the C++ library is the one in use */
static uint32_t f_Id(void) { return 7; }
static void f_Open(void *s) { memset(s, 0, 64); }
static int f_Write(void *s, const void *p, int n, int a) { (void)s; (void)p; (void)a; return n; }
static int f_Read(void *s, void *p, int n, int a) { (void)a; if (at + n > length) { ((struct stream *)s)->error = 1; return 0; } memcpy(p, record + at, n); at += n; return n; }
static int f_Name(void *s, const char **n) { (void)s; if (strcmp(*n, "nbt-snake")) fail("name"); return 0; }

static void **c2;                       /* the client object of the C++ library */
static void call(void *app, unsigned offset, uint32_t id)
{
    if (second) {
        char in[0x60] = { 0 };
        uint32_t bytes = length;
        const uint8_t *p = record;
        memcpy(in + 8, &bytes, 4); memcpy(in + 0x10, &p, 4); memcpy(in + 0x48, &id, 4);
        ((void (*)(void *, void *))((void **)*c2)[7])(c2, in);
        return;
    }
    struct stream s;
    uint32_t event[3] = { 0, 0, id };
    void (*f)(void *, void *, const void *);
    memset(&s, 0, sizeof s);
    memcpy(&f, (char *)app + offset, sizeof f);
    at = 0;
    f(app, &s, event);
}

static int number(const char *s) { return *s == '-' && !s[1] ? UNKNOWN : atoi(s); }

static void print_state(int ms)
{
    const struct snake *me = &game.snake[0];
    int alive = 0;
    for (int i = 1; i < SNAKES; ++i) alive += game.snake[i].alive;
    printf("STATE ms=%d page=%d ticks=%u demo=%d alive=%d want=%d dir=%d mass=%d score=%d rivals=%d others=%d boost=%d x=%d y=%d", ms, view.page, game.ticks,
        game.demo, me->alive, (int)(me->want * 57.29578f), (int)(me->dir * 57.29578f), (int)me->mass, game.score, game.rivals, alive, me->boost, (int)me->x, (int)me->y);
    printf(" saved=%d sound=%d best=%d visible=%d order=%s posted=%d heard=%d connected=%d\n", view.saved, view.sound, view.best_score, visible, order, posted, frames_heard, connected);
    fflush(stdout);
}

static void *play(void *app);
static int f_Run(void *app)
{
    static int again;
    void (*connected)(void *);
    uint32_t client = 5;
    uint16_t device = 0x2023;
    if (again++) { pause(); return 0; }
    memcpy(&connected, (char *)app + 0xCC, sizeof connected);
    connected(app);
    length = 0;
    put(&client, 4); put(&device, 2);
    call(app, 0xD4, 0x80000000u);
    if (!listening) fail("Snake did not ask for messages");
    if (getenv("SNAKE_SILENT")) { pause(); return 0; }
    play(app);
    return 0;
}

static void *play(void *app)
{
    length = 0;         /* the car always has something to say: here, where it is */
    { uint32_t head[8] = { 0, 2, 0, 0x00020001, 0x04400052, 0xC, 0, 1 }; put(head, second ? 32 : 21); if (!second) { put(head + 6, 8); } put("x", 1); }
    if (notified) call(app, 0xD4, 0x80000001u);
    while (!posted) usleep(5000);
    struct timespec t0, t;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    FILE *f = fopen(getenv("SNAKE_SCRIPT"), "r");
    char line[300], word[16], rest[250];
    int car_file = -1;
    if (!f) fail("script");
    while (fgets(line, sizeof line, f)) {
        int ms, now;
        if (sscanf(line, "%d %15s %249[^\n]", &ms, word, rest) < 2) continue;
        for (;;) {
            clock_gettime(CLOCK_MONOTONIC, &t);
            now = (t.tv_sec - t0.tv_sec) * 1000 + (t.tv_nsec - t0.tv_nsec) / 1000000;
            if (now >= ms) break;
            usleep(2000);
        }
        if (now > ms + 300) printf("LATE %d ms at %d\n", now - ms, ms);
        if (!strcmp(word, "most")) {
            unsigned fb, inst, fkt, v;
            char hex[64] = "";
            uint32_t transport = 0, kind = 2, flags = 0, c = 0, n = 0;
            uint16_t target = 1, source = 2, fk;
            uint8_t d[32], b;
            sscanf(rest, "%x %x %x %63s", &fb, &inst, &fkt, hex);
            while (sscanf(hex + 2 * n, "%2x", &v) == 1) d[n++] = v;
            length = 0;
            put(&transport, 4); put(&kind, 4); put(&flags, 4); put(&target, 2); put(&source, 2);
            b = fb; put(&b, 1); b = inst; put(&b, 1); fk = fkt; put(&fk, 2); b = 0xC; put(&b, 1);
            if (second) put("\0\0", 3);
            put(&c, 4); put(&n, 4); put(d, n);
            if (notified) call(app, 0xD4, 0x80000001u);
        } else if (!strcmp(word, "car")) {
            char v[2][16];
            if (sscanf(rest, "%15s %15s", v[0], v[1]) != 2) fail("car line");
            struct link_car car = { LINK_MAGIC, number(v[0]), number(v[1]) };
            if (car_file < 0) car_file = open(LINK_CAR_FILE, O_WRONLY);
            if (pwrite(car_file, &car, sizeof car, 0) != sizeof car) fail("car file");
        } else if (!strcmp(word, "state")) print_state(ms);
        else if (!strcmp(word, "do")) strcpy(wish, rest);
        else if (!strcmp(word, "shot")) shot(rest);
        else if (!strcmp(word, "term")) { print_state(ms); kill(getpid(), SIGTERM); }
        else fail(line);
    }
    pause();
    return 0;
}

/* The C++ library: only what most_second.c calls, and in the order it must come. */
static int c2_state;
static char c2_sent[80];
static unsigned c2_sent_size, c2_id;
static void c2_virtual(void) { fail("a virtual function of the library"); }
static void *c2_table[34];
static void c2_Connection(void *c) { if (c2_state++) fail("connection"); *(int *)c = 77; }
static void c2_Client(void *c, const char *s, const char *u, int x, int y) { f_ClientInit(c, s, u, x, y); c2 = c; *c2 = c2_table + 2; *(int *)((char *)c + 0x140) = 55; if (c2_state++ != 1) fail("client"); }
static int c2_Add(void *k, void *c) { if (*(int *)k != 77 || c != c2 || ((void **)*c2)[0] != (void *)c2_virtual || c2_state++ != 2) fail("add"); return 1; }
static void c2_Notify(void *c, unsigned id) { if (c != c2 || !(c2_id & 0x8000)) fail("notification before the client"); if (id == 0x80000001u) notified = 1; }
static void c2_Out(void *s, void *channel, void *socket, int ipc, unsigned type, unsigned command, unsigned id, const void *from, const void *to, int z)
{
    char *c = (char *)c2;
    if ((size_t)s % 8 || channel != c + 0x130 || socket != c + 0x138 || ipc != 55 || type != 0x100 || command != 7 || from != c + 0x110 || to != c + 0x118 || z) fail("request");
    c2_id = id | 0x8000;
    c2_sent_size = 0;
}
static void c2_Write(void *s, const void *p, unsigned n) { (void)s; if (n > sizeof c2_sent) fail("write"); memcpy(c2_sent, p, n); c2_sent_size = n; }
static int c2_Send(void *s, int t)
{
    static const char name[16] = "\x0a\0\0\0nbt-snake", keys[8] = "\x05\0\0\0\x08\0\0";
    (void)s;
    if (t != -1) fail("send");
    if (c2_id == 0x800F) { if (c2_sent_size != 16 || memcmp(c2_sent, name, 16)) fail("name"); }
    else if (c2_id == 0x8001) { if (c2_sent_size != 24 || memcmp(c2_sent, keys, 8) || (uint8_t)c2_sent[9] != 0xE5) fail("keys"); listening = 1; }
    else fail("Snake sent something to the car");
    return 0;
}
static void c2_Start(void *k)
{
    uint32_t reply[2] = { 5, 0x2023 };
    if (*(int *)k != 77 || c2_state != 3) fail("start");
    second = 1;
    ((void (*)(void *))((void **)*c2)[3])(c2);
    length = 0;
    put(reply, 6);
    call(NULL, 0, 0x80000000u);
    if (!listening || !notified) fail("Snake did not ask for messages");
    play(NULL);
}

void *dlopen(const char *n, int f) { (void)f; for (int i = 0; i < 34; ++i) c2_table[i] = (void *)c2_virtual; return strstr(n, "libsys_dsi_base") || strstr(n, "libsys_dsi_colibry.cpp-ne.so.8") || !strcmp(n, "libscreen.so.1") || !strcmp(n, "/opt/mm/lib/libasound/libasound.so") ? &width : NULL; }
char *dlerror(void) { return "fake"; }
void *dlsym(void *l, const char *n)
{
    static const struct { const char *name; void *f; } all[] = {
        { "DSIInit", f_Init }, { "DSIClientInit", f_ClientInit }, { "DSIClientRun", f_Run }, { "DSIClientFree", f_Nothing },
        { "DSIClientSendRegister", f_Register }, { "DSIClientSetNotification", f_Notify }, { "DSIClientSendRequest", f_Request },
        { "DSICreateId", f_Id }, { "DSIOpen", f_Open }, { "DSIClose", f_Nothing }, { "DSIWrite", f_Write }, { "DSIRead", f_Read },
        { "DSIWriteString2", f_Name },
        { "_ZN14CDSIConnectionC1Ev", c2_Connection }, { "_ZN14CDSIConnection3addER10CDSIClient", c2_Add },
        { "_ZN14CDSIConnection5startEv", c2_Start }, { "_ZN10CDSIClientC1EPKcS1_ii", c2_Client },
        { "_ZN10CDSIClient15setNotificationEj", c2_Notify },
        { "_ZN11CDSIOStreamC1ER11CDSIChannelP13CDSITCPSocketiN3DSI11RequestTypeENS4_7CommandEjRK8SPartyIDS9_i", c2_Out },
        { "_ZN11CDSIOStream5writeEPKvj", c2_Write }, { "_ZN11CDSIOStream4sendEi", c2_Send },
        { "_ZN11CDSIOStreamD1Ev", f_Nothing }, { "_ZTV10CDSIClient", c2_table },
#define SCREEN(name, parameters) { "screen_" #name, screen_##name },
        SCREEN_FUNCTIONS(SCREEN)
        { "snd_pcm_open_preferred", f_PcmOpen }, { "snd_pcm_close", f_PcmClose }, { "snd_pcm_plugin_params", f_PcmParams },
        { "snd_pcm_plugin_prepare", f_PcmPrepare }, { "snd_pcm_plugin_status", f_PcmStatus }, { "snd_pcm_plugin_write", f_PcmWrite } };
    (void)l;
    for (unsigned i = 0; i < sizeof all / sizeof all[0]; ++i) if (!strcmp(all[i].name, n)) return all[i].f;
    return NULL;
}

__attribute__((constructor)) static void setup(void)
{
    const char *size = getenv("SNAKE_SIZE");
    if (size) sscanf(size, "%dx%d", &width, &height);
}
