#ifndef QNX_UNISTD_H
#define QNX_UNISTD_H
#include <sys/types.h>
#ifdef __cplusplus
extern "C" {
#endif
#define R_OK 4
#define X_OK 1
int access(const char *, int);
int chdir(const char *);
char *getcwd(char *, size_t);
int close(int);
int dup2(int, int);
int pipe(int[2]);
ssize_t read(int, void *, size_t);
ssize_t write(int, const void *, size_t);
long lseek(int, long, int);
pid_t getppid(void);
unsigned sleep(unsigned);
int usleep(unsigned);
int isatty(int);
#ifdef __cplusplus
}
#endif
#endif
