OUTPUT_FORMAT(elf32-i386)
OUTPUT_ARCH(i386)
ENTRY(_start)

PHDRS
{
    text PT_LOAD FLAGS(5);
    data PT_LOAD FLAGS(6);
}

SECTIONS
{
    . = 1M;
    __kernel_start = .;

    .multiboot ALIGN(4) :
    {
        KEEP(*(.multiboot))
    } :text

    .text ALIGN(16) :
    {
        *(.text .text.*)
    } :text

    .rodata ALIGN(16) :
    {
        *(.rodata .rodata.*)
    } :text

    .data ALIGN(4096) :
    {
        __kernel_readonly_end = .;
        __kernel_data_start = .;
        *(.data .data.*)
    } :data

    .bss ALIGN(16) (NOLOAD) :
    {
        *(COMMON)
        *(.bss .bss.*)
    } :data

    . = ALIGN(4096);
    __kernel_end = .;

    /DISCARD/ :
    {
        *(.comment)
        *(.eh_frame)
        *(.note .note.*)
    }
}
