ENTRY(_start)

PHDRS
{
    text PT_LOAD FLAGS(5);
    data PT_LOAD FLAGS(6);
}

SECTIONS
{
    . = 0xC0000000;
    .text : ALIGN(16) { *(.text .text.*) } :text
    .rodata : ALIGN(16) { *(.rodata .rodata.*) } :text

    /* Keep writable data on its own page so the loader can enforce W^X. */
    . = ALIGN(4096);
    .data : ALIGN(16) { *(.data .data.*) } :data
    .bss : ALIGN(16) { *(COMMON) *(.bss .bss.*) } :data

    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
