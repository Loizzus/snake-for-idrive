/* The way to the car's speakers: the head unit's own library for its web browser's sound, and its tool that connects this
 * source to the speakers in place of the radio. */
#ifndef AUDIO_H
#define AUDIO_H
#include <stdint.h>

#define AUDIO_RATE 44100
#define AUDIO_FRAMES 1024       /* per block */

/* render fills a block of stereo and runs on the audio thread. switching runs whenever the source changes, because iDrive
 * may then open a screen of its own. */
int audio_check(void);
void audio_start(void (*render)(int16_t *stereo, int frames), void (*switching)(void));
/* 0: silence, and after a moment the radio comes back. */
void audio_want(int on);
int audio_playing(void);
/* Gives the radio back: ask first, wait later. */
void audio_end(void);
void audio_wait_end(void);
#endif
