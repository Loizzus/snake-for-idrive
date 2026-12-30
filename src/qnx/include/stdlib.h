#ifndef QNX_STDLIB_H
#define QNX_STDLIB_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);
void exit(int) __attribute__((noreturn));
void abort(void) __attribute__((noreturn));
int atoi(const char *);
double atof(const char *);
long strtol(const char *, char **, int);
unsigned long strtoul(const char *, char **, int);
char *getenv(const char *);
int unsetenv(const char *);
int setenv(const char *, const char *, int);
#define system(command) (-1)    /* the engine would start a desktop error box */
static inline long labs(long v) { return v < 0 ? -v : v; }
static inline int abs(int v) { return v < 0 ? -v : v; }
#ifdef __cplusplus
}
#endif
#endif
