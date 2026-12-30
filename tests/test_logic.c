/* The game's rules and the reading of the car's messages, without a car or a display. */
#include "../src/snake/carbus.h"
#include "../src/snake/game.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

static int failures;
#define CHECK(x) do { if (!(x)) { printf("FAILED %s:%d %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)
static struct game g, h;

static void numbers(void)
{
    for (float a = -3.1f; a < 3.1f; a += 0.01f) {
        CHECK(fabs(sine(a) - sin(a)) < 0.002 && fabs(cosine(a) - cos(a)) < 0.002);
        CHECK(fabs(wrapped(direction(cosine(a) * 7, sine(a) * 7) - a)) < 0.004);
    }
    CHECK(fabs(wrapped(7) - (7 - 6.2831853)) < 0.001 && direction(0, 0) == 0);
}

static void alone(void)         /* nobody else, no food */
{
    game_new(&g, 5, 0);
    for (int k = 1; k < SNAKES; ++k) { g.snake[k].alive = 0; g.snake[k].wait = 1000000; }
    memset(g.food, 0, sizeof g.food);
    g.snake[0].x = g.snake[0].y = 0;
    g.snake[0].dir = g.snake[0].want = 0;
}

static void steering(void)
{
    alone();
    game_steer(&g, 1.0f);
    for (int i = 0; i < 30; ++i) game_step(&g, 0);
    CHECK(fabs(g.snake[0].dir - 1.0f) < 0.01f && g.snake[0].y > 20);        /* clockwise on the screen */
    game_steer(&g, -1.0f);
    for (int i = 0; i < 30; ++i) game_step(&g, 0);
    CHECK(fabs(g.snake[0].dir) < 0.01f);
    for (int i = 0; i < 40; ++i) game_steer(&g, 0.26f);     /* a wild spin: still that way round, and no more than a half turn */
    game_step(&g, 0);
    CHECK(g.snake[0].dir > 0);
    for (int i = 0; i < 90; ++i) game_step(&g, 0);
    CHECK(g.snake[0].dir > 2.7f && g.snake[0].dir < 2.9f);
}

static void boosting(void)
{
    alone();
    g.snake[0].mass = 100;
    float x = g.snake[0].x;
    for (int i = 0; i < 60; ++i) game_step(&g, 0);
    float slow = g.snake[0].x - x, mass = g.snake[0].mass;
    x = g.snake[0].x;
    for (int i = 0; i < 60; ++i) game_step(&g, 1);
    CHECK(g.snake[0].x - x > slow * 1.7f && g.snake[0].mass < mass - 5);
    int dropped = 0;
    for (int i = 0; i < FOODS; ++i) dropped += g.food[i].value;
    CHECK(dropped >= 3);
    for (int i = 0; i < 1200; ++i) { if (g.snake[0].x > 1000) g.snake[0].x = -1000; memset(g.food, 0, sizeof g.food); game_step(&g, 1); }
    CHECK(g.snake[0].mass >= START_MASS && !g.snake[0].boost);      /* a short one cannot */
}

static void growing(void)
{
    alone();
    for (int i = 0; i < 20; ++i) { g.food[600 + i] = (struct food){ 100 + i * 10.0f, 0, 2, 0 }; }
    int ate = 0;
    for (int i = 0; i < 180; ++i) ate += (game_step(&g, 0) & SAID_EAT) != 0;
    CHECK(g.snake[0].mass == START_MASS + 40 && g.score == 400 && g.ate == 20 && ate > 5 && g.longest == START_MASS + 40);
    struct point p;
    CHECK(snake_at(&g.snake[0], 100, &p) && fabs(g.snake[0].x - p.x - 100) < 2);
    CHECK(!snake_at(&g.snake[0], 99999, &p));
}

