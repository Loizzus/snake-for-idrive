#ifndef PROCESS_H
#define PROCESS_H
/* Runs argv[0] and waits. Its output goes to out (cut to size, always terminated), or nowhere. 0 when it exits with 0. */
int process_run(const char *const *argv, char *out, int size);
#endif
