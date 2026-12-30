/* A full-panel QNX Screen window, placed right above iDrive's own surface by the unit's LayerManager.
 * The order of steps follows ID6 Apps' fullscreen.c / layer_manager.c, which run on this head unit:
 *   MIT License, Copyright (c) 2026 ID6 Apps contributors (see THIRD-PARTY.md). */
#include "display.h"
#include "../common/link.h"
#include "process.h"
#include "screen_abi.h"
#include <dlfcn.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CONTROL "/opt/sys/bin/LayerManagerControl"
#define HMI_LAYER "0x80000000"
#define HMI_SURFACE 256u
#define SURFACE 1294u               /* 1280 is CarPlay / Android Auto, 1290 is ID6 Apps */
#define SURFACE_TEXT "1294"
#define MAX_SURFACES 16

#define FUNCTION(name, parameters) int (*name) parameters;
static struct { SCREEN_FUNCTIONS(FUNCTION) } screen;
static screen_context_t context;
static screen_window_t window;
static screen_buffer_t buffers[2];
static struct frame frames[2];
static unsigned current;
static int layered, placed, tries;

static int control(char *out, int size, const char *const *words)
{
    const char *argv[16] = { CONTROL };
    int n = 1;
    while (*words && n < 15) argv[n++] = *words++;
    argv[n] = NULL;
    return process_run(argv, out, size);
}
#define CONTROL_RUN(out, size, ...) control(out, size, (const char *const[]){ __VA_ARGS__, NULL })

static int read_size(int *w, int *h)
{
    char text[2048], *p;
    if (!CONTROL_RUN(text, sizeof text, "get", "layer", HMI_LAYER) && (p = strstr(text, "original size:")) &&
        sscanf(p + 14, " x=%d, y=%d", w, h) == 2 && *w >= 640 && *h >= 360) return 0;
    if (!CONTROL_RUN(text, sizeof text, "get", "screen", "0") && (p = strstr(text, "resolution:")) &&
        sscanf(p + 11, " x=%d, y=%d", w, h) == 2) return 0;
    return -1;
}

static int bound(void)
{
    char text[2048], *p;
    if (CONTROL_RUN(text, sizeof text, "get", "surface", SURFACE_TEXT) || !(p = strstr(text, "native surface:"))) return 0;
    unsigned long id = strtoul(p + 15, NULL, 10);
    return id && id != 0xFFFFFFFFul;
}

static int read_order(unsigned *ids)
{
    char text[2048], *p, *end;
    int n = 0;
    if (CONTROL_RUN(text, sizeof text, "get", "layer", HMI_LAYER) || !(p = strstr(text, "surface render order:"))) return -1;
    p += 21;
    if (!strchr(p, '\n')) return -1;
    for (;;) {
        while (*p == ' ' || *p == ',' || *p == '\t' || *p == '\r') ++p;
        if (*p == '\n') return n;
        unsigned long id = strtoul(p, &end, 0);
        if (end == p || id > 65535 || n == MAX_SURFACES) return -1;
        ids[n++] = (unsigned)id;
        p = end;
        if (*p == '(') { if (!(p = strchr(p, ')'))) return -1; ++p; }
    }
}

static int write_order(const unsigned *ids, int n)
{
    char list[MAX_SURFACES * 8 + 8];
    int used = 0;
    if (n <= 0) return -1;
    for (int i = 0; i < n; ++i) used += snprintf(list + used, sizeof list - used, "%s0x%x", i ? "," : "", ids[i]);
    return CONTROL_RUN(NULL, 0, "set", "layer", HMI_LAYER, "render", "order", list);
}

static void unplace(void)
{
    unsigned ids[MAX_SURFACES];
    int n, left = 0;
    CONTROL_RUN(NULL, 0, "set", "surface", SURFACE_TEXT, "visibility", "0");
    n = read_order(ids);
    for (int i = 0; i < n; ++i) if (ids[i] != SURFACE) ids[left++] = ids[i];
    if (left > 0 && left < n) write_order(ids, left);
}

