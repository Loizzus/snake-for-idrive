#include "draw.h"
#include "font.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SOLID 0xFF000000u
#define WHITE 0xFFFFFFFFu
#define DIM 0xFFBCCBDDu
#define GOLD 0xFFFFD257u
#define TILE_W 64               /* the pattern on the ground repeats after this */
#define TILE_H 112
#define MAX_SIDE 4096

static uint32_t *canvas, *ground;
static int width, height;
static float camera_x, camera_y, lead_x, lead_y;

/* Bright, and easy to tell apart on a dark ground. The first is the player's. */
static const uint32_t colours[COLOURS] = {
    0x2EE6A6, 0xFF3B4E, 0x3D8BFF, 0xFFC21A, 0xA64DFF, 0xFF7A1A, 0x7FE02A, 0x27D8F0, 0xFF5FD2, 0xFFF59A, 0xCDBEFF, 0xA0602C, 0xFFAFA0
};

/* ---- mixing ---- */

static uint32_t mix(uint32_t under, uint32_t over, unsigned a)          /* a: 0 to 256 */
{
    uint32_t rb = (under & 0xFF00FF) * (256 - a) + (over & 0xFF00FF) * a, g = (under & 0xFF00) * (256 - a) + (over & 0xFF00) * a;
    return SOLID | (rb >> 8 & 0xFF00FF) | (g >> 8 & 0xFF00);
}

static uint32_t lighten(uint32_t a, uint32_t b)                         /* a sum that stops at full brightness */
{
    uint32_t rb = (a & 0xFF00FF) + (b & 0xFF00FF), g = (a & 0xFF00) + (b & 0xFF00), over = rb & 0x1000100;
    rb |= over - (over >> 8);
    over = g & 0x10000;
    g |= over - (over >> 8);
    return SOLID | (rb & 0xFF00FF) | (g & 0xFF00);
}

static uint32_t scaled(uint32_t c, float f)
{
    uint32_t out = 0;
    for (int shift = 0; shift < 24; shift += 8) {
        int v = (int)((c >> shift & 255) * f);
        out |= (uint32_t)(v > 255 ? 255 : v) << shift;
    }
    return out;
}

/* ---- sprites: made once, or when a snake has grown by a pixel ---- */

struct sprite { int side; uint32_t *pixels; };          /* the top byte is how much it covers, 0 to 255 */
enum { BALL_SIDE = 64, GLOWS = 3 };
static uint32_t ball_pixels[SNAKES][2][BALL_SIDE * BALL_SIDE];
static int ball_radius[SNAKES], ball_colour[SNAKES];
static struct sprite glow[COLOURS][GLOWS], boost_glow[COLOURS];

static void make_ball(uint32_t *to, int side, float r, uint32_t colour)
{
    for (int y = 0; y < side; ++y)
        for (int x = 0; x < side; ++x) {
            float dx = x + 0.5f - side / 2.0f, dy = y + 0.5f - side / 2.0f, d = root(dx * dx + dy * dy), cover = r + 0.5f - d;
            float hx = dx + r * 0.3f, hy = dy + r * 0.35f, light = 1.18f - 0.62f * (hx * hx + hy * hy) / (r * r);
            if (cover > 1) cover = 1;
            if (light < 0.34f) light = 0.34f;
            to[y * side + x] = cover <= 0 ? 0 : (uint32_t)(cover * 255) << 24 | scaled(colour, light);
        }
}

static int make_glow(struct sprite *s, int side, float core, uint32_t colour, float strength)
{
    if (!(s->pixels = malloc((size_t)side * side * 4))) return -1;
    s->side = side;
    for (int y = 0; y < side; ++y)
        for (int x = 0; x < side; ++x) {
            float dx = x + 0.5f - side / 2.0f, dy = y + 0.5f - side / 2.0f, d = root(dx * dx + dy * dy), half = side / 2.0f;
            float halo = d < half ? (1 - d / half) * (1 - d / half) * strength : 0, middle = core + 0.5f - d;
            middle = middle > 1 ? 1 : middle < 0 ? 0 : middle;
            uint32_t c = scaled(colour, halo + middle * 0.8f);
            s->pixels[y * side + x] = lighten(c, scaled(0xFFFFFF, middle * 0.35f)) & 0xFFFFFF;
        }
    return 0;
}

struct cut { int x0, y0, x1, y1; };
static int clip(int x, int y, int side, struct cut *c)  /* x, y: the corner. What of it is on the screen */
{
    c->x0 = x < 0 ? -x : 0;
    c->y0 = y < 0 ? -y : 0;
    c->x1 = x + side > width ? width - x : side;
    c->y1 = y + side > height ? height - y : side;
    return c->x0 < c->x1 && c->y0 < c->y1;
}

