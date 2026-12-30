/* The record layouts are those of the QNX 6.5 documentation (snd_pcm_channel_params_t, snd_pcm_channel_status_t). */
#include "audio.h"
#include "process.h"
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

#define LIBRARY "/opt/mm/lib/libasound/libasound.so"
#define SOURCE "0xb8"           /* the browser's connection to the speakers; it interrupts the radio while it is there */
#define FRAGMENTS 5             /* 4096 bytes each, a power of two as the library demands: 116 ms in all */
#define LINGER_MS 2000          /* a short pause must not switch the car's source back and forth */

enum { PLAYBACK = 0, MODE_BLOCK = 1, START_FULL = 2, STOP_STOP = 1, S16_LE = 4, STATUS_READY = 1, STATUS_UNDERRUN = 4, OPEN_PLAYBACK = 1 };

struct params {
    int32_t channel, mode;
    uint8_t sync[16];
    int32_t interleave, format, rate, voices, special;
    uint8_t format_reserved[124], digital[304];
    int32_t start_mode, stop_mode, time;
    uint32_t why_failed;
    int32_t frag_size, frags_min, frags_max;
    uint8_t reserved[252];
};
struct status { int32_t channel, mode, status; uint8_t rest[172]; };
typedef char check_params[sizeof(struct params) == 752 ? 1 : -1];
typedef char check_status[sizeof(struct status) == 184 ? 1 : -1];

static int (*pcm_open)(void **, int *, int *, int);
static int (*pcm_close)(void *);
static int (*pcm_params)(void *, struct params *);
static int (*pcm_status)(void *, struct status *);
static int (*pcm_prepare)(void *, int);
static ssize_t (*pcm_write)(void *, const void *, size_t);

static void (*render_block)(int16_t *, int);
static void (*on_switch)(void);
static volatile int wanted = 1, ending, ended = 1, playing;
static const char *tool;

static int load(void)
{
    static const struct { const char *name; void *to; } all[] = {
        { "snd_pcm_open_preferred", &pcm_open }, { "snd_pcm_close", &pcm_close }, { "snd_pcm_plugin_params", &pcm_params },
        { "snd_pcm_plugin_status", &pcm_status }, { "snd_pcm_plugin_prepare", &pcm_prepare }, { "snd_pcm_plugin_write", &pcm_write } };
    static const char *const tools[] = { "/opt/mm/bin/audioconn", "/fs/sda0/opt/mm/bin/audioconn" };
    void *library = dlopen(LIBRARY, RTLD_NOW);
    if (!library) { fprintf(stderr, "sound: %s\n", dlerror()); return -1; }
    for (unsigned i = 0; i < sizeof all / sizeof all[0]; ++i) {
        void *f = dlsym(library, all[i].name);
        if (!f) { fprintf(stderr, "sound: no %s\n", all[i].name); return -1; }
        memcpy(all[i].to, &f, sizeof f);
    }
    for (unsigned i = 0; i < sizeof tools / sizeof tools[0] && !tool; ++i) if (!access(tools[i], X_OK)) tool = tools[i];
    if (!tool) fprintf(stderr, "sound: no audioconn\n");
    return tool ? 0 : -1;
}

int audio_check(void) { return load(); }

static void *open_device(void)
{
    for (int frags = FRAGMENTS; frags <= 2 * FRAGMENTS; frags += FRAGMENTS) {
        void *pcm = NULL;
        int card = -1, device = -1;
        struct params p;
        int r = pcm_open(&pcm, &card, &device, OPEN_PLAYBACK);
        if (r < 0 || !pcm) { fprintf(stderr, "sound: open failed (%d)\n", r); return NULL; }
        memset(&p, 0, sizeof p);
        p.channel = PLAYBACK;
        p.mode = MODE_BLOCK;
        p.interleave = 1;
        p.format = S16_LE;
        p.rate = AUDIO_RATE;
        p.voices = 2;
        p.start_mode = START_FULL;
        p.stop_mode = STOP_STOP;
        p.frag_size = AUDIO_FRAMES * 4;
        p.frags_min = 1;
        p.frags_max = frags;
        r = pcm_params(pcm, &p);
        if (r >= 0) r = pcm_prepare(pcm, PLAYBACK);
        if (r >= 0) return pcm;
        fprintf(stderr, "sound: setup failed (%d) with %d fragments\n", r, frags);
        pcm_close(pcm);         /* a refused setup can leave it half done */
    }
    return NULL;
}

