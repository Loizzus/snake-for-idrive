#include "game.h"
#include <math.h>
#include <string.h>

#define PI 3.14159265f
#define SPEED 150.0f
#define BOOST_SPEED 285.0f
#define BOOST_COST 7.0f         /* mass per second */
#define NATURAL 560             /* food that is always there */
#define CELL 64
#define CELLS 64
#define NEAR 360.0f

const char *const snake_names[NAMES] = { "Ziggy", "Noodle", "Slinky", "Mamba", "Pickle", "Viper", "Spaghetti", "Cobra", "Wiggles", "Turbo",
    "Python", "Biscuit", "Fang", "Zorro", "Doodle", "Asphalt", "Monty", "Sizzle", "Boa", "Rocket", "Kiwi", "Twister", "Pretzel", "Comet" };

/* ---- numbers: the head unit's maths library is only asked for one table ---- */

static float waves[4096];

void game_init(void) { for (int i = 0; i < 4096; ++i) waves[i] = (float)sin(i * 6.283185307179586 / 4096); }
static int32_t turns(float r) { float v = r * (4096 / (2 * PI)); return (int32_t)(v < 0 ? v - 0.5f : v + 0.5f); }
float sine(float r) { return waves[turns(r) & 4095]; }
float cosine(float r) { return waves[(turns(r) + 1024) & 4095]; }
float root(float v) { return v > 0 ? __builtin_sqrtf(v) : 0; }

float direction(float x, float y)
{
    float ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
    if (ax + ay == 0) return 0;
    float q = ax > ay ? ay / ax : ax / ay, s = q * q;
    float a = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * q + q;
    if (ay > ax) a = PI / 2 - a;
    if (x < 0) a = PI - a;
    return y < 0 ? -a : a;
}

float wrapped(float r)
{
    while (r > PI) r -= 2 * PI;
    while (r < -PI) r += 2 * PI;
    return r;
}

static uint32_t draw(struct game *g)
{
    g->random ^= g->random << 13;
    g->random ^= g->random >> 17;
    g->random ^= g->random << 5;
    return g->random;
}
static int below(struct game *g, int n) { return (int)((draw(g) >> 8) % (uint32_t)n); }
static float part(struct game *g) { return (float)(draw(g) >> 8) / 16777216.0f; }
static float squared(float x, float y) { return x * x + y * y; }

/* ---- snakes ---- */

float snake_radius(const struct snake *s) { return 11 + 16 * s->mass / (s->mass + 350); }
static int points_of(float mass) { int n = (int)((110 + mass * 4) / STEP); return n > POINTS - 2 ? POINTS - 2 : n; }
float snake_length(const struct snake *s) { return s->count > 1 ? (s->count - 1) * STEP : 0; }
static const struct point *body(const struct snake *s, int i) { return &s->body[(s->newest - i) & (POINTS - 1)]; }

int snake_at(const struct snake *s, float behind, struct point *out)
{
    struct point a = { s->x, s->y }, b;
    float f;
    if (s->count < 1 || behind > snake_length(s)) return 0;
    if (behind < s->since) { b = *body(s, 0); f = behind / s->since; }
    else {
        float d = (behind - s->since) / STEP;
        int i = (int)d;
        if (i + 1 >= s->count) return 0;
        a = *body(s, i);
        b = *body(s, i + 1);
        f = d - i;
    }
    out->x = a.x + (b.x - a.x) * f;
    out->y = a.y + (b.y - a.y) * f;
    return 1;
}

/* Laid out in a straight line behind the head. */
static void place(struct game *g, struct snake *s, float x, float y, float mass)
{
    s->x = x;
    s->y = y;
    s->dir = s->want = direction(-x, -y) + (part(g) - 0.5f);
    s->mass = mass;
    s->since = s->shed = 0;
    s->alive = 1;
    s->boost = s->wait = s->think = s->hunts = 0;
    s->safe = 2 * TICKS;
    s->count = points_of(mass);
    if (s->count > 20) s->count = 20;           /* the rest grows out of it */
    s->newest = s->count - 1;
    for (int i = 0; i < s->count; ++i) {
        struct point *p = &s->body[(s->newest - i) & (POINTS - 1)];
        p->x = x - cosine(s->dir) * STEP * i;
        p->y = y - sine(s->dir) * STEP * i;
    }
}

