#ifndef QNX_DLFCN_H
#define QNX_DLFCN_H
#ifdef __cplusplus
extern "C" {
#endif
#define RTLD_NOW 0x002
#define RTLD_GLOBAL 0x100
void *dlopen(const char *, int);
void *dlsym(void *, const char *);
char *dlerror(void);
#ifdef __cplusplus
}
#endif
#endif