/* 1 placed, 0 not yet, -1 error. Other surfaces (warnings, camera) keep their order above ours. */
static int place(void)
{
    unsigned ids[MAX_SURFACES + 1];
    char w[12], h[12];
    int n, left = 0, hmi = -1;
    if (!bound()) return 0;
    snprintf(w, sizeof w, "%d", frames[0].width);
    snprintf(h, sizeof h, "%d", frames[0].height);
    if (CONTROL_RUN(NULL, 0, "set", "surface", SURFACE_TEXT, "source", "region", "0", "0", w, h) ||
        CONTROL_RUN(NULL, 0, "set", "surface", SURFACE_TEXT, "destination", "region", "0", "0", w, h) ||
        CONTROL_RUN(NULL, 0, "set", "surface", SURFACE_TEXT, "opacity", "1.0") ||
        CONTROL_RUN(NULL, 0, "set", "surface", SURFACE_TEXT, "accept", "0", "input", "events", "from", "devices", "7"))
        return -1;
    if ((n = read_order(ids)) < 0) return -1;
    for (int i = 0; i < n; ++i) {
        if (ids[i] == SURFACE) continue;
        if (ids[i] == HMI_SURFACE) hmi = left;
        ids[left++] = ids[i];
    }
    if (hmi < 0) return 0;
    memmove(ids + hmi + 1, ids + hmi, (left - hmi) * sizeof ids[0]);
    ids[hmi] = SURFACE;         /* listed first = in front, as ID6 Apps places its window */
    if (write_order(ids, left + 1) || CONTROL_RUN(NULL, 0, "set", "surface", SURFACE_TEXT, "visibility", "1")) {
        unplace();
        return -1;
    }
    return 1;
}

/* libscreen brings the car's graphics libraries with it. They want GRAPHICS_ROOT when they are loaded, and ID6 Apps' snow.c
 * loads them like this too. Linked in, they would have to work even for unpacking. */
static int load(void)
{
#define NAME(name, parameters) "screen_" #name,
    static const char *const names[] = { SCREEN_FUNCTIONS(NAME) };
    static const char *const paths[] = { "libscreen.so.1", "/fs/sda0/lib/libscreen.so.1" };
    void *library = NULL;
    if (!getenv("GRAPHICS_ROOT")) setenv("GRAPHICS_ROOT", CAR_GRAPHICS, 1);
    for (unsigned i = 0; i < 2 && !library; ++i) library = dlopen(paths[i], RTLD_NOW | RTLD_GLOBAL);
    if (!library) { const char *e = dlerror(); fprintf(stderr, "display: no libscreen: %s\n", e ? e : "?"); return -1; }
    for (unsigned i = 0; i < sizeof names / sizeof names[0]; ++i) {
        void *f = dlsym(library, names[i]);
        if (!f) { fprintf(stderr, "display: libscreen has no %s\n", names[i]); return -1; }
        memcpy((char *)&screen + i * sizeof f, &f, sizeof f);
    }
    return 0;
}

int display_check(void)
{
    if (load()) return -1;
    if (screen.create_context(&context, 0)) { fprintf(stderr, "display: no context (errno %d)\n", errno); return -1; }
    display_close();
    return 0;
}