/* Of a few places, the one farthest from every body. */
static void find_room(struct game *g, int self, float *x, float *y)
{
    float best = -1;
    for (int t = 0; t < 12; ++t) {
        float a = part(g) * 2 * PI, r = root(part(g)) * (ARENA - 250), nearest = 1e9f;
        float px = cosine(a) * r, py = sine(a) * r;
        for (int k = 0; k < SNAKES; ++k) {
            const struct snake *s = &g->snake[k];
            if (k == self || !s->alive) continue;
            for (int i = 0; i < s->count; i += 8) {
                float d = squared(body(s, i)->x - px, body(s, i)->y - py);
                if (k == 0) d *= 0.4f;          /* nobody appears right beside the player */
                if (d < nearest) nearest = d;
            }
        }
        if (nearest > best) { best = nearest; *x = px; *y = py; }
    }
}

static void new_rival(struct game *g, int k, int first)
{
    struct snake *s = &g->snake[k];
    float x = 0, y = 0, player = g->snake[0].alive ? g->snake[0].mass : START_MASS;
    int name, taken;
    do {
        name = below(g, NAMES);
        taken = 0;
        for (int i = 1; i < SNAKES; ++i) taken |= i != k && g->snake[i].name == name;
    } while (taken);
    s->name = name;
    s->colour = k;
    find_room(g, k, &x, &y);
    /* At first a mixed crowd. Later they come in larger, as the player grows. */
    float mass = first ? START_MASS + part(g) * part(g) * 180 : START_MASS + part(g) * (30 + (player > 600 ? 600 : player) * 0.5f);
    place(g, s, x, y, mass);
}

/* ---- food ---- */

static void grow_food(struct game *g, struct food *f)
{
    float a = part(g) * 2 * PI, r = root(part(g)) * (ARENA - 30);
    f->x = cosine(a) * r;
    f->y = sine(a) * r;
    f->value = below(g, 8) ? 1 : 2;
    f->colour = below(g, COLOURS);
}

static void drop_food(struct game *g, float x, float y, int value, int colour)
{
    int at = -1;
    if (squared(x, y) > (ARENA - 12) * (ARENA - 12)) return;
    for (int i = NATURAL; i < FOODS && at < 0; ++i) if (!g->food[i].value) at = i;
    if (at < 0) at = NATURAL + below(g, FOODS - NATURAL);
    struct food f = { x, y, (int16_t)value, (int16_t)colour };
    g->food[at] = f;
}

static void feed(struct game *g)
{
    for (int k = 0; k < SNAKES; ++k) {
        struct snake *s = &g->snake[k];
        float r = snake_radius(s) + 6, pull = r + 34;
        if (!s->alive) continue;
        for (int i = 0; i < FOODS; ++i) {
            struct food *f = &g->food[i];
            float dx = s->x - f->x, dy = s->y - f->y;
            if (!f->value || dx > pull || dx < -pull || dy > pull || dy < -pull) continue;
            float d = squared(dx, dy);
            if (d > pull * pull) continue;
            if (d > r * r) {                    /* drawn in by the mouth */
                f->x += dx * 0.12f;
                f->y += dy * 0.12f;
                continue;
            }
            s->mass += f->value;
            if (k == 0) { g->score += f->value * 10; ++g->ate; }
            if (i < NATURAL) grow_food(g, f); else f->value = 0;
        }
    }
}

/* ---- where the bodies are: a grid made anew for every step ---- */

static int16_t cell[CELLS * CELLS], next_in_cell[SNAKES * POINTS];

static int cell_of(float v) { int c = (int)((v + CELLS * CELL / 2) / CELL); return c < 0 ? 0 : c >= CELLS ? CELLS - 1 : c; }

static void build_grid(const struct game *g)
{
    memset(cell, -1, sizeof cell);
    for (int k = 0; k < SNAKES; ++k) {
        const struct snake *s = &g->snake[k];
        for (int i = 0; s->alive && i < s->count; ++i) {
            const struct point *p = body(s, i);
            int at = cell_of(p->y) * CELLS + cell_of(p->x), id = k * POINTS + i;
            next_in_cell[id] = cell[at];
            cell[at] = (int16_t)id;
        }
    }
}

/* The snake whose body is within reach of a place, or -1. reach is without that body's own thickness. */
static int touches(const struct game *g, int self, float x, float y, float reach)
{
    int x0 = cell_of(x - reach - 28), x1 = cell_of(x + reach + 28), y0 = cell_of(y - reach - 28), y1 = cell_of(y + reach + 28);
    for (int cy = y0; cy <= y1; ++cy)
        for (int cx = x0; cx <= x1; ++cx)
            for (int id = cell[cy * CELLS + cx]; id >= 0; id = next_in_cell[id]) {
                int k = id / POINTS;
                if (k == self || !g->snake[k].alive) continue;
                const struct point *p = body(&g->snake[k], id % POINTS);
                float r = reach + snake_radius(&g->snake[k]);
                if (squared(p->x - x, p->y - y) < r * r) return k;
            }
    return -1;
}

/* ---- rivals ---- */

static float cleverness(const struct game *g) { float m = g->snake[0].mass / 400; return m > 1 ? 1 : m; }

