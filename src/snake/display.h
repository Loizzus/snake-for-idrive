#ifndef DISPLAY_H
#define DISPLAY_H
#include <stdint.h>
struct frame { uint32_t *pixels; int width, height, stride; /* stride in pixels; pixels are 0xAARRGGBB */ };
/* Whether the libraries load and answer; shows nothing. The same for most_check and audio_check. */
int display_check(void);
int display_open(void);
/* The buffer to draw next; its old content is undefined. */
struct frame display_frame(void);
int display_post(void);
void display_close(void);
#endif
