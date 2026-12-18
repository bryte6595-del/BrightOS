; Install BrightOS GDT, reload segment registers, and load the TSS.
BITS 32
section .text
global gdt_flush
global gdt_load_task_register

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

gdt_load_task_register:
    mov ax, [esp + 4]
    ltr ax
    ret
