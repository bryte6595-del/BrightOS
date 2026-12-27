#include "syscall.h"
#include "interrupts.h"
#include "tasking.h"
#include "paging.h"
#include "console.h"
#include "serial.h"
#include "fat16.h"

typedef unsigned int u32;
typedef unsigned char u8;

#define USER_WRITE_MAX 128u
#define USER_FS_MAX 4096u
#define USER_NAME_MAX 12u
#define USER_ADDRESS_MIN 0xC0000000u

static int user_range(u32 address, u32 length, int writable)
{
    int space_id = tasking_current_space_id();
    u32 checked = 0u;

    if (space_id < 0 || address < USER_ADDRESS_MIN ||
        address > 0xFFFFFFFFu - length) {
        return 0;
    }

    /*
     * Mapping permissions are page-granular. Check once per page rather
     * than once per byte, so a 4 KiB transfer needs at most two lookups.
     */
    while (checked < length) {
        u32 current = address + checked;
        u32 page_remaining = 4096u - (current & 0xFFFu);
        u32 flags;

        if (!paging_space_query(space_id, current, (u32 *)0, &flags) ||
            (flags & (PAGING_FLAG_PRESENT | PAGING_FLAG_USER)) !=
                (PAGING_FLAG_PRESENT | PAGING_FLAG_USER) ||
            (writable && (flags & PAGING_FLAG_WRITABLE) == 0u)) {
            return 0;
        }
        if (page_remaining > length - checked) {
            page_remaining = length - checked;
        }
        checked += page_remaining;
    }
    return 1;
}

static int copy_user_in(u32 address, u32 length, u8 *destination,
                        u32 maximum)
{
    u32 index;
    if (length > maximum || (length != 0u &&
        !user_range(address, length, 0))) {
        return 0;
    }
    for (index = 0u; index < length; ++index) {
        destination[index] = ((const u8 *)address)[index];
    }
    return 1;
}

static int copy_user_out(u32 address, const u8 *source, u32 length)
{
    u32 index;
    if (length != 0u && !user_range(address, length, 1)) {
        return 0;
    }
    for (index = 0u; index < length; ++index) {
        ((u8 *)address)[index] = source[index];
    }
    return 1;
}

static int copy_user_name(u32 address, char *destination)
{
    u32 index;
    int space_id = tasking_current_space_id();

    if (space_id < 0 || address < USER_ADDRESS_MIN) {
        return 0;
    }
    for (index = 0u; index <= USER_NAME_MAX; ++index) {
        u32 flags;
        u32 current;
        char character;
        if (address > 0xFFFFFFFFu - index) {
            return 0;
        }
        current = address + index;
        if (!paging_space_query(space_id, current, (u32 *)0, &flags) ||
            (flags & (PAGING_FLAG_PRESENT | PAGING_FLAG_USER)) !=
                (PAGING_FLAG_PRESENT | PAGING_FLAG_USER)) {
            return 0;
        }
        character = ((const char *)current)[0];
        destination[index] = character;
        if (character == '\0') {
            return index != 0u;
        }
    }
    destination[USER_NAME_MAX + 1u] = '\0';
    return 0;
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
    static char file_name[USER_NAME_MAX + 2u];
    static u8 fs_buffer[USER_FS_MAX];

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
        registers->eax = BRIGHTOS_SYSCALL_ERROR;
        return registers;

    case BRIGHTOS_SYS_WRITE:
        if ((registers->cs & 3u) != 3u ||
            registers->ecx > USER_WRITE_MAX ||
            !copy_user_in(registers->ebx, registers->ecx,
                          (u8 *)write_buffer, USER_WRITE_MAX)) {
            registers->eax = BRIGHTOS_SYSCALL_ERROR;
            return registers;
        }
        write_buffer[registers->ecx] = '\0';
        console_write(write_buffer);
        serial_write(write_buffer);
        registers->eax = registers->ecx;
        return registers;

    case BRIGHTOS_SYS_FS_LIST_ROOT:
        if ((registers->cs & 3u) != 3u ||
            registers->ecx > USER_FS_MAX ||
            registers->ecx == 0u ||
            fat16_list_root((char *)fs_buffer, USER_FS_MAX) < 0) {
            registers->eax = BRIGHTOS_SYSCALL_ERROR;
            return registers;
        }
        {
            u32 length = 0u;
            while (length < USER_FS_MAX && fs_buffer[length] != 0u) {
                ++length;
            }
            if (length >= registers->ecx ||
                !copy_user_out(registers->ebx, fs_buffer, length + 1u)) {
                registers->eax = BRIGHTOS_SYSCALL_ERROR;
                return registers;
            }
            registers->eax = length;
            return registers;
        }

    case BRIGHTOS_SYS_FS_READ_ROOT:
        if ((registers->cs & 3u) != 3u ||
            !copy_user_name(registers->ebx, file_name) ||
            registers->edx > USER_FS_MAX) {
            registers->eax = BRIGHTOS_SYSCALL_ERROR;
            return registers;
        }
        {
            fat16_file_t file;
            u32 bytes_read = 0u;
            int found = fat16_find_root(file_name, &file);
            if (found != 1 || file.size > registers->edx ||
                file.size > USER_FS_MAX ||
                !fat16_read_file(&file, fs_buffer, USER_FS_MAX, &bytes_read) ||
                bytes_read != file.size ||
                !copy_user_out(registers->ecx, fs_buffer, bytes_read)) {
                registers->eax = BRIGHTOS_SYSCALL_ERROR;
                return registers;
            }
            registers->eax = bytes_read;
            return registers;
        }

    case BRIGHTOS_SYS_FS_WRITE_ROOT:
        if ((registers->cs & 3u) != 3u ||
            !copy_user_name(registers->ebx, file_name) ||
            !copy_user_in(registers->ecx, registers->edx,
                          fs_buffer, USER_FS_MAX) ||
            !fat16_write_root_file(file_name, fs_buffer, registers->edx)) {
            registers->eax = BRIGHTOS_SYSCALL_ERROR;
            return registers;
        }
        registers->eax = registers->edx;
        return registers;

    default:
        registers->eax = BRIGHTOS_SYSCALL_ERROR;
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
