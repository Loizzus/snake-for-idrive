/* Draws the arena and everything written on it, into ordinary memory; draw_copy brings it to the screen. */
#ifndef DRAW_H
#define DRAW_H
#include "display.h"
#include "game.h"

enum page { PAGE_PLAY, PAGE_TITLE, PAGE_COUNT, PAGE_DEAD, PAGE_PAUSE };
struct view {
    enum page page;
    int number;                 /* PAGE_COUNT: 3, 2, 1 */
    int saved;                  /* PAGE_TITLE: there is a game to carry on with */
    int best_score, best_length, new_best;
    int sound;                  /* the player wants it */
    int silent;                 /* nothing has come from the controller */
    int score_shown;            /* PAGE_PLAY: how long ago a rival crashed, in ticks, 0 long ago */
};
int draw_init(int width, int height);
/* Puts the camera on the player at once, as for a new game. */
void draw_cut(const struct game *g);
void draw_scene(const struct game *g, const struct view *v);
void draw_message(const char *title, const char *more);
void draw_copy(struct frame to);
#endif
