/* A listen-only DSYSMOSTServer client.
 * The DSI library's interface and the record layout come from ID6 Apps' dsi_client.c / dsi_abi.h:
 *   MIT License, Copyright (c) 2026 ID6 Apps contributors (see THIRD-PARTY.md). */
#include "most.h"
#include "most_second.h"
#include <dlfcn.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define APP_BYTES 460
#define STREAM_WORDS 16
#define STREAM_ERROR 0x14
#define CB_CONNECTED 0xCC
#define CB_DISCONNECTED 0xD0
#define CB_RESPONSE 0xD4
#define CB_EXIT_LOOP 0xDC

static struct {
    void (*Init)(void);
    int (*ClientInit)(void *, const char *, const char *, int, int);
    int (*ClientRun)(void *);
    void (*ClientFree)(void *);
    int (*ClientSendRegister)(void *, const uint32_t *, int, uint32_t);
    int (*ClientSetNotification)(void *, uint32_t);
    int (*ClientSendRequest)(void *, uint32_t, uint32_t, void *);
    uint32_t (*CreateId)(void);
    void (*Open)(void *);
    void (*Close)(void *);
    int (*Write)(void *, const void *, int, int);
    int (*Read)(void *, void *, int, int);
    int (*WriteString2)(void *, const char **);
} dsi;
static const char *const names[] = {
    "DSIInit", "DSIClientInit", "DSIClientRun", "DSIClientFree", "DSIClientSendRegister", "DSIClientSetNotification",
    "DSIClientSendRequest", "DSICreateId", "DSIOpen", "DSIClose", "DSIWrite", "DSIRead", "DSIWriteString2"
};
typedef char table_matches[sizeof dsi == sizeof names ? 1 : -1];

static uint32_t app[(APP_BYTES + 3) / 4] __attribute__((aligned(8)));
static most_message_fn on_message;
static most_link_fn on_link;
static unsigned logged, seen_any, seen_controller;       /* counted from the DSI threads, only looked at elsewhere */
static pthread_mutex_t delivery;
static int answered, winner;            /* winner: the route that first brought a message from the controller */

/* From either route. Two of them would report every turn twice, so the first to bring the controller keeps it. */
static void deliver(int route, const struct message *m)
{
    int controller = m->fblock == 0xE5;
    pthread_mutex_lock(&delivery);
    if (controller && !winner) winner = route;
    if (winner && winner != route) { pthread_mutex_unlock(&delivery); return; }
    ++seen_any;
    seen_controller += controller;
    if (seen_any <= 3 || (controller && m->fkt != 0xC06 && logged < 40)) {     /* enough to tell from the log what the car says */
        logged += controller && m->fkt != 0xC06;           /* C06 only counts */
        fprintf(stderr, "most: %02x/%02x %03x op %x kind %u/%u:", m->fblock, m->inst, m->fkt, m->op, (unsigned)m->kind, (unsigned)m->flags);
        for (unsigned i = 0; i < m->len && i < 8; ++i) fprintf(stderr, " %02x", m->d[i]);
        fprintf(stderr, "\n");
    }
    if (m->kind == 2 && ((m->flags >= 4 && m->flags <= 9) || (m->flags >= 0x13 && m->flags <= 0x15))) ;     /* not reports */
    else if ((controller || m->fblock == 0x05) && m->len && on_message) on_message(m->fblock, m->inst, m->fkt, m->op, m->d, m->len);
    pthread_mutex_unlock(&delivery);
}

static void link_change(int up) { if (on_link) on_link(up); }

static int bind_library(void)
{
    const char *const paths[] = { "libsys_dsi_base.cpp-ne.so.4", "/opt/sys/lib/libsys_dsi_base.cpp-ne.so.4" };
    void *lib = NULL;
    for (unsigned i = 0; i < 2 && !lib; ++i) lib = dlopen(paths[i], RTLD_NOW | RTLD_GLOBAL);
    if (!lib) { const char *e = dlerror(); fprintf(stderr, "most: no DSI library: %s\n", e ? e : "?"); return -1; }
    for (unsigned i = 0; i < sizeof names / sizeof names[0]; ++i) {
        void *f = dlsym(lib, names[i]);
        if (!f) { fprintf(stderr, "most: DSI library has no %s\n", names[i]); return -1; }
        memcpy((char *)&dsi + i * sizeof f, &f, sizeof f);
    }
    return 0;
}

static int failed(const void *s) { int e; memcpy(&e, (const char *)s + STREAM_ERROR, sizeof e); return e != 0; }
static int rd(void *s, void *v, int n) { dsi.Read(s, v, n, n); return !failed(s); }

static void finish(void *s, uint32_t id, uint32_t session)
{
    if (failed(s) || dsi.ClientSendRequest(app, id, session, s) == -1)
        fprintf(stderr, "most: request %02x failed\n", (unsigned)id);
    dsi.Close(s);
}

static void notify(uint32_t id)
{
    int rc = dsi.ClientSetNotification(app, id);
    if (rc < 0) fprintf(stderr, "most: no notification of %08x (%d)\n", (unsigned)id, rc);
}

