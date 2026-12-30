/* What the compiler expects around it: the ARM EABI helpers (the head unit's libc lacks some of them). */
#include <stddef.h>
#include <stdint.h>

#ifndef PLUGIN
extern char _Stderr[];
void *qnx_stderr(void) { return _Stderr; }
#endif

#define LOCAL __attribute__((visibility("hidden"), used))

void *memcpy(void *, const void *, size_t);
void *memmove(void *, const void *, size_t);
void *memset(void *, int, size_t);
LOCAL void __aeabi_memcpy(void *d, const void *s, size_t n) { memcpy(d, s, n); }
LOCAL void __aeabi_memcpy4(void *d, const void *s, size_t n) { memcpy(d, s, n); }
LOCAL void __aeabi_memcpy8(void *d, const void *s, size_t n) { memcpy(d, s, n); }
LOCAL void __aeabi_memmove(void *d, const void *s, size_t n) { memmove(d, s, n); }
LOCAL void __aeabi_memmove4(void *d, const void *s, size_t n) { memmove(d, s, n); }
LOCAL void __aeabi_memmove8(void *d, const void *s, size_t n) { memmove(d, s, n); }
LOCAL void __aeabi_memset(void *d, size_t n, int c) { memset(d, c, n); }
LOCAL void __aeabi_memset4(void *d, size_t n, int c) { memset(d, c, n); }
LOCAL void __aeabi_memset8(void *d, size_t n, int c) { memset(d, c, n); }
LOCAL void __aeabi_memclr(void *d, size_t n) { memset(d, 0, n); }
LOCAL void __aeabi_memclr4(void *d, size_t n) { memset(d, 0, n); }
LOCAL void __aeabi_memclr8(void *d, size_t n) { memset(d, 0, n); }

/* Exact: a quotient that is not whole is at least 1/b away from the next integer, far more than a double's error. */
LOCAL uint32_t __aeabi_uidiv(uint32_t a, uint32_t b) { return b ? (uint32_t)((double)a / (double)b) : 0; }
LOCAL int32_t __aeabi_idiv(int32_t a, int32_t b)
{
    uint32_t q = __aeabi_uidiv(a < 0 ? 0u - (uint32_t)a : (uint32_t)a, b < 0 ? 0u - (uint32_t)b : (uint32_t)b);
    return (int32_t)((a < 0) != (b < 0) ? 0u - q : q);
}

LOCAL uint64_t rt_udivmod64(uint64_t a, uint64_t b, uint64_t *rest)
{
    uint64_t q = 0;
    if (b && a >= b) {
        int shift = __builtin_clzll(b) - __builtin_clzll(a);
        b <<= shift;
        for (; shift >= 0; --shift, b >>= 1) if (a >= b) { a -= b; q |= 1ull << shift; }
    }
    *rest = a;
    return q;
}
LOCAL int64_t rt_divmod64(int64_t a, int64_t b, int64_t *rest)
{
    uint64_t r, q = rt_udivmod64(a < 0 ? 0ull - (uint64_t)a : (uint64_t)a, b < 0 ? 0ull - (uint64_t)b : (uint64_t)b, &r);
    *rest = (int64_t)(a < 0 ? 0ull - r : r);
    return (int64_t)((a < 0) != (b < 0) ? 0ull - q : q);
}

/* These return the remainder in registers too, which C cannot say. */
#define DIVMOD32(name, div) __asm__(".pushsection .text\n.arm\n.balign 4\n.hidden " name "\n.globl " name "\n" \
    ".type " name ", %function\n" name ":\n push {r0, r1, r2, lr}\n bl " div "\n pop {r2, r3, r12, lr}\n" \
    " mul r12, r0, r3\n sub r1, r2, r12\n bx lr\n.popsection\n")
DIVMOD32("__aeabi_uidivmod", "__aeabi_uidiv");
DIVMOD32("__aeabi_idivmod", "__aeabi_idiv");
#define DIVMOD64(name, div) __asm__(".pushsection .text\n.arm\n.balign 4\n.hidden " name "\n.globl " name "\n" \
    ".type " name ", %function\n" name ":\n push {r11, lr}\n sub sp, sp, #16\n add r12, sp, #8\n str r12, [sp]\n" \
    " bl " div "\n ldrd r2, r3, [sp, #8]\n add sp, sp, #16\n pop {r11, pc}\n.popsection\n")
DIVMOD64("__aeabi_uldivmod", "rt_udivmod64");
DIVMOD64("__aeabi_ldivmod", "rt_divmod64");

/* The music's clock: 64-bit times against a float factor. The processor itself only converts 32 bits. */
LOCAL float __aeabi_l2f(long long v)
{
    return (float)((double)(int)(v >> 32) * 4294967296.0 + (double)(unsigned)v);
}

LOCAL unsigned long long __aeabi_f2ulz(float f)
{
    double v = f > 0 ? f : 0;
    unsigned high = (unsigned)(v / 4294967296.0);
    return (unsigned long long)high << 32 | (unsigned)(v - (double)high * 4294967296.0);
}
