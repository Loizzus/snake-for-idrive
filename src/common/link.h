/* How the menu page (inside iDrive) and Snake (its own process) talk: two small records in shared memory files, each
 * written in place by one side only. Files rather than a pipe, because writing to a pipe whose reader has gone would
 * raise SIGPIPE inside iDrive. */
#ifndef LINK_H
#define LINK_H
#include <stdint.h>

#ifndef LINK_CAR_FILE
#define LINK_CAR_FILE "/dev/shmem/nbt-snake.car"         /* menu page -> Snake */
#define LINK_KEYS_FILE "/dev/shmem/nbt-snake.keys"       /* Snake -> menu page */
#define LINK_PAGE_LOG "/dev/shmem/nbt-snake.page"        /* what iDrive did to the page, for snake.sh log */
#endif
/* Where the car keeps its libraries: the first five as in ID6 Apps, then those of the sound tools. snake.sh has the same list. */
#define CAR_LIBRARIES "/lib:/usr/lib:/boot/lib:/opt/sys/lib:/fs/sda0/lib:/lib/graphics/omap5430:/opt/mm/lib:/opt/os/lib:/opt/core/lib:/opt/car/lib:/opt/hmi/lib"
#define CAR_GRAPHICS "/lib/graphics/omap5430"
#define LINK_MAGIC 0x534E4B31u
#define UNKNOWN (-32768)

enum { GEAR_NEUTRAL = 1, GEAR_REVERSE = 2, GEAR_PARK = 3 };

/* What the car last said; UNKNOWN until it has. */
struct link_car {
    uint32_t magic;
    int32_t gear;
    int32_t speed;              /* km/h */
};

/* When a button that Snake uses, but iDrive also acts on, was last pressed (monotonic ms, 0 = the player wants to leave). */
struct link_keys { uint32_t magic, game_key_ms; };
#endif
