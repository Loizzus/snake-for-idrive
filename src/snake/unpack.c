#include "unpack.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

struct entry { char name[48]; uint32_t size, crc, keep, zero; };       /* keep: leave a file that is there already */
struct footer { char magic[8]; uint32_t first, total; };
enum { MAX_FILES = 16 };

static uint32_t crc_more(uint32_t crc, const unsigned char *p, size_t n)
{
    static uint32_t table[256];
    if (!table[1])
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
    crc = ~crc;
    while (n--) crc = table[(crc ^ *p++) & 255] ^ (crc >> 8);
    return ~crc;
}

/* The next n bytes of in, to out. */
static int copy(FILE *in, const struct entry *e, const char *to)
{
    static unsigned char block[65536];
    uint32_t crc = 0, left = e->size;
    FILE *out = fopen(to, "wb");
    if (!out) return -1;
    while (left) {
        size_t n = left < sizeof block ? left : sizeof block;
        if (fread(block, 1, n, in) != n || fwrite(block, 1, n, out) != n) break;
        crc = crc_more(crc, block, n);
        left -= n;
    }
    if (fclose(out) || left) return -1;
    return crc == e->crc ? 0 : -1;
}

int unpack(const char *self, const char *folder)
{
    static struct entry e[MAX_FILES];
    static char path[600], temporary[610];
    struct footer end;
    int count = 0, failed = 0;
    FILE *in = fopen(self, "rb");
    if (!in || fseek(in, -(long)sizeof end, SEEK_END) || fread(&end, sizeof end, 1, in) != 1 || memcmp(end.magic, "NBTSNAK1", 8)
        || (uint32_t)ftell(in) != end.total || end.first >= end.total || fseek(in, (long)end.first, SEEK_SET)) {
        fprintf(stderr, "the transfer was cut short\n");
        if (in) fclose(in);
        return 1;
    }
    for (; !failed && (uint32_t)ftell(in) < end.total - sizeof end; ++count) {
        if (count == MAX_FILES || fread(&e[count], sizeof e[0], 1, in) != 1) { failed = 1; break; }
        e[count].name[sizeof e[0].name - 1] = 0;
        snprintf(temporary, sizeof temporary, "%s/%s.new", folder, e[count].name);
        if (copy(in, &e[count], temporary)) {
            fprintf(stderr, "could not write %s: no space, or damaged on the way\n", e[count].name);
            failed = 1;
        }
    }
    fclose(in);
    for (int i = 0; i < count; ++i) {
        snprintf(path, sizeof path, "%s/%s", folder, e[i].name);
        snprintf(temporary, sizeof temporary, "%s.new", path);
        if (failed || (e[i].keep && !access(path, R_OK))) remove(temporary);
        else if (rename(temporary, path)) { fprintf(stderr, "could not replace %s\n", path); failed = 1; }
        else printf("  %s\n", e[i].name);
    }
    return failed;
}
