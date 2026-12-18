; BrightOS first-stage entry point.
; GRUB loads this ELF through the Multiboot v1 protocol.

BITS 32

MAGIC    equ 0x1BADB002
FLAGS    equ 0x00000007
CHECKSUM equ -(MAGIC + FLAGS)

section .multiboot
align 4
    dd MAGIC
    dd FLAGS
    dd CHECKSUM
    ; Multiboot v1 keeps these slots before the graphics request at offset 32.
    dd 0          ; header_addr (unused for ELF).
    dd 0          ; load_addr.
    dd 0          ; load_end_addr.
    dd 0          ; bss_end_addr.
    dd 0          ; entry_addr.
    dd 0          ; mode_type: linear graphics.
    dd 800        ; width.
    dd 600        ; height.
    dd 32         ; bits per pixel.

section .text
align 16
global _start
extern kernel_main

_start:
    cli
    mov esp, stack_top
    and esp, 0xFFFFFFF0
    sub esp, 8                 ; Keep the pre-call stack 16-byte aligned.
    xor ebp, ebp
    cld                        ; C code expects the direction flag to be clear.

    ; Multiboot v1: EAX = bootloader magic, EBX = info structure address.
    push ebx
    push eax
    call kernel_main

.halt:
    cli
    hlt
    jmp .halt

section .bss
align 16
stack_bottom:
    resb 16384
stack_top:
