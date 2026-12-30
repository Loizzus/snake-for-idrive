#include "sfx.h"
#include "audio.h"
#include "game.h"

/* Tones one after the other: hertz and milliseconds. slide: hertz per second. */
struct note { int16_t hertz, ms, slide; };
static const struct note rival[] = { { 523, 70, 0 }, { 659, 70, 0 }, { 784, 70, 0 }, { 1047, 220, 0 }, { 0, 0, 0 } };
static const struct note dead[] = { { 440, 160, -600 }, { 330, 160, -500 }, { 220, 420, -300 }, { 0, 0, 0 } };
static const struct note count[] = { { 440, 120, 0 }, { 0, 0, 0 } };
static const struct note go[] = { { 880, 300, 0 }, { 0, 0, 0 } };
static const int16_t ladder[8] = { 523, 587, 659, 784, 880, 1047, 1175, 1319 };
static struct note bite[2] = { { 523, 55, 900 }, { 0, 0, 0 } };
static const struct note *const songs[] = { bite, rival, dead, count, go };

enum { VOICES = 2 };            /* bites on one, everything else on the other: a bite must not cut off a fanfare */
static struct voice { const struct note *note; int at, begun; uint32_t phase; } voices[VOICES];
static volatile int asked[VOICES], number[VOICES], boosting;     /* the game counts up, the audio thread follows */

void sfx_play(enum sfx s)
{
    int v = s != SFX_EAT;
    number[v] = s;
    ++asked[v];
}
void sfx_boost(int on) { boosting = on; }

static int voice(struct voice *v)
{
    if (!v->note || !v->note->hertz) return 0;
    int length = v->note->ms * (AUDIO_RATE / 1000), hertz = v->note->hertz + v->note->slide * (v->at / 45) / 1000;
    v->phase += (uint32_t)(hertz > 40 ? hertz : 40) * (0xFFFFFFFFu / AUDIO_RATE);
    int up = v->at < 200 ? v->at : 200, down = length - v->at < 1200 ? length - v->at : 1200;
    float wave = sine((float)(v->phase >> 20) * (6.2831853f / 4096)), harmonic = sine((float)(v->phase >> 19 & 4095) * (6.2831853f / 4096));
    int out = (int)((wave + harmonic * 0.3f) * 6000 * up / 200 * down / 1200);
    if (++v->at >= length) { ++v->note; v->at = 0; }
    return out;
}

void sfx_render(int16_t *stereo, int frames)
{
    static int seen[VOICES], step, wind, level;
    static uint32_t noise = 1;
    for (int v = 0; v < VOICES; ++v)
        if (seen[v] != asked[v]) {
            seen[v] = asked[v];
            if (!v) {                   /* bites in quick succession climb */
                step = voices[0].begun ? (step < 7 ? step + 1 : 7) : 0;
                bite[0].hertz = ladder[step];
                voices[0].begun = AUDIO_RATE;
            }
            voices[v].note = songs[number[v]];
            voices[v].at = 0;
        }
    for (int i = 0; i < frames; ++i) {
        int sum = voice(&voices[0]) + voice(&voices[1]);
        if (voices[0].begun) --voices[0].begun;
        level += boosting ? (level < 4000) : -(level > 0);
        if (level) {
            noise ^= noise << 13; noise ^= noise >> 17; noise ^= noise << 5;
            wind += ((int)(noise >> 18) - 8192 - wind) / 12;
            sum += wind * level / 5000;
        }
        stereo[2 * i] = stereo[2 * i + 1] = (int16_t)(sum > 32000 ? 32000 : sum < -32000 ? -32000 : sum);
    }
}
