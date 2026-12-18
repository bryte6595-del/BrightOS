; BrightOS interrupt and IRQ entry stubs.
BITS 32
section .text

extern interrupt_dispatch

%macro ISR_NO_ERROR 1
global isr%1
isr%1:
    push dword 0
    push dword %1
    jmp interrupt_common
%endmacro

%macro ISR_ERROR 1
global isr%1
isr%1:
    push dword %1
    jmp interrupt_common
%endmacro

%assign i 0
%rep 32
    %if i = 8 || i = 10 || i = 11 || i = 12 || i = 13 || i = 14 || i = 17 || i = 21 || i = 29 || i = 30
        ISR_ERROR i
    %else
        ISR_NO_ERROR i
    %endif
    %assign i i+1
%endrep

%assign i 0
%rep 16
global irq%+i
irq%+i:
    push dword 0
    push dword (32 + i)
    jmp interrupt_common
%assign i i+1
%endrep

global isr_default
isr_default:
    push dword 0
    push dword 255
    jmp interrupt_common

global syscall_stub
syscall_stub:
    push dword 0
    push dword 128
    jmp interrupt_common

global yield_stub
yield_stub:
    push dword 0
    push dword 48
    jmp interrupt_common

interrupt_common:
    pusha
    xor eax, eax
    mov ax, ds
    push eax

    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax

    ; Preserve the register-frame pointer and align the C call stack.
    ; EBX is restored by POPA after the dispatcher returns.
    mov ebx, esp
    and esp, 0xFFFFFFF0
    sub esp, 12
    push ebx
    call interrupt_dispatch
    mov esp, eax

    pop eax
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    popa
    add esp, 8
    iretd

global idt_load
idt_load:
    mov eax, [esp + 4]
    lidt [eax]
    ret

section .rodata
align 4
global isr_stub_table
isr_stub_table:
%assign i 0
%rep 32
    dd isr%+i
    %assign i i+1
%endrep

global irq_stub_table
irq_stub_table:
%assign i 0
%rep 16
    dd irq%+i
    %assign i i+1
%endrep
