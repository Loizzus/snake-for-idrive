/* QNX's spawn(), for running the car's code on a PC. fake_car.c or test_plugin.cpp implements it. */
#ifndef TEST_SPAWN_H
#define TEST_SPAWN_H
#include <signal.h>
#include <sys/types.h>
#ifdef __cplusplus
extern "C" {
#endif
struct inheritance { unsigned long flags; sigset_t sigmask, sigdefault; };
#define SPAWN_SETSIGMASK 2
#define SPAWN_SETSIGDEF 4
pid_t spawn(const char *, int, const int *, const struct inheritance *, char *const *, char *const *);
#ifdef __cplusplus
}
#endif
#endif
