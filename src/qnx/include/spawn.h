#ifndef QNX_SPAWN_H
#define QNX_SPAWN_H
#include <signal.h>
#ifdef __cplusplus
extern "C" {
#endif
/* 0x58 bytes on the head unit; only the fields used here are named. */
struct inheritance {
    uint32_t flags, unused;
    sigset_t sigmask, sigdefault;
    uint32_t rest[16];
};
typedef char inheritance_size[sizeof(struct inheritance) == 0x58 ? 1 : -1];
#define SPAWN_SETSIGMASK 2
#define SPAWN_SETSIGDEF 4
pid_t spawn(const char *, int, const int *, const struct inheritance *, char *const *, char *const *);
#ifdef __cplusplus
}
#endif
#endif
