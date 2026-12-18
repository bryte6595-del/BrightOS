#include "syscall.h"
#include "interrupts.h"
#include "tasking.h"

typedef unsigned int u32;

struct interrupt_registers {
    u32 ds;
    u32 edi;
    u32 esi;
    u32 ebp;
    u32 saved_esp;
    u32 ebx;
    u32 edx;
    u32 ecx;
    u32 eax;
    u32 interrupt_number;
    u32 error_code;
    u32 eip;
    u32 cs;
    u32 eflags;
};

_Static_assert(sizeof(struct interrupt_registers) == 56u,
               "syscall frame must match the common ISR frame");

struct interrupt_registers *syscall_dispatch(struct interrupt_registers *registers)
{
    if (registers == (struct interrupt_registers *)0) {
        return registers;
    }

    switch (registers->eax) {
    case BRIGHTOS_SYS_GET_TICKS:
        registers->eax = timer_ticks();
        return registers;

    case BRIGHTOS_SYS_YIELD:
        registers->eax = 0u;
        return (struct interrupt_registers *)tasking_preempt(registers);

    default:
        registers->eax = 0xFFFFFFFFu;
        return registers;
    }
}

int syscall_self_test(void)
{
    struct interrupt_registers frame;
    u32 expected_ticks = timer_ticks();
    u32 index;

    for (index = 0u; index < (u32)sizeof(frame); ++index) {
        ((unsigned char *)&frame)[index] = 0u;
    }

    frame.eax = BRIGHTOS_SYS_GET_TICKS;
    if (syscall_dispatch(&frame) != &frame || frame.eax != expected_ticks) {
        return 0;
    }

    frame.eax = 0xFFFFFFFFu;
    if (syscall_dispatch(&frame) != &frame || frame.eax != 0xFFFFFFFFu) {
        return 0;
    }

    /*
     * Exercise the real IDT -> assembly stub -> C dispatcher path from CPL0.
     * This does not pretend to test a Ring 3 transition.
     */
    {
        u32 call_number = BRIGHTOS_SYS_GET_TICKS;
        __asm__ volatile ("int $0x80"
                          : "+a"(call_number)
                          :
                          : "memory", "cc");
        if (call_number != timer_ticks()) {
            return 0;
        }

        call_number = 0xFFFFFFFFu;
        __asm__ volatile ("int $0x80"
                          : "+a"(call_number)
                          :
                          : "memory", "cc");
        if (call_number != 0xFFFFFFFFu) {
            return 0;
        }
    }

    return 1;
}
