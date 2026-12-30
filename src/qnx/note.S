/* Every QNX program and library carries this note. For a program it describes the main thread's stack: the size (0 is the
 * system's default, 512 KB) and how much of it to allocate at once. The values are those of programs from QNX's linker. */
    .section .note.qnx, "a", %note
    .balign 4
    .word 4, 8, 3
    .asciz "QNX"
    .word 0
    .word 0x1000
