/* fake_car.c's library loader in place of the PC's. */
#ifndef TEST_DLFCN_H
#define TEST_DLFCN_H
#define RTLD_NOW 2
#define RTLD_GLOBAL 0x100
#define dlopen car_dlopen
#define dlsym car_dlsym
#define dlerror car_dlerror
#ifdef __cplusplus
extern "C" {
#endif
void *dlopen(const char *, int);
void *dlsym(void *, const char *);
char *dlerror(void);
#ifdef __cplusplus
}
#endif
#endif