static float free_way(const struct game *g, int k, float dir, float far)
{
    const struct snake *s = &g->snake[k];
    float r = snake_radius(s), c = cosine(dir), n = sine(dir);
    for (float d = r + 14; d < far; d += 24) {
        float x = s->x + c * d, y = s->y + n * d;
        if (squared(x, y) > (ARENA - r - 20) * (ARENA - r - 20) || touches(g, k, x, y, r * 0.8f + 4) >= 0) return d;
    }
    return far;
}

static void think(struct game *g, int k)
{
    static const float looks[] = { 0, 0.45f, -0.45f, 0.95f, -0.95f, 1.6f, -1.6f, 2.4f, -2.4f };
    struct snake *s = &g->snake[k];
    const struct snake *p = &g->snake[0];
    float clever = g->demo ? 0.5f : cleverness(g), aim = s->want, best = 0, far = 130 + 110 * clever;
    s->think = 5 + below(g, 6) + (int)(8 * (1 - clever));
    s->boost = 0;
    for (int i = 0; i < FOODS; ++i) {
        const struct food *f = &g->food[i];
        float dx = f->x - s->x, dy = f->y - s->y, d;
        if (!f->value || dx > NEAR || dx < -NEAR || dy > NEAR || dy < -NEAR) continue;
        d = squared(dx, dy);
        float ahead = dx * cosine(s->dir) + dy * sine(s->dir), worth = f->value / (d + 900);
        if (ahead < 0) worth *= 0.25f;          /* turning round costs time */
        if (worth > best) { best = worth; aim = direction(dx, dy); }
    }
    if (best == 0) aim = direction(-s->x, -s->y);
    /* Cutting the player off: aim for a place in front of the head. */
    if (!g->demo && k && p->alive && !p->safe) {
        float d = squared(p->x - s->x, p->y - s->y);
        if (!s->hunts && d < 420 * 420 && s->mass > 25 && part(g) < 0.004f + 0.035f * clever) s->hunts = 2 * TICKS + below(g, 3 * TICKS);
        if (s->hunts > 0 && d < 600 * 600) {
            float lead = 90 + root(d) * 0.55f;
            aim = direction(p->x + cosine(p->dir) * lead - s->x, p->y + sine(p->dir) * lead - s->y);
            s->boost = s->mass > 30 && d > 120 * 120;
        }
    }
    float way = -1e9f, chosen = aim;
    for (unsigned i = 0; i < sizeof looks / sizeof looks[0]; ++i) {
        float dir = aim + looks[i], room = free_way(g, k, dir, far), bend = looks[i] < 0 ? -looks[i] : looks[i];
        float turn = wrapped(dir - s->dir);
        float value = room - bend * 14 - (turn < 0 ? -turn : turn) * (room < far ? 3 : 8);
        if (value > way) { way = value; chosen = dir; }
        if (i == 0 && room >= far) break;
    }
    if (free_way(g, k, s->dir, 80) < 80) { s->boost = 0; s->think = 3; }
    s->want = wrapped(chosen);
}

/* ---- one step ---- */

static void move(struct game *g, int k)
{
    struct snake *s = &g->snake[k];
    float r = snake_radius(s), rate = 4.6f / (1 + (r - 11) / 22) / TICKS, turn = wrapped(s->want - s->dir);
    int boost = s->boost && s->mass > START_MASS + 1;
    s->dir = wrapped(s->dir + (turn > rate ? rate : turn < -rate ? -rate : turn));
    float go = (boost ? BOOST_SPEED : SPEED) / TICKS;
    s->x += cosine(s->dir) * go;
    s->y += sine(s->dir) * go;
    s->since += go;
    while (s->since >= STEP) {
        s->since -= STEP;
        s->newest = (s->newest + 1) & (POINTS - 1);
        s->body[s->newest].x = s->x - cosine(s->dir) * s->since;
        s->body[s->newest].y = s->y - sine(s->dir) * s->since;
        int most = points_of(s->mass);
        if (s->count < most) ++s->count;
        else if (s->count > most) --s->count;           /* it was shortened by boosting */
    }
    if (boost) {
        s->mass -= BOOST_COST / TICKS;
        s->shed += BOOST_COST / TICKS;
        if (s->shed >= 2) {
            const struct point *tail = body(s, s->count - 1);
            s->shed -= 2;
            drop_food(g, tail->x, tail->y, 1, s->colour);
        }
    }
    s->boost = boost;
    if (s->safe > 0) --s->safe;
    if (s->hunts > 0) --s->hunts;
}

