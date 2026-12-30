/* Program entry on QNX 6.5 for ARM. The loader leaves argc, argv, envp and the auxiliary vector on the stack, and in r0 a
 * function to call at exit, which _init_libc takes as its fifth argument. */
    .syntax unified
    .arm
    .text
    .globl _start
    .type _start, %function
_start:
    mov r4, r0
    ldr r5, [sp]                /* argc */
    add r6, sp, #4              /* argv */
    add r7, r6, r5, lsl #2
    add r7, r7, #4              /* envp */
    mov r3, r7
1:  ldr r2, [r3], #4            /* auxv follows envp's terminator */
    cmp r2, #0
    bne 1b
    bic sp, sp, #7
    sub sp, sp, #8
    str r4, [sp]
    mov r0, r5
    mov r1, r6
    mov r2, r7
    bl _init_libc
    add sp, sp, #8
    mov r0, r5
    mov r1, r6
    mov r2, r7
    bl main
    bl exit
    .section .note.GNU-stack,"",%progbits
