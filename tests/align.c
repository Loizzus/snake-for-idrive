/* Called by the emulator for every memory access of the ARM code. The emulated processor allows a 2 or 4 byte access at any
   address, QNX in the car does not (SIGBUS, code 1), so the first such access stops the run. In C, because it is called
   hundreds of millions of times. */
#include <stdint.h>

struct fault { uint64_t address; uint32_t size, pc; int (*reg_read)(void *, int, void *), (*stop)(void *); int32_t pc_register; };

#ifdef _WIN32
__declspec(dllexport)
#endif
void check_access(void *uc, int type, uint64_t address, int size, int64_t value, void *user)
{
    struct fault *f = user;
    (void)type, (void)value;
    if (!(address & ((size > 4 ? 4 : size) - 1)) || f->size) return;
    f->address = address;
    f->size = size;
    f->reg_read(uc, f->pc_register, &f->pc);
    f->stop(uc);
}
