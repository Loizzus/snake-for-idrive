/* Listens to the head unit's MOST server on a thread of its own. It never sends anything to a device in the car. */
#ifndef MOST_H
#define MOST_H
#include <stddef.h>
#include <stdint.h>
typedef void (*most_message_fn)(uint8_t fblock, uint8_t inst, uint16_t fkt, uint8_t op, const uint8_t *d, size_t n);
typedef void (*most_link_fn)(int up);
/* 0 when messages really arrive. Takes up to 15 seconds if they do not. */
int most_check(void);
unsigned most_messages(void);           /* how many so far */
void most_report(void);
int most_start(most_message_fn message, most_link_fn link);
#endif