static void connected(void *a)
{
    static const uint32_t ids[] = { 0x80000000u, 0x80000001u, 0x80000002u, 0x80000003u, 0x80000004u, 0x80000005u,
        0x80000006u, 0x80000007u, 0xC0000000u, 0xC0000001u, 0xC0000002u, 0xC0000004u };
    uint32_t s[STREAM_WORDS] __attribute__((aligned(8)));
    const char *name = "nbt-snake";
    uint32_t session = dsi.CreateId();
    (void)a;
    fprintf(stderr, "most: connected\n");
    int rc = dsi.ClientSendRegister(app, ids, sizeof ids / sizeof ids[0], session);
    if (rc < 0) fprintf(stderr, "most: register failed (%d)\n", rc);
    dsi.Open(s);
    dsi.WriteString2(s, &name);
    finish(s, 0x0F, session);
    for (unsigned i = 0; i < WANTED; ++i) notify(wanted[i]);
}

static void disconnected(void *a) { (void)a; fprintf(stderr, "most: disconnected\n"); link_change(0); }
static void exit_loop(void *a) { (void)a; }

static void subscribe(uint32_t client)
{
    uint32_t s[STREAM_WORDS] __attribute__((aligned(8)));
    uint32_t count = KEYS;
    notify(COMM_STATE);
    dsi.Open(s);
    dsi.Write(s, &client, 4, 4);
    dsi.Write(s, &count, 4, 4);
    for (unsigned i = 0; i < count; ++i) dsi.Write(s, &controller_keys[i], 2, 2);
    finish(s, 0x01, dsi.CreateId());
}

static void read_message(void *s)
{
    struct message m = { 0 };
    uint32_t transport, client;
    uint16_t target, source;
    if (!rd(s, &transport, 4) || !rd(s, &m.kind, 4) || ((m.kind == 1 || m.kind == 2) && !rd(s, &m.flags, 4)) ||
        !rd(s, &target, 2) || !rd(s, &source, 2) || !rd(s, &m.fblock, 1) || !rd(s, &m.inst, 1) || !rd(s, &m.fkt, 2) ||
        !rd(s, &m.op, 1) || !rd(s, &client, 4) || !rd(s, &m.len, 4)) {
        static int said;
        if (!said++) fprintf(stderr, "most: a message that cannot be read\n");
        return;
    }
    if (m.len > MOST_DATA) m.len = 0;           /* nothing the controller sends */
    if (m.len) {
        dsi.Read(s, m.d, (int)m.len, 1);
        if (failed(s)) return;
    }
    deliver(1, &m);
}

static void response(void *a, void *s, const void *event)
{
    uint32_t type, id, client;
    uint16_t device;
    (void)a;
    memcpy(&type, (const char *)event + 4, 4);
    memcpy(&id, (const char *)event + 8, 4);
    if (type == 0x201 || type == 0x204 || type == 0x205) {
        fprintf(stderr, "most: the server refused %08x (%x)\n", (unsigned)id, (unsigned)type);
        return;
    }
    if (id == 0x80000001u) read_message(s);
    else if (id == 0x80000000u && rd(s, &client, 4) && rd(s, &device, 2)) {
        fprintf(stderr, "most: client %08x device %04x\n", (unsigned)client, device);
        if (client == 0xFFFFFFFFu) return;
        answered = 1;
        subscribe(client);
        link_change(1);
    }
}

static void callback(unsigned offset, void *f) { memcpy((char *)app + offset, &f, sizeof f); }

static void keep_signals_out(void)      /* stop signals belong to the game's thread */
{
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGTERM);
    sigaddset(&set, SIGINT);
    sigaddset(&set, SIGHUP);
    pthread_sigmask(SIG_BLOCK, &set, NULL);
}

static void *run(void *unused)
{
    (void)unused;
    keep_signals_out();
    dsi.Init();
    for (;;) {
        memset(app, 0, sizeof app);
        int rc = dsi.ClientInit(app, "DSYSMOSTServer", "MOSTSubSystem", 4, 5);
        if (!rc) {
            callback(CB_CONNECTED, (void *)connected);
            callback(CB_DISCONNECTED, (void *)disconnected);
            callback(CB_RESPONSE, (void *)response);
            callback(CB_EXIT_LOOP, (void *)exit_loop);
            rc = dsi.ClientRun(app);
            link_change(0);
            dsi.ClientFree(app);
        }
        fprintf(stderr, "most: client ended (%d), again in 2 s\n", rc);
        sleep(2);
    }
    return NULL;
}

unsigned most_messages(void) { return seen_any; }
void most_report(void) { fprintf(stderr, "most: %u messages so far, %u from the controller\n", seen_any, seen_controller); }

/* Says after a few seconds whether anything came, and tries the other library if not. */
static void *watch(void *first_failed)
{
    int waited = 0;
    keep_signals_out();
    if (!first_failed) while (waited < 8 && !seen_any && (!answered || waited < 4)) { sleep(1); ++waited; }
    if (!seen_any) {
        fprintf(stderr, "most: no messages, trying the other library\n");
        if (most_second_start(deliver)) return NULL;
        for (waited = 0; waited < 5 && !seen_any; ++waited) sleep(1);
    }
    most_report();
    return NULL;
}

int most_start(most_message_fn message, most_link_fn link)
{
    pthread_t thread;
    pthread_mutex_init(&delivery, NULL);
    on_message = message;
    on_link = link;
    int bad = bind_library() || pthread_create(&thread, NULL, run, NULL);
    return pthread_create(&thread, NULL, watch, bad ? &thread : NULL) ? -1 : 0;
}

/* The car always has something to say, so silence means that the controller would not work either. */
int most_check(void)
{
    if (most_start(NULL, NULL)) return -1;
    for (int i = 0; i < 150 && !seen_any; ++i) usleep(100000);
    if (!seen_any) { fprintf(stderr, "most: the car sends no messages\n"); return -1; }
    return 0;
}