static void draw_ball(const uint32_t *from, int side, int cx, int cy)
{
    struct cut c;
    int x = cx - side / 2, y = cy - side / 2;
    if (!clip(x, y, side, &c)) return;
    for (int j = c.y0; j < c.y1; ++j) {
        const uint32_t *s = from + j * side;
        uint32_t *d = canvas + (y + j) * width + x;
        for (int i = c.x0; i < c.x1; ++i) {
            uint32_t p = s[i], a = p >> 24;
            if (a == 255) d[i] = p;
            else if (a) d[i] = mix(d[i], p, a);
        }
    }
}

static void draw_glow(const struct sprite *g, int cx, int cy)
{
    struct cut c;
    int x = cx - g->side / 2, y = cy - g->side / 2;
    if (!clip(x, y, g->side, &c)) return;
    for (int j = c.y0; j < c.y1; ++j) {
        const uint32_t *s = g->pixels + j * g->side;
        uint32_t *d = canvas + (y + j) * width + x;
        for (int i = c.x0; i < c.x1; ++i) if (s[i]) d[i] = lighten(d[i], s[i]);
    }
}

static void draw_disc(float cx, float cy, float r, uint32_t colour)
{
    for (int y = (int)(cy - r - 1); y <= (int)(cy + r + 1); ++y)
        for (int x = (int)(cx - r - 1); x <= (int)(cx + r + 1); ++x) {
            if (x < 0 || y < 0 || x >= width || y >= height) continue;
            float dx = x + 0.5f - cx, dy = y + 0.5f - cy, cover = r + 0.5f - root(dx * dx + dy * dy);
            if (cover > 0) canvas[y * width + x] = mix(canvas[y * width + x], colour, cover >= 1 ? 256 : (unsigned)(cover * 256));
        }
}

static void shade(int x0, int y0, int x1, int y1, unsigned keep)        /* darkens. keep: of 256 */
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > width) x1 = width;
    if (y1 > height) y1 = height;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            uint32_t p = canvas[y * width + x];
            canvas[y * width + x] = SOLID | ((p & 0xFF00FF) * keep >> 8 & 0xFF00FF) | ((p & 0xFF00) * keep >> 8 & 0xFF00);
        }
}

/* ---- letters ---- */

static int letter(char c) { return c >= 32 && c < 127 ? c - 32 : '?' - 32; }
static int text_width(const char *s, int face)
{
    int w = 0;
    for (; *s; ++s) w += font[face][letter(*s)].advance;
    return w;
}

/* y: the top of the capitals. */
static void draw_text(const char *s, int x, int y, int face, uint32_t colour)
{
    for (; *s; ++s) {
        int g = letter(*s), w = font[face][g].width;
        const uint8_t *cover = font_pixels + font[face][g].at;
        for (int j = 0; j < font[face][g].height; ++j) {
            int ty = y + font[face][g].top + j;
            if (ty < 0 || ty >= height) continue;
            for (int i = 0; i < w; ++i) {
                int tx = x + font[face][g].left + i, a = cover[j * w + i];
                if (a && tx >= 0 && tx < width) canvas[ty * width + tx] = mix(canvas[ty * width + tx], colour, a + (a >> 7));
            }
        }
        x += font[face][g].advance;
    }
}

/* With a dark edge, so that it reads over anything. */
static void draw_label(const char *s, int x, int y, int face, uint32_t colour)
{
    int away = face < LARGE ? 1 : 2;
    draw_text(s, x + away, y + away, face, 0xFF04070C);
    draw_text(s, x, y, face, colour);
}
static void draw_centred(const char *s, int y, int face, uint32_t colour) { draw_label(s, (width - text_width(s, face)) / 2, y, face, colour); }

/* ---- the ground ---- */

/* How far a place is from the edge of its six-sided field. The fields' centres are at (0,0) and (32,56) of each tile. */
static float field_edge(float x, float y)
{
    float best = 1e9f, second = 1e9f;
    for (int j = -1; j <= 2; ++j)
        for (int i = -1; i <= 2; ++i) {
            float dx = x - (i * TILE_W + (j & 1) * TILE_W / 2), dy = y - j * TILE_H / 2, d = root(dx * dx + dy * dy);
            if (d < best) { second = best; best = d; } else if (d < second) second = d;
        }
    return (second - best) / 2;
}

