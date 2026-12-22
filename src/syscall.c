#include "syscall.h"
#include "interrupts.h"
#include "tasking.h"
#include "paging.h"
#include "console.h"
#include "serial.h"

typedef unsigned int u32;
typedef unsigned char u8;

#define USER_WRITE_MAX 128u
#define USER_ADDRESS_MIN 0xC0000000u

static int copy_user_buffer(u32 address, u32 length, char *destination)
{
    int space_id = tasking_current_space_id();
    u32 index;

    if (space_id < 0 || length > USER_WRITE_MAX ||
        address < USER_ADDRESS_MIN ||
        address > 0xFFFFFFFFu - length) {
        return 0;
    }

    for (index = 0u; index < length; ++index) {
        u32 flags;
        u32 current = address + index;
        if (!paging_space_query(space_id, current, (u32 *)0, &flags) ||
            (flags & (PAGING_FLAG_PRESENT | PAGING_FLAG_USER)) !=
                (PAGING_FLAG_PRESENT | PAGING_FLAG_USER)) {
            return 0;
        }
        destination[index] = ((const char *)address)[index];
    }
    destination[length] = '\0';
    return 1;
}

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
    static char write_buffer[USER_WRITE_MAX + 1u];

    if (registers == (struct interrupt_registers *)0) {
        return registers;
    }

    switch (registers->eax) {
    case BRIGHTOS_SYS_GET_TICKS:
        registers->eax = timer_ticks();
        return registers;

    case BRIGHTOS_SYS_GET_ABI:
        registers->eax = BRIGHTOS_ABI_VERSION;
        return registers;

    case BRIGHTOS_SYS_YIELD:
        registers->eax = 0u;
        return (struct interrupt_registers *)tasking_preempt(registers);

    case BRIGHTOS_SYS_EXIT:
        if ((registers->cs & 3u) == 3u) {
            tasking_terminate_current();
            registers->eax = 0u;
            return (struct interrupt_registers *)tasking_preempt(registers);
        }
        registers->eax = 0xFFFFFFFFu;
        return registers;

    case BRIGHTOS_SYS_WRITE:
        if ((registers->cs & 3u) != 3u ||
            !copy_user_buffer(registers->ebx, registers->ecx, write_buffer)) {
            registers->eax = 0xFFFFFFFFu;
            return registers;
        }
        console_write(write_buffer);
        serial_write(write_buffer);
        registers->eax = registers->ecx;
        return registers;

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

    frame.eax = BRIGHTOS_SYS_GET_ABI;
    if (syscall_dispatch(&frame) != &frame ||
        frame.eax != BRIGHTOS_ABI_VERSION) {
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
