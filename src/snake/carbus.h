/* Decodes the MOST messages Snake listens to: the iDrive controller. No I/O; tested on the PC.
 * Message layouts as documented by NBT-AAD (github.com/Sq00ky/Supra-iDrive6-Android-Auto); this code is our own. */
#ifndef CARBUS_H
#define CARBUS_H
#include "../common/link.h"
#include "input.h"
#include <stddef.h>
#include <stdint.h>

#define CARBUS_EVENTS 8

struct carbus {
    int pos_new, pos_old;           /* last knob position per protocol, -1 unknown */
    int push, tilt;                 /* tilt: an IN_ direction, 0 none (IN_ROTATE is 0 and never a tilt) */
    uint8_t keys;                   /* held buttons, one bit each: MENU BACK OPTION COM MEDIA NAV MAP */
};
void carbus_init(struct carbus *b);
/* Returns the number of input events written to out (at most CARBUS_EVENTS). */
int carbus_message(struct carbus *b, uint8_t fblock, uint8_t inst, uint16_t fkt, uint8_t op,
                   const uint8_t *d, size_t n, struct input_event out[CARBUS_EVENTS]);
#endif