static void make_ground(void)
{
    for (int y = 0; y < TILE_H; ++y) {
        uint32_t *row = ground + y * (width + TILE_W);
        for (int x = 0; x < TILE_W; ++x) {
            float e = field_edge(x + 0.5f, y + 0.5f), in = (e - 1.5f) / 3;
            in = in < 0 ? 0 : in > 1 ? 1 : in;
            float deep = e > 28 ? 1 : e / 28;
            row[x] = mix(SOLID | 0x080C16, SOLID | scaled(0x1D2C46, 1.05f - 0.42f * deep), (unsigned)(in * 256));
        }
        for (int x = TILE_W; x < width + TILE_W; ++x) row[x] = row[x - TILE_W];
    }
}

static int modulo(int a, int b) { int m = a % b; return m < 0 ? m + b : m; }

/* left, top: the place in the arena at the corner of the screen. Outside the arena the ground is red. */
static void draw_ground(int left, int top)
{
    const float in = ARENA - 5, out = ARENA + 5;
    for (int y = 0; y < height; ++y) {
        float ay = (float)(top + y);
        uint32_t *to = canvas + y * width;
        memcpy(to, ground + modulo(top + y, TILE_H) * (width + TILE_W) + modulo(left, TILE_W), (size_t)width * 4);
        int far = (int)root(out * out - ay * ay), near = (int)root(in * in - ay * ay);
        if (-near <= left && near >= left + width) continue;
        for (int x = 0; x < width; ++x) {
            int ax = left + x, d = ax < 0 ? -ax : ax;
            if (d < near) { if (ax < 0) x = near - left - 1; continue; }        /* straight on to the other side */
            to[x] = d > far ? mix(to[x], SOLID | 0x5A0716, 170) : SOLID | 0xFF3352;
        }
    }
}

/* ---- snakes ---- */

static const uint32_t *balls(const struct game *g, int k, int *side)
{
    const struct snake *s = &g->snake[k];
    int r = (int)(snake_radius(s) + 0.5f);
    *side = 2 * r + 4;
    if (ball_radius[k] != r || ball_colour[k] != s->colour) {
        ball_radius[k] = r;
        ball_colour[k] = s->colour;
        make_ball(ball_pixels[k][0], *side, (float)r, colours[s->colour]);
        make_ball(ball_pixels[k][1], *side, (float)r, scaled(colours[s->colour], 0.62f));
    }
    return ball_pixels[k][0];
}

static void draw_snake(const struct game *g, int k, int left, int top)
{
    const struct snake *s = &g->snake[k];
    int side, margin = 60;
    struct point p;
    if (!s->alive || (s->safe && !g->demo && !k && s->safe / 8 % 2)) return;     /* blinks while nothing can touch it */
    const uint32_t *ball = balls(g, k, &side);
    float r = snake_radius(s), apart = r * 0.55f;
    int n = (int)(snake_length(s) / apart);
    if (s->boost)
        for (int i = n; i >= 0; i -= 3)
            if (snake_at(s, i * apart, &p)) draw_glow(&boost_glow[s->colour], (int)p.x - left, (int)p.y - top);
    for (int i = n; i >= 0; --i) {
        if (!snake_at(s, i * apart, &p)) continue;
        int x = (int)(p.x - left + 0.5f), y = (int)(p.y - top + 0.5f);
        if (x < -margin || y < -margin || x > width + margin || y > height + margin) continue;
        draw_ball(ball + (i / 4 & 1) * BALL_SIDE * BALL_SIDE, side, x, y);
    }
    float c = cosine(s->dir), n1 = sine(s->dir), look = wrapped(s->want - s->dir), lc, ls;
    look = s->dir + (look > 0.9f ? 0.9f : look < -0.9f ? -0.9f : look);
    lc = cosine(look);
    ls = sine(look);
    for (int e = -1; e <= 1; e += 2) {
        float x = s->x - left + c * r * 0.38f - n1 * r * 0.5f * e, y = s->y - top + n1 * r * 0.38f + c * r * 0.5f * e;
        if (x < -margin || y < -margin || x > width + margin || y > height + margin) return;
        draw_disc(x, y, r * 0.38f, WHITE);
        draw_disc(x + lc * r * 0.15f, y + ls * r * 0.15f, r * 0.21f, 0xFF10131A);
    }
}

/* ---- what is written over the game ---- */

static const char *name_of(const struct game *g, int k) { return !k || g->snake[k].name < 0 ? "You" : snake_names[g->snake[k].name]; }

static void draw_leaders(const struct game *g)
{
    int order[SNAKES], n = 0, rank = 0, x = width - 236, y = 20;
    char line[32];
    for (int k = 0; k < SNAKES; ++k) {
        if (!g->snake[k].alive) continue;
        int at = n++;
        for (; at && g->snake[order[at - 1]].mass < g->snake[k].mass; --at) order[at] = order[at - 1];
        order[at] = k;
    }
    for (int i = 0; i < n; ++i) if (!order[i]) rank = i;
    shade(x - 14, 8, width - 8, y + 5 * 27 + 6, 120);
    for (int row = 0; row < 5 && row < n; ++row, y += 27) {
        int i = row == 4 && rank > 4 ? rank : row, k = order[i];        /* the player is always on the list */
        uint32_t c = k ? SOLID | colours[g->snake[k].colour] : WHITE;
        snprintf(line, sizeof line, "%d", i + 1);
        draw_text(line, x, y, SMALL, DIM);
        draw_text(name_of(g, k), x + 34, y, SMALL, c);
        snprintf(line, sizeof line, "%d", (int)g->snake[k].mass);
        draw_text(line, width - 20 - text_width(line, SMALL), y, SMALL, c);
    }
}

static void draw_map(const struct game *g)
{
    const int r = 54, cx = width - r - 16, cy = height - r - 14;
    for (int y = -r; y <= r; ++y) {
        int half = (int)root((float)(r * r - y * y));
        shade(cx - half, cy + y, cx + half, cy + y + 1, 90);
    }
    for (int k = SNAKES - 1; k >= 0; --k) {
        const struct snake *s = &g->snake[k];
        struct point p;
        if (!s->alive) continue;
        for (float d = 0; snake_at(s, d, &p); d += 60)
            draw_disc(cx + p.x * r / ARENA, cy + p.y * r / ARENA, k ? 1.0f : 1.6f, k ? SOLID | scaled(colours[s->colour], 0.8f) : WHITE);
    }
    draw_disc(cx + g->snake[0].x * r / ARENA, cy + g->snake[0].y * r / ARENA, 3.5f, WHITE);
}

static void draw_numbers(const struct game *g, const struct view *v)
{
    char line[48];
    shade(8, 8, 226, 118, 120);
    snprintf(line, sizeof line, "%d", g->score);
    draw_text(line, 22, 20, LARGE, v->best_score && g->score > v->best_score ? GOLD : WHITE);
    snprintf(line, sizeof line, "Length %d", (int)g->snake[0].mass);
    draw_text(line, 22, 70, SMALL, DIM);
    snprintf(line, sizeof line, "Best %d", v->best_score > g->score ? v->best_score : g->score);
    draw_text(line, 22, 95, SMALL, DIM);
}

static void draw_title(const struct view *v)
{
    static const char title[] = "SNAKE";
    char line[80];
    int x = (width - text_width(title, HUGE_SIZE)) / 2;
    shade(0, 0, width, height, 110);
    for (int i = 0; title[i]; ++i) {            /* every letter in a snake's colour */
        char one[2] = { title[i], 0 };
        if (*one != ' ') draw_glow(&boost_glow[i % COLOURS], x + text_width(one, HUGE_SIZE) / 2, 112);
        draw_label(one, x, 76, HUGE_SIZE, SOLID | colours[i % COLOURS]);
        x += text_width(one, HUGE_SIZE);
    }
    draw_centred(v->saved ? "Push the knob to carry on" : "Push the knob to play", 206, LARGE, WHITE);
    draw_centred("Turn: steer      Hold down: go faster      BACK: leave", 284, MEDIUM, DIM);
    draw_centred(v->saved ? "Tilt the knob down for a new game" : "Eat the lights. Make the others crash into you.", 326, MEDIUM, DIM);
    if (v->best_score) {
        snprintf(line, sizeof line, "Best score %d      Longest %d", v->best_score, v->best_length);
        draw_centred(line, 380, MEDIUM, GOLD);
    }
    draw_centred(v->silent ? "Nothing is heard from the controller" :
                 v->sound ? "Sound is on, the radio is silent. Tilt the knob up: off" : "Sound is off. Tilt the knob up: on", height - 42, SMALL, v->silent ? GOLD : DIM);
}

static void draw_dead(const struct game *g, const struct view *v)
{
    char line[80];
    shade(0, 0, width, height, 120);
    if (g->killer < 0) snprintf(line, sizeof line, "You left the arena");
    else snprintf(line, sizeof line, "%s got you", g->killer ? name_of(g, g->killer) : "A rival");
    draw_centred(line, 60, LARGE, 0xFFFF6B81);
    snprintf(line, sizeof line, "%d", g->score);
    draw_centred(line, 128, HUGE_SIZE, v->new_best ? GOLD : WHITE);
    if (v->new_best) draw_centred("New best score!", 226, MEDIUM, GOLD);
    else { snprintf(line, sizeof line, "Best %d", v->best_score); draw_centred(line, 226, MEDIUM, DIM); }
    snprintf(line, sizeof line, "Length %d      Rivals beaten %d", g->longest, g->rivals);
    draw_centred(line, 272, MEDIUM, DIM);
    draw_centred("Push the knob to play again", 350, LARGE, WHITE);
}

/* ---- all of it ---- */

int draw_init(int w, int h)
{
    if (w < 640 || h < 360 || w > MAX_SIDE || h > MAX_SIDE) return -1;
    width = w;
    height = h;
    if (!(canvas = malloc((size_t)w * h * 4)) || !(ground = malloc((size_t)(w + TILE_W) * TILE_H * 4))) return -1;
    make_ground();
    for (int c = 0; c < COLOURS; ++c) {
        if (make_glow(&glow[c][0], 44, 5, colours[c], 0.75f) || make_glow(&glow[c][1], 56, 6.5f, colours[c], 0.8f) ||
            make_glow(&glow[c][2], 72, 9, colours[c], 0.85f) || make_glow(&boost_glow[c], 110, 0, colours[c], 0.30f)) return -1;
    }
    return 0;
}

void draw_cut(const struct game *g)
{
    camera_x = g->snake[0].x;
    camera_y = g->snake[0].y;
    lead_x = lead_y = 0;
}

void draw_scene(const struct game *g, const struct view *v)
{
    const struct snake *me = &g->snake[0];
    char line[64];
    if (me->alive) {            /* the display is wide and low: look further ahead when going up or down */
        lead_x += (cosine(me->dir) * width * 0.08f - lead_x) * 0.04f;
        lead_y += (sine(me->dir) * height * 0.20f - lead_y) * 0.04f;
        camera_x = me->x;
        camera_y = me->y;
    }
    int left = (int)(camera_x + lead_x + 100000.5f) - 100000 - width / 2, top = (int)(camera_y + lead_y + 100000.5f) - 100000 - height / 2;
    draw_ground(left, top);
    for (int i = 0; i < FOODS; ++i) {
        const struct food *f = &g->food[i];
        if (!f->value) continue;
        float phase = g->ticks * 0.05f + i;
        int size = f->value > 4 ? 2 : f->value > 1;
        draw_glow(&glow[f->colour][size], (int)(f->x + cosine(phase) * 2 + 100000) - 100000 - left, (int)(f->y + sine(phase * 0.8f) * 2 + 100000) - 100000 - top);
    }
    for (int k = SNAKES - 1; k >= 0; --k) draw_snake(g, k, left, top);
    if (v->page == PAGE_TITLE) { draw_title(v); return; }
    if (v->page == PAGE_DEAD) { draw_dead(g, v); return; }
    for (int k = 1; k < SNAKES; ++k) {
        const struct snake *s = &g->snake[k];
        int x = (int)s->x - left, y = (int)s->y - top;
        if (s->alive && x > 0 && x < width && y > 0 && y < height) draw_text(name_of(g, k), x + 26, y + 20, SMALL, 0xFFC8D4E2);
    }
    draw_numbers(g, v);
    draw_leaders(g);
    draw_map(g);
    if (v->score_shown) {
        snprintf(line, sizeof line, "%s crashed!  +%d", snake_names[g->beaten], RIVAL_POINTS);
        draw_centred(line, 56, LARGE, GOLD);
    }
    if (v->page == PAGE_COUNT) {
        snprintf(line, sizeof line, "%d", v->number);
        draw_centred(line, height / 2 - 130, HUGE_SIZE, WHITE);
    } else if (v->page == PAGE_PAUSE) {
        shade(0, 0, width, height, 110);
        draw_centred("Paused", height / 2 - 90, HUGE_SIZE, WHITE);
        draw_centred("Push the knob to carry on", height / 2 + 30, LARGE, DIM);
    }
}

void draw_message(const char *title, const char *more)
{
    for (int i = 0; i < width * height; ++i) canvas[i] = SOLID;
    draw_centred(title, height / 2 - 50, LARGE, WHITE);
    draw_centred(more, height / 2 + 30, MEDIUM, DIM);
}

void draw_copy(struct frame to)
{
    for (int y = 0; y < height; ++y) memcpy(to.pixels + y * to.stride, canvas + y * width, (size_t)width * 4);
}
