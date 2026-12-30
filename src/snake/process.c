#include "process.h"
#include <errno.h>
#include <fcntl.h>
#include <spawn.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

int process_run(const char *const *argv, char *out, int size)
{
    int fds[2] = { -1, -1 }, status = -1, used = 0, null = open("/dev/null", O_RDWR);
    pid_t child, r;
    if (out) out[0] = 0;
    if (null < 0) return -1;
    if (out && pipe(fds)) { close(null); return -1; }
    int map[3] = { null, out ? fds[1] : null, null };
    struct inheritance inherit;
    memset(&inherit, 0, sizeof inherit);
    child = spawn(argv[0], 3, map, &inherit, (char *const *)argv, NULL);
    close(null);
    if (out) {
        close(fds[1]);
        while (child > 0) {
            char drop[256];
            int room = size - 1 - used;
            ssize_t n = read(fds[0], room > 0 ? out + used : drop, room > 0 ? (size_t)room : sizeof drop);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) break;
            if (room > 0) used += (int)n;
        }
        out[used] = 0;
        close(fds[0]);
    }
    if (child < 0) return -1;
    while ((r = waitpid(child, &status, 0)) < 0 && errno == EINTR) {}
    return r == child && status == 0 ? 0 : -1;
}
