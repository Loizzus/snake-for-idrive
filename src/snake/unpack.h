#ifndef UNPACK_H
#define UNPACK_H
/* The installer sends one file: this program with the others behind it (tools/nbtsnake.py, bundle()). Logging in once per
   file would get SSH blocked for a while, and the head unit has no scp. Checks everything before replacing anything. */
int unpack(const char *self, const char *folder);
#endif
