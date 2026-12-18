; Install the BrightOS flat kernel GDT and reload segment registers.
BITS 32
section .text
global gdt_flush

gdt_flush:
    mov eax, [esp + 4]
    lgdt [eax]
    jmp 0x08:.reload_segments

.reload_segments:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    ret
