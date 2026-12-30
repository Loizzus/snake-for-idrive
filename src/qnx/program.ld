/* The same shape as programs built with QNX's own linker: two loadable segments, headers in the first.
   PT_PHDR must be there: only from it does QNX tell its loader where these headers are. Without it the loader
   reads address 0 and the program ends with SIGSEGV before its first instruction. */
PHDRS { phdr PT_PHDR PHDRS FLAGS(5); interp PT_INTERP; code PT_LOAD FILEHDR PHDRS FLAGS(5); data PT_LOAD FLAGS(6); dynamic PT_DYNAMIC FLAGS(6); note PT_NOTE FLAGS(4); }
ENTRY(_start)
SECTIONS
{
    . = 0x100000 + SIZEOF_HEADERS;
    .interp : { *(.interp) } :code :interp
    .note.qnx : { *(.note.qnx) } :code :note
    .hash : { *(.hash) } :code
    .dynsym : { *(.dynsym) } :code
    .dynstr : { *(.dynstr) } :code
    .rel.dyn : { *(.rel.dyn) } :code
    .rel.plt : { *(.rel.plt) } :code
    .plt : { *(.plt) } :code
    .text : { *(.text .text.*) } :code
    .rodata : { *(.rodata .rodata.*) } :code
    . = ALIGN(0x1000);
    .data.rel.ro : { *(.data.rel.ro*) } :data
    .dynamic : { *(.dynamic) } :data :dynamic
    .got : { *(.got) } :data
    .got.plt : { *(.got.plt) } :data
    .data : { *(.data .data.*) } :data
    .bss : { *(.bss .bss.* COMMON) } :data
    /DISCARD/ : { *(.ARM.exidx* .ARM.extab* .comment .note.GNU-stack .eh_frame*) }
}
