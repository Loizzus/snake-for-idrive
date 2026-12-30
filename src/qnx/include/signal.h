#ifndef QNX_SIGNAL_H
#define QNX_SIGNAL_H
#include <sys/types.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef int sig_atomic_t;
typedef struct { uint32_t bits[2]; } sigset_t;
#define SIGHUP 1
#define SIGINT 2
#define SIGKILL 9
#define SIGPIPE 13
#define SIGTERM 15
#define SIG_IGN ((void (*)(int))1)
#define SIG_BLOCK 0
void (*signal(int, void (*)(int)))(int);
int kill(pid_t, int);
int sigemptyset(sigset_t *);
int sigfillset(sigset_t *);
int sigaddset(sigset_t *, int);
#ifdef __cplusplus
}
#endif
#endif
