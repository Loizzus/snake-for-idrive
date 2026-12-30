#ifndef QNX_ERRNO_H
#define QNX_ERRNO_H
#ifdef __cplusplus
extern "C" {
#endif
int *__get_errno_ptr(void);
#define errno (*__get_errno_ptr())
#define EINTR 4
#define EISDIR 21
#ifdef __cplusplus
}
#endif
#endif
