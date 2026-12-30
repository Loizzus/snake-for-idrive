/* The arena, its snakes and its food. No I/O and no clock here, so it is tested on the PC (tests/test_logic.c).
 * struct game holds no pointers: it is saved to disk as it is. */
#ifndef GAME_H
#define GAME_H
#include <stdint.h>

#define TICKS 60                /* game steps per second */
#define ARENA 1700.0f           /* radius, in pixels like everything here */
#define SNAKES 13               /* number 0 is the player */
#define POINTS 512              /* of a body, at most */
#define STEP 8.0f               /* distance between two points of a body */
#define FOODS 900
#define COLOURS SNAKES          /* one each: snake number k has colour k */
#define START_MASS 10.0f
#define RIVAL_POINTS 250        /* score for a rival that crashes into you */

enum { SAID_EAT = 1, SAID_RIVAL = 2, SAID_DEAD = 4 };      /* what the last step brought */

struct point { float x, y; };
struct food { float x, y; int16_t value, colour; };             /* value 0: none there */
struct snake {
    float x, y, dir, want;      /* directions in radians, 0 right, growing clockwise as the screen's y points down */
    float mass, since;          /* since: distance since the newest point of the body */
    float shed;                 /* mass given up by boosting, not yet dropped */
    int32_t alive, colour, name, boost, wait, safe, think, hunts;
    int32_t newest, count;
    struct point body[POINTS];  /* a ring */
};
struct game {
    uint32_t random, ticks;
    int32_t demo;               /* nobody plays: number 0 steers itself */
    int32_t score, rivals, ate, longest, beaten;    /* beaten: the name of the rival that crashed last */
    int32_t killer;             /* who the player crashed into: a snake, or -1 for the edge */
    struct snake snake[SNAKES];
    struct food food[FOODS];
};

extern const char *const snake_names[];
enum { NAMES = 24 };

void game_init(void);           /* once, before anything else */
void game_new(struct game *g, uint32_t seed, int demo);
/* Turns the player's snake: the way it is to go, relative to where it was told to go before. */
void game_steer(struct game *g, float radians);
/* One step of 1/TICKS s. Returns SAID_ flags. */
int game_step(struct game *g, int boost);
float snake_radius(const struct snake *s);
/* The body's middle line at a distance behind the head. 0 beyond the tail. */
int snake_at(const struct snake *s, float behind, struct point *out);
float snake_length(const struct snake *s);
int game_valid(const struct game *g);           /* whether a loaded one can be played */

float sine(float radians);
float cosine(float radians);
float direction(float x, float y);
float root(float v);
float wrapped(float radians);   /* to -pi .. pi */
#endif