/* 0 when all of it went out. Blocks while the buffer is full, which sets the pace. */
static int write_block(void *pcm, const char *p, size_t left)
{
    for (int tries = 0; left && tries < 3; ++tries) {
        ssize_t n = pcm_write(pcm, p, left);
        if (n > 0) { p += n; left -= (size_t)n; }
        if (!left) break;
        struct status s;
        memset(&s, 0, sizeof s);
        s.channel = PLAYBACK;
        if (!pcm_status(pcm, &s) && (s.status == STATUS_UNDERRUN || s.status == STATUS_READY)) pcm_prepare(pcm, PLAYBACK);
        else if (n < 0) return -1;
    }
    return left ? -1 : 0;
}

static int route(const char *what)
{
    const char *argv[] = { tool, what, SOURCE, NULL };
    on_switch();
    int r = process_run(argv, NULL, 0);
    on_switch();
    fprintf(stderr, "sound: audioconn %s: %s\n", what, r ? "refused" : "done");
    return r;
}

/* The car refuses at times, for instance while another source is starting. Asking again too often upsets iDrive. */
static int connect(void)
{
    static const int pause_s[] = { 5, 7, 9, 11, 12 };
    for (unsigned i = 0;; ++i) {
        if (!route("-b")) return 0;
        if (i == sizeof pause_s / sizeof pause_s[0]) return -1;
        for (int t = 0; t < pause_s[i] * 10; ++t) {
            if (ending || !wanted) return 1;
            usleep(100000);
        }
    }
}

/* One stretch of sound, from taking the speakers to giving them back. */
static int stretch(void)
{
    static int16_t block[AUDIO_FRAMES * 2];
    int errors = 0, quiet = 0;
    void *pcm = open_device();
    if (!pcm) return -1;
    int r = connect();
    if (!r) {
        playing = 1;
        while (!ending && quiet < LINGER_MS && errors < 50) {
            if (wanted) { quiet = 0; render_block(block, AUDIO_FRAMES); }
            else { quiet += AUDIO_FRAMES * 1000 / AUDIO_RATE; memset(block, 0, sizeof block); }
            if (write_block(pcm, (const char *)block, sizeof block)) { ++errors; usleep(20000); }
            else errors = 0;
        }
        playing = 0;
        if (errors) fprintf(stderr, "sound: the device takes no more\n");
    }
    pcm_close(pcm);
    route("-r");                /* also after a refusal: it may have been granted late */
    return r < 0 || errors ? -1 : 0;
}

static void *run(void *unused)
{
    (void)unused;
    if (!load())
        while (!ending) {
            if (!wanted) { usleep(50000); continue; }
            if (stretch()) { fprintf(stderr, "sound: off for this game\n"); break; }
        }
    ended = 1;
    return NULL;
}

void audio_start(void (*render)(int16_t *, int), void (*switching)(void))
{
    pthread_t t;
    render_block = render;
    on_switch = switching;
    unsetenv("LD_PRELOAD");     /* iDrive's graphics libraries: audioconn cannot use them */
    ended = 0;
    if (pthread_create(&t, NULL, run, NULL)) ended = 1;
}

void audio_want(int on) { wanted = on; }
int audio_playing(void) { return playing && wanted; }
void audio_end(void) { ending = 1; }

void audio_wait_end(void)
{
    ending = 1;
    for (int i = 0; i < 100 && !ended; ++i) usleep(50000);
    if (!ended) fprintf(stderr, "sound: still busy at the end\n");
}