int display_open(void)
{
    int size[2] = { 1280, 480 }, pos[2] = { 0, 0 }, hidden = 0, z = 2000, count = 0;
    int format = SCREEN_FORMAT_RGBA8888, usage = SCREEN_USAGE_DISPLAY | SCREEN_USAGE_WRITE;
    const char *stage = "window";
    if (load()) return -1;
    layered = access(CONTROL, X_OK) == 0;
    if (layered) {
        int w, h;
        if (!read_size(&w, &h) && w >= 640 && w <= 4096 && h >= 360 && h <= 2160) { size[0] = w; size[1] = h; }
        for (int i = 0; bound(); ++i) {     /* a Snake that is still quitting */
            if (i == 10) { fprintf(stderr, "display: surface " SURFACE_TEXT " is in use\n"); return -1; }
            usleep(200000);
        }
    }
    if (screen.create_context(&context, 0) || screen.create_window_type(&window, context, 0)) goto fail;
    stage = "display";
    if (!screen.get_context_property_iv(context, SCREEN_PROPERTY_DISPLAY_COUNT, &count) && count > 0 && count <= 16) {
        void *displays[16] = { 0 };
        if (!screen.get_context_property_pv(context, SCREEN_PROPERTY_DISPLAYS, displays) && displays[0] &&
            screen.set_window_property_pv(window, SCREEN_PROPERTY_DISPLAY, displays)) goto fail;
    }
    stage = "window properties";
    if ((!layered && screen.set_window_property_iv(window, SCREEN_PROPERTY_VISIBLE, &hidden)) ||
        screen.create_window_group(window, "NbtSnake") ||
        screen.set_window_property_cv(window, SCREEN_PROPERTY_ID_STRING, sizeof SURFACE_TEXT - 1, SURFACE_TEXT) ||
        screen.set_window_property_iv(window, SCREEN_PROPERTY_USAGE, &usage) ||
        screen.set_window_property_iv(window, SCREEN_PROPERTY_FORMAT, &format) ||
        screen.set_window_property_iv(window, SCREEN_PROPERTY_POSITION, pos) ||
        screen.set_window_property_iv(window, SCREEN_PROPERTY_BUFFER_SIZE, size) ||
        (!layered && screen.set_window_property_iv(window, SCREEN_PROPERTY_ZORDER, &z)) ||
        screen.create_window_buffers(window, 2) ||
        screen.get_window_property_pv(window, SCREEN_PROPERTY_RENDER_BUFFERS, buffers)) goto fail;
    stage = "buffers";
    for (int i = 0; i < 2; ++i) {
        void *pixels = NULL;
        int stride = 0;
        if (!buffers[i] || screen.get_buffer_property_pv(buffers[i], SCREEN_PROPERTY_POINTER, &pixels) || !pixels) goto fail;
        if (screen.get_buffer_property_iv(buffers[i], SCREEN_PROPERTY_STRIDE, &stride) || stride < size[0] * 4)
            stride = size[0] * 4;           /* some units refuse the question; their buffers are packed */
        frames[i].pixels = pixels;
        frames[i].width = size[0];
        frames[i].height = size[1];
        frames[i].stride = stride / 4;
    }
    fprintf(stderr, "display: %dx%d stride %d, %s\n", size[0], size[1], frames[0].stride, layered ? "LayerManager" : "z-order");
    return 0;
fail:
    fprintf(stderr, "display: %s failed (errno %d)\n", stage, errno);
    display_close();
    return -1;
}

struct frame display_frame(void) { return frames[current]; }

int display_post(void)
{
    int rect[4] = { 0, 0, frames[0].width, frames[0].height };
    if (screen.post_window(window, buffers[current], 1, rect, 0)) return -1;
    current ^= 1;
    if (placed) return 0;
    if (layered) {
        int r = place();                    /* the compositor learns of the window only after a first picture */
        if (r < 0 || (!r && ++tries == 40)) { fprintf(stderr, "display: LayerManager refused the window\n"); return -1; }
        placed = r;
    } else {
        int visible = 1;
        if (screen.set_window_property_iv(window, SCREEN_PROPERTY_VISIBLE, &visible)) return -1;
        placed = 1;
    }
    if (placed) fprintf(stderr, "display: shown\n");
    return 0;
}

void display_close(void)
{
    if (placed && layered) unplace();
    placed = 0;
    if (window) screen.destroy_window(window);
    if (context) screen.destroy_context(context);
    window = context = 0;
}
