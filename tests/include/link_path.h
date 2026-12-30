#ifndef LINK_PATH_H
#define LINK_PATH_H
#include <stdio.h>
#include <stdlib.h>
/* Each test has its own files in place of the two in /dev/shmem. */
static inline const char *link_path(const char *name)
{
    static char path[4][300];
    static int i;
    i = (i + 1) % 4;
    snprintf(path[i], sizeof path[i], "%s/%s", getenv("SNAKE_LINK"), name);
    return path[i];
}
#endif
