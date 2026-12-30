/* The other way to the same server: the C++ library that iDrive itself uses. See most_second.c. */
#ifndef MOST_SECOND_H
#define MOST_SECOND_H
#include <stdint.h>

/* What the server is to send. Without asking for 0x80000001 like this it accepts the client and then says nothing at all. */
static const uint32_t wanted[] = { 0xC0000002u, 0xC0000003u, 0xC0000001u, 0x80000001u, 0x80000002u, 0x80000003u,
    0x80000004u, 0x80000005u, 0x80000006u, 0x80000007u };
#define COMM_STATE 0xC0000000u          /* asked for once the client is accepted */
/* Copies of the controller's reports: the same keys NBT-AAD registers. */
static const uint16_t controller_keys[] = { 0xE510, 0xE503, 0xE505, 0xE512, 0xE514, 0xE501, 0xE502, 0x1502 };
enum { WANTED = sizeof wanted / sizeof wanted[0],
    KEYS = sizeof controller_keys / sizeof controller_keys[0], MOST_DATA = 64 };

struct message {
    uint32_t kind, flags;
    uint8_t fblock, inst, op;
    uint16_t fkt;
    uint32_t len;
    uint8_t d[MOST_DATA];
};

typedef void (*most_deliver_fn)(int route, const struct message *m);
int most_second_start(most_deliver_fn deliver);
#endif
