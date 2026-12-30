#ifndef QNX_SYS_WAIT_H
#define QNX_SYS_WAIT_H
#include <sys/types.h>
#ifdef __cplusplus
extern "C" {
#endif
#define WNOHANG 0x40
pid_t waitpid(pid_t, int *, int);
#define WIFEXITED(s) (((s) & 0xFF) == 0)
#define WEXITSTATUS(s) (((s) >> 8) & 0xFF)
#ifdef __cplusplus
}
#endif
#endif
