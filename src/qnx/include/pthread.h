#ifndef QNX_PTHREAD_H
#define QNX_PTHREAD_H
#include <signal.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct { uint32_t words[2]; } pthread_mutex_t;
int pthread_mutex_init(pthread_mutex_t *, const void *);
int pthread_mutex_lock(pthread_mutex_t *);
int pthread_mutex_unlock(pthread_mutex_t *);
int pthread_create(pthread_t *, const void *, void *(*)(void *), void *);
int pthread_sigmask(int, const sigset_t *, sigset_t *);
#ifdef __cplusplus
}
#endif
#endif