static void crashing(void)
{
    alone();
    int said = 0;
    for (int i = 0; i < 1200 && !(said & SAID_DEAD); ++i) said |= game_step(&g, 0);
    CHECK(said & SAID_DEAD && g.killer == -1 && !g.snake[0].alive);

    alone();                    /* a rival into the player's side */
    struct snake *me = &g.snake[0], *r = &g.snake[1];
    me->mass = 100;
    for (int i = 0; i < 180; ++i) game_step(&g, 0);
    struct point side;
    CHECK(snake_at(me, 100, &side));
    *r = *me;
    r->x = side.x; r->y = side.y + 45; r->dir = r->want = -1.5708f; r->count = 1; r->safe = 0; r->think = 1000; r->name = 3; r->mass = 200;
    r->body[r->newest].x = r->x; r->body[r->newest].y = r->y;
    said = 0;
    for (int i = 0; i < 30; ++i) said |= game_step(&g, 0);
    CHECK(said == SAID_RIVAL && g.rivals == 1 && g.score >= RIVAL_POINTS && g.beaten == 3 && !r->alive && me->alive);
    int left = 0;
    for (int i = 0; i < FOODS; ++i) left += g.food[i].value;
    CHECK(left > 0);

    alone();                    /* over one's own body: nothing happens */
    me->mass = 300;
    said = 0;
    for (int i = 0; i < 900; ++i) { game_steer(&g, 0.05f); said |= game_step(&g, 0); }
    CHECK(!(said & SAID_DEAD));
}

/* Many whole games without a player: rivals last, eat, and nothing leaves its limits. */
static void long_games(void)
{
    long rivals_alive = 0, steps = 0;
    float biggest = 0;
    for (int seed = 1; seed <= 6; ++seed) {
        game_new(&g, seed * 7919, seed % 2);
        for (int i = 0; i < 60 * 150; ++i, ++steps) {
            if (!g.demo && i % 40 == 0) game_steer(&g, (i / 40 % 5 - 2) * 0.5f);
            game_step(&g, i % 300 < 60);
            for (int k = 1; k < SNAKES; ++k) { rivals_alive += g.snake[k].alive; if (g.snake[k].mass > biggest) biggest = g.snake[k].mass; }
        }
        int demo = g.demo, alive = g.snake[0].alive;
        g.demo = 0;
        g.snake[0].alive = 1;
        CHECK(game_valid(&g));
        for (int k = 0; k < SNAKES; ++k) CHECK(g.snake[k].colour == k);      /* no two alike */
        g.demo = demo;
        g.snake[0].alive = alive;
    }
    printf("     rivals alive %.1f of 12, the largest %d\n", (double)rivals_alive / steps, (int)biggest);
    CHECK(rivals_alive > steps * 9 && biggest > 150);
    game_new(&g, 9, 0);
    h = g;
    CHECK(game_valid(&g));
    for (int i = 0; i < 500; ++i) { game_step(&g, 0); game_step(&h, 0); }
    CHECK(!memcmp(&g, &h, sizeof g));                       /* a saved game goes on exactly as it was */
    memset(&h.snake[3].x, 0xFF, 4); CHECK(!game_valid(&h));
    h = g; h.snake[2].count = 9999; CHECK(!game_valid(&h));
}

static struct input_event e[CARBUS_EVENTS];
static int send(struct carbus *b, int block, int inst, int fkt, const char *d, int n) { return carbus_message(b, block, inst, fkt, 0xC, (const uint8_t *)d, n, e); }

static void messages(void)
{
    struct carbus b;
    carbus_init(&b);
    CHECK(b.gear == UNKNOWN && !b.moving);
    CHECK(!send(&b, 0xE5, 3, 0xC46, "\1\0\x64\0\0", 5));
    CHECK(send(&b, 0xE5, 3, 0xC46, "\2\0\x66\0\0", 5) == 1 && e[0].kind == IN_ROTATE && e[0].value == 2);
    CHECK(send(&b, 0xE5, 3, 0xC46, "\3\0\x66\1\0", 5) == 1 && e[0].kind == IN_PUSH && e[0].value == 1);
    CHECK(send(&b, 0xE5, 3, 0xC46, "\4\0\x66\0\1", 5) == 2 && e[0].kind == IN_UP);
    CHECK(send(&b, 0xE5, 3, 0xC47, "\0\1\0\0\0\0\0", 7) == 1 && e[0].kind == IN_LEAVE);
    send(&b, 5, 0, 0x621, "\1\0", 2); CHECK(b.moving);      /* 4 km/h */
    send(&b, 5, 0, 0x621, "\0\x40", 2); CHECK(!b.moving);
    send(&b, 5, 0, 0x228, "\3", 1); CHECK(b.gear == GEAR_PARK);
}

int main(void)
{
    game_init();
    numbers(); steering(); boosting(); growing(); crashing(); long_games(); messages();
    puts(failures ? "FAILED" : "ok   game rules");
    return failures != 0;
}
