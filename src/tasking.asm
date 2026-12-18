; Cooperative kernel-thread context switch.
; void task_switch(u32 *old_esp, u32 new_esp)

BITS 32
section .text
global task_switch

task_switch:
    pushfd
    pushad

    mov eax, [esp + 40]
    mov [eax], esp
    mov esp, [esp + 44]

    popad
    popfd
    ret