static void die(struct game *g, int k)
{
    struct snake *s = &g->snake[k];
    int every = s->count > 200 ? 6 : 3, pieces = s->count / every + 1, value = (int)(s->mass * 0.6f / pieces) + 1;
    for (int i = 0; i < s->count; i += every)
        drop_food(g, body(s, i)->x + (part(g) - 0.5f) * 20, body(s, i)->y + (part(g) - 0.5f) * 20, value > 12 ? 12 : value, s->colour);
    s->alive = 0;
    s->boost = 0;
    s->wait = 2 * TICKS + below(g, 3 * TICKS);
}

int game_step(struct game *g, int boost)
{
    int said = 0, ate = g->ate, crashed[SNAKES];
    ++g->ticks;
    build_grid(g);
    if (!g->demo) g->snake[0].boost = boost;
    for (int k = 0; k < SNAKES; ++k) {
        struct snake *s = &g->snake[k];
        if (!s->alive) {
            if ((k || g->demo) && --s->wait <= 0) { new_rival(g, k, 0); if (!k) s->name = -1; }
            continue;
        }
        if ((k || g->demo) && --s->think <= 0) think(g, k);
        move(g, k);
    }
    build_grid(g);
    /* All crashes first, then their results: two heads that meet both end. */
    for (int k = 0; k < SNAKES; ++k) {
        const struct snake *s = &g->snake[k];
        crashed[k] = -2;
        if (!s->alive) continue;
        float r = snake_radius(s);
        if (squared(s->x, s->y) > (ARENA - r) * (ARENA - r)) crashed[k] = -1;
        else if (!s->safe) {
            int into = touches(g, k, s->x, s->y, r * 0.55f);
            if (into >= 0 && !g->snake[into].safe) crashed[k] = into;
        }
    }
    for (int k = 0; k < SNAKES; ++k) {
        if (crashed[k] == -2) continue;
        if (!k && !g->demo) { g->killer = crashed[k]; said |= SAID_DEAD; }
        else if (!crashed[k] && !g->demo) {
            ++g->rivals;
            g->score += RIVAL_POINTS;
            g->beaten = g->snake[k].name;
            said |= SAID_RIVAL;
        }
        die(g, k);
    }
    feed(g);
    if (g->ate != ate) said |= SAID_EAT;
    if ((int)g->snake[0].mass > g->longest) g->longest = (int)g->snake[0].mass;
    return said;
}

void game_steer(struct game *g, float radians)
{
    struct snake *s = &g->snake[0];
    /* Never more than most of a half turn ahead of the snake, or it would turn the other way round. */
    float ahead = wrapped(s->want - s->dir) + radians;
    if (ahead > 2.8f) ahead = 2.8f;
    if (ahead < -2.8f) ahead = -2.8f;
    s->want = wrapped(s->dir + ahead);
}

void game_new(struct game *g, uint32_t seed, int demo)
{
    memset(g, 0, sizeof *g);
    g->random = seed ? seed : 1;
    g->demo = demo;
    g->killer = -1;
    for (int i = 0; i < 8; ++i) draw(g);
    for (int i = 0; i < NATURAL; ++i) grow_food(g, &g->food[i]);
    for (int k = 0; k < SNAKES; ++k) g->snake[k].name = -1;
    /* The player first, in the middle of things; the rivals then keep away. */
    place(g, &g->snake[0], (part(g) - 0.5f) * 500, (part(g) - 0.5f) * 500, demo ? 90 : START_MASS);
    for (int k = 1; k < SNAKES; ++k) new_rival(g, k, 1);
    g->longest = (int)START_MASS;
}

/* v == v is false for a NaN. */
static int within(float v, float most) { return v == v && v >= -most && v <= most; }

int game_valid(const struct game *g)
{
    if (!g->random || g->demo) return 0;
    for (int k = 0; k < SNAKES; ++k) {
        const struct snake *s = &g->snake[k];
        if (!within(s->x, ARENA) || !within(s->y, ARENA) || !within(s->dir, 4) || !within(s->want, 4) || !within(s->mass, 1e6f) ||
            s->mass < 0 || !within(s->since, STEP) || s->since < 0 || !within(s->shed, 100) || s->count < 0 || s->count > POINTS ||
            s->newest < 0 || s->newest >= POINTS || s->colour < 0 || s->colour >= COLOURS || s->name < -1 || s->name >= NAMES) return 0;
        for (int i = 0; i < POINTS; ++i) if (!within(s->body[i].x, 2 * ARENA) || !within(s->body[i].y, 2 * ARENA)) return 0;
    }
    for (int i = 0; i < FOODS; ++i)
        if (!within(g->food[i].x, ARENA) || !within(g->food[i].y, ARENA) || g->food[i].colour < 0 || g->food[i].colour >= COLOURS) return 0;
    return g->snake[0].alive && g->beaten >= 0 && g->beaten < NAMES;
}
