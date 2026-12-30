#ifndef QNX_TIME_H
#define QNX_TIME_H
#include <sys/types.h>
#ifdef __cplusplus
extern "C" {
#endif
struct timespec { time_t tv_sec; long tv_nsec; };
#define CLOCK_MONOTONIC 2
int clock_gettime(int, struct timespec *);
#ifdef __cplusplus
}
#endif
#endif
