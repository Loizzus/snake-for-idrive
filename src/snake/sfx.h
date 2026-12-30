/* The game's sounds, made as they play. Off unless the player turns them on, because the car then silences the radio. */
#ifndef SFX_H
#define SFX_H
#include <stdint.h>
enum sfx { SFX_EAT, SFX_RIVAL, SFX_DEAD, SFX_COUNT, SFX_GO };
void sfx_play(enum sfx s);
void sfx_boost(int on);
void sfx_render(int16_t *stereo, int frames);           /* on the audio thread */
#endif
