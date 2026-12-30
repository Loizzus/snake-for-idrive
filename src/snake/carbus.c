#include "carbus.h"

#define STATUS 0xC

void carbus_init(struct carbus *b)
{
    b->pos_new = b->pos_old = -1;
    b->push = b->tilt = b->keys = 0;
}

static int rotate(int *last, int pos, struct input_event *out)
{
    int delta = *last < 0 ? 0 : (int16_t)(uint16_t)(pos - *last);
    *last = pos;
    if (!delta) return 0;
    out->kind = IN_ROTATE;
    out->value = delta;
    return 1;
}

static int set_push(struct carbus *b, int down, struct input_event *out)
{
    if (down == b->push) return 0;
    b->push = down;
    out->kind = IN_PUSH;
    out->value = down;
    return 1;
}

static int set_tilt(struct carbus *b, int tilt, struct input_event *out)
{
    int n = 0;
    if (tilt == b->tilt) return 0;
    if (b->tilt) { out[n].kind = (enum input_kind)b->tilt; out[n++].value = 0; }
    if (tilt) { out[n].kind = (enum input_kind)tilt; out[n++].value = 1; }
    b->tilt = tilt;
    return n;
}

static int set_keys(struct carbus *b, uint8_t keys, struct input_event *out)
{
    static const uint8_t kind[7] = { IN_OPTION, IN_LEAVE, IN_OPTION, IN_LEAVE, IN_MEDIA, IN_NAV, IN_MAP };
    int n = 0;
    for (int i = 0; i < 7; ++i) {
        if (!((b->keys ^ keys) >> i & 1)) continue;
        out[n].kind = (enum input_kind)kind[i];
        out[n++].value = keys >> i & 1;
    }
    b->keys = keys & 0x7F;
    return n;
}

static int clock_tilt(unsigned dir)     /* 12-step clock, 0 centred: 1 up, 4 right, 7 down, 10 left */
{
    if (!dir || dir > 12) return 0;
    if (dir == 12 || dir <= 2) return IN_UP;
    return dir <= 5 ? IN_RIGHT : dir <= 8 ? IN_DOWN : IN_LEFT;
}

static int bit_tilt(unsigned dir)
{
    return dir == 1 ? IN_UP : dir == 2 ? IN_RIGHT : dir == 4 ? IN_DOWN : dir == 8 ? IN_LEFT : 0;
}

int carbus_message(struct carbus *b, uint8_t fblock, uint8_t inst, uint16_t fkt, uint8_t op,
                   const uint8_t *d, size_t n, struct input_event out[CARBUS_EVENTS])
{
    if (op != STATUS || !d) return 0;
    if (fblock == 0xE5 && inst == 0x03 && fkt == 0xC46 && n >= 5) {             /* CCS35up controller */
        int k = rotate(&b->pos_new, d[1] << 8 | d[2], out);
        k += set_tilt(b, clock_tilt(d[4]), out + k);
        return k + set_push(b, d[3] != 0, out + k);
    }
    if (fblock == 0xE5 && inst == 0x03 && (fkt == 0xC47 || fkt == 0xC4F) && n >= 7) {   /* its buttons, sent twice */
        uint8_t keys = 0;
        for (int i = 0; i < 7; ++i) if (d[i]) keys |= 1 << i;
        return set_keys(b, keys, out);
    }
    if (fblock == 0xE5 && inst == 0x01 && fkt == 0xC10 && n >= 7) {             /* older CCS controller: knob */
        if (d[2] == 0xFF || d[5] != 0x1E) { b->pos_old = -1; return 0; }
        if (d[6]) b->pos_old = -1;
        return rotate(&b->pos_old, d[3] << 8 | d[4], out);
    }
    if (fblock == 0xE5 && inst == 0x01 && fkt == 0xC20 && n >= 7) {             /* older CCS controller: keys */
        if (d[2] == 0xFF || d[3] > 2) return 0;
        if (d[5] == 0x1E && d[6] == 1) return set_push(b, d[3] != 0, out);
        if (d[5] == 0x1D) return set_tilt(b, d[3] ? bit_tilt(d[4]) : 0, out);
        if (d[5] == 0x00) return set_keys(b, d[3] ? b->keys | d[6] : b->keys & ~d[6], out);
        return 0;
    }
    return 0;
}
