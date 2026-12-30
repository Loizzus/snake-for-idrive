/* Used only when the C library in most.c brings no messages. This is the C++ library behind iDrive's own programs, which
 * NBT-AAD uses for the same purpose. Its classes are not documented: the names, sizes and offsets below are facts learned
 * from NBT-AAD's sources; the code is our own. */
#include "most_second.h"
#include <dlfcn.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>

/* CDSIClient */
#define CLIENT_BYTES 0x14C
#define SELF_ID 0x110
#define SERVER_ID 0x118
#define CHANNEL 0x130
#define SOCKET 0x138
#define IPC 0x140
enum { ON_ATTACHED = 3, ON_DETACHED = 4, ON_DATA = 7, SLOTS = 32 };     /* its virtual functions */
/* CDSIConnection and the two streams */
#define CONNECTION_BYTES 0x8C
#define OUT_BYTES 0xBC
#define IN_LENGTH 0x08
#define IN_DATA 0x10
#define IN_TYPE 0x44
#define IN_ID 0x48
#define SPARE 64                /* in case another version is a little larger */

static struct {
    void (*connection)(void *);
    int (*add)(void *, void *);
    void (*start)(void *);
    void (*client)(void *, const char *, const char *, int, int);
    void (*notify)(void *, unsigned);
    void (*out)(void *, void *channel, void *socket, int ipc, unsigned type, unsigned command, unsigned id, const void *from, const void *to, int);
    void (*write)(void *, const void *, unsigned);
    int (*send)(void *, int);
    void (*out_end)(void *);
    void *const *virtuals;
} lib;
static const char *const names[] = {
    "_ZN14CDSIConnectionC1Ev", "_ZN14CDSIConnection3addER10CDSIClient", "_ZN14CDSIConnection5startEv",
    "_ZN10CDSIClientC1EPKcS1_ii", "_ZN10CDSIClient15setNotificationEj",
    "_ZN11CDSIOStreamC1ER11CDSIChannelP13CDSITCPSocketiN3DSI11RequestTypeENS4_7CommandEjRK8SPartyIDS9_i",
    "_ZN11CDSIOStream5writeEPKvj", "_ZN11CDSIOStream4sendEi", "_ZN11CDSIOStreamD1Ev", "_ZTV10CDSIClient"
};
typedef char table_matches[sizeof lib == sizeof names ? 1 : -1];

static uint64_t connection[(CONNECTION_BYTES + SPARE) / 8 + 1], client_memory[(CLIENT_BYTES + SPARE) / 8 + 1];
static char *const client = (char *)client_memory;
static void *virtuals[SLOTS];
static most_deliver_fn deliver;

static uint32_t word(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static void request(unsigned id, const uint32_t *data, unsigned bytes)
{
    uint64_t stream[(OUT_BYTES + SPARE) / 8 + 1];
    int ipc;
    memset(stream, 0, sizeof stream);
    memcpy(&ipc, client + IPC, sizeof ipc);
    lib.out(stream, client + CHANNEL, client + SOCKET, ipc, 0x100, 7, id, client + SELF_ID, client + SERVER_ID, 0);
    lib.write(stream, data, bytes);
    int rc = lib.send(stream, -1);
    lib.out_end(stream);
    if (rc) fprintf(stderr, "most 2: request %02x failed (%d)\n", id, rc);
}

static void attached(void *self)
{
    uint32_t name[4] = { sizeof "nbt-snake" };           /* a length, then the text with its end */
    (void)self;
    memcpy(name + 1, "nbt-snake", sizeof "nbt-snake");
    fprintf(stderr, "most 2: connected\n");
    request(0x0F, name, sizeof name);
    for (unsigned i = 0; i < WANTED; ++i) lib.notify(client, wanted[i]);
}

static void detached(void *self) { (void)self; fprintf(stderr, "most 2: disconnected\n"); }

static void data(void *self, const void *stream)
{
    uint32_t id, length;
    const uint8_t *p;
    (void)self;
    if (!stream) return;
    memcpy(&length, (const char *)stream + IN_LENGTH, 4);
    memcpy(&p, (const char *)stream + IN_DATA, sizeof p);
    memcpy(&id, (const char *)stream + IN_ID, 4);
    if (!p) return;
    if (id == 0x80000000u && length >= 6) {
        uint32_t keys[2 + (KEYS + 1) / 2] = { word(p), KEYS };
        fprintf(stderr, "most 2: client %08x\n", (unsigned)keys[0]);
        if (keys[0] == 0xFFFFFFFFu) return;
        memcpy(keys + 2, controller_keys, sizeof controller_keys);
        lib.notify(client, COMM_STATE);
        request(0x01, keys, sizeof keys);
    } else if (id == 0x80000001u && length >= 32) {
        /* transport, kind, flags, target and source, block, instance, function, operation, sender's mark, length, data */
        struct message m = { word(p + 4), word(p + 8), p[16], p[17], p[20], (uint16_t)(p[18] | p[19] << 8), word(p + 28), { 0 } };
        if (m.len > length - 32) return;
        if (m.len > MOST_DATA) m.len = 0;
        memcpy(m.d, p + 32, m.len);
        deliver(2, &m);
    }
}

static void *run(void *unused)
{
    sigset_t set;
    (void)unused;
    sigemptyset(&set);
    sigaddset(&set, SIGTERM);
    sigaddset(&set, SIGINT);
    sigaddset(&set, SIGHUP);
    pthread_sigmask(SIG_BLOCK, &set, NULL);
    lib.start(connection);
    fprintf(stderr, "most 2: ended\n");
    return NULL;
}

int most_second_start(most_deliver_fn to)
{
    static const char *const paths[] = { "/opt/sys/lib/libsys_dsi_colibry.cpp-ne.so.8", "libsys_dsi_colibry.cpp-ne.so.8" };
    void *handle = NULL, *f;
    pthread_t thread;
    deliver = to;
    for (unsigned i = 0; i < 2 && !handle; ++i) handle = dlopen(paths[i], RTLD_NOW | RTLD_GLOBAL);
    if (!handle) { const char *e = dlerror(); fprintf(stderr, "most 2: no library: %s\n", e ? e : "?"); return -1; }
    for (unsigned i = 0; i < sizeof names / sizeof names[0]; ++i) {
        if (!(f = dlsym(handle, names[i]))) { fprintf(stderr, "most 2: library has no %s\n", names[i]); return -1; }
        memcpy((char *)&lib + i * sizeof f, &f, sizeof f);
    }
    lib.connection(connection);
    lib.client(client, "DSYSMOSTServer", "MOSTSubSystem", 4, 5);
    /* A class derived by hand: the library's own functions, except for the three that report to us. */
    memcpy(virtuals, lib.virtuals + 2, sizeof virtuals);
    f = (void *)attached; virtuals[ON_ATTACHED] = f;
    f = (void *)detached; virtuals[ON_DETACHED] = f;
    f = (void *)data; virtuals[ON_DATA] = f;
    f = virtuals;
    memcpy(client, &f, sizeof f);
    lib.add(connection, client);
    return pthread_create(&thread, NULL, run, NULL) ? -1 : 0;
}
