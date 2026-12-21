/*
 * BrightOS preemptive kernel-thread scheduler.
 *
 * IRQ0 performs time-sliced scheduling; INT 0x30 provides voluntary yield.
 * Tasks share the kernel address space and privilege level.
 */

#include "tasking.h"
#include "gdt.h"
#include "paging.h"
#include "pmm.h"
#include "serial.h"

typedef unsigned char u8;
typedef unsigned int u32;

#define TASK_MAX_COUNT 4u
#define TASK_STACK_SIZE 4096u
#define TASK_STATE_UNUSED 0u
#define TASK_STATE_READY 1u
#define TASK_STATE_RUNNING 2u
#define TASK_STATE_DEAD 3u
#define TASK_STATE_BUILDING 4u
#define TASK_STATE_ZOMBIE 5u
#define TASK_NO_ADDRESS_SPACE 0xFFFFFFFFu
#define USER_CODE_ADDRESS 0xC0000000u
#define USER_STACK_ADDRESS 0xC0002000u
#define USER_STACK_TOP 0xC0003000u

struct task {
    u32 saved_irq_esp;
    u32 kernel_stack_top;
    volatile u32 state;
    u32 id;
    u32 switches;
    u32 address_space_id;
    u32 is_user;
    task_entry_t entry;
    task_user_cleanup_t user_cleanup;
    void *user_cleanup_context;
    u32 cleanup_done;
    u32 address_space_released;
};

struct task_interrupt_frame {
    u32 ds;
    u32 edi, esi, ebp, saved_esp, ebx, edx, ecx, eax;
    u32 interrupt_number, error_code, eip, cs, eflags;
};

_Static_assert(sizeof(struct task_interrupt_frame) == 56u,
               "task frame must match the 32-bit ISR restore layout");

struct task_user_interrupt_frame {
    u32 ds;
    u32 edi, esi, ebp, saved_esp, ebx, edx, ecx, eax;
    u32 interrupt_number, error_code, eip, cs, eflags, user_esp, user_ss;
};

_Static_assert(sizeof(struct task_user_interrupt_frame) == 64u,
               "user task frame must include the privilege-return stack");

static struct task tasks[TASK_MAX_COUNT];
static u8 task_stacks[TASK_MAX_COUNT][TASK_STACK_SIZE]
    __attribute__((aligned(16)));
static u32 current_task;
static u32 next_task_id;
static u32 tasking_ready;
static volatile u32 background_heartbeat;
static u32 initial_kernel_stack;
static u32 tss_stack_switch_count;
static u32 tss_stack_switch_failures;
static volatile u32 user_exit_count;
static volatile u32 user_fault_count;


static void task_bootstrap(void) __attribute__((noreturn));

static void task_bootstrap(void)
{
    task_entry_t entry = tasks[current_task].entry;

    if (entry != (task_entry_t)0) {
        entry();
    }

    tasks[current_task].state = TASK_STATE_DEAD;
    task_yield();

    for (;;) {
        __asm__ volatile ("cli; hlt");
    }
}

void tasking_init(void)
{
    u32 index;

    for (index = 0u; index < TASK_MAX_COUNT; ++index) {
        tasks[index].saved_irq_esp = 0u;
        tasks[index].kernel_stack_top = 0u;
        tasks[index].state = TASK_STATE_UNUSED;
        tasks[index].id = 0u;
        tasks[index].switches = 0u;
        tasks[index].address_space_id = TASK_NO_ADDRESS_SPACE;
        tasks[index].is_user = 0u;
        tasks[index].entry = (task_entry_t)0;
        tasks[index].user_cleanup = (task_user_cleanup_t)0;
        tasks[index].user_cleanup_context = (void *)0;
        tasks[index].cleanup_done = 0u;
        tasks[index].address_space_released = 0u;
    }

    tasks[0].state = TASK_STATE_RUNNING;
    tasks[0].id = 0u;
    current_task = 0u;
    gdt_reset_kernel_stack();
    initial_kernel_stack = gdt_get_kernel_stack();
    tss_stack_switch_count = 0u;
    tss_stack_switch_failures = 0u;
    next_task_id = 1u;
    background_heartbeat = 0u;
    user_exit_count = 0u;
    user_fault_count = 0u;
    tasking_ready = 1u;
}

int task_create(task_entry_t entry)
{
    u32 slot;

    if (tasking_ready == 0u || entry == (task_entry_t)0) {
        return -1;
    }

    for (slot = 1u; slot < TASK_MAX_COUNT; ++slot) {
        if (tasks[slot].state == TASK_STATE_UNUSED ||
            tasks[slot].state == TASK_STATE_DEAD) {
            u32 top;
            tasks[slot].state = TASK_STATE_BUILDING;
            top = (u32)&task_stacks[slot][TASK_STACK_SIZE];

            top &= 0xFFFFFFF0u;

            /* 56-byte frame plus 4-byte alignment pad leaves IRET ESP 12 mod 16. */
            {
                struct task_interrupt_frame *frame =
                    (struct task_interrupt_frame *)
                    (top - (u32)sizeof(struct task_interrupt_frame) - 4u);
                u32 frame_address = (u32)frame;
                frame = (struct task_interrupt_frame *)frame_address;
                frame->ds = 0x10u;
                frame->edi = 0u; frame->esi = 0u; frame->ebp = 0u;
                frame->saved_esp = 0u; frame->ebx = 0u;
                frame->edx = 0u; frame->ecx = 0u; frame->eax = 0u;
                frame->interrupt_number = 32u; frame->error_code = 0u;
                frame->eip = (u32)task_bootstrap;
                frame->cs = 0x08u;
                frame->eflags = 0x202u;
                tasks[slot].saved_irq_esp = frame_address;
            }
            tasks[slot].kernel_stack_top = top;
            tasks[slot].id = next_task_id++;
            tasks[slot].switches = 0u;
            tasks[slot].address_space_id = TASK_NO_ADDRESS_SPACE;
            tasks[slot].is_user = 0u;
            tasks[slot].entry = entry;
            tasks[slot].user_cleanup = (task_user_cleanup_t)0;
            tasks[slot].user_cleanup_context = (void *)0;
            tasks[slot].cleanup_done = 0u;
            tasks[slot].address_space_released = 0u;
            /* Publish READY last so IRQ0 cannot observe a half-built task. */
            tasks[slot].state = TASK_STATE_READY;
            return (int)tasks[slot].id;
        }
    }

    return -1;
}

static int task_create_user_internal(task_u32 entry, task_u32 user_stack,
                                      int address_space_id,
                                      task_user_cleanup_t cleanup,
                                      void *context)
{
    u32 slot;
    u32 physical;
    u32 flags;

    if (tasking_ready == 0u ||
        !paging_space_query(address_space_id, entry, &physical, &flags) ||
        (flags & (PAGING_FLAG_PRESENT | PAGING_FLAG_USER |
                  PAGING_FLAG_WRITABLE)) !=
            (PAGING_FLAG_PRESENT | PAGING_FLAG_USER) ||
        user_stack == 0u || (user_stack & 0x0Fu) != 0u ||
        !paging_space_query(address_space_id, user_stack - 1u,
                            &physical, &flags) ||
        (flags & (PAGING_FLAG_PRESENT | PAGING_FLAG_USER |
                  PAGING_FLAG_WRITABLE)) !=
            (PAGING_FLAG_PRESENT | PAGING_FLAG_USER |
             PAGING_FLAG_WRITABLE)) {
        return -1;
    }

    if (!paging_space_retain(address_space_id)) {
        return -1;
    }

    for (slot = 1u; slot < TASK_MAX_COUNT; ++slot) {
        if (tasks[slot].state == TASK_STATE_UNUSED ||
            tasks[slot].state == TASK_STATE_DEAD) {
            u32 top;
            struct task_user_interrupt_frame *frame;

            tasks[slot].state = TASK_STATE_BUILDING;
            top = (u32)&task_stacks[slot][TASK_STACK_SIZE];
            top &= 0xFFFFFFF0u;
            frame = (struct task_user_interrupt_frame *)
                    (top - (u32)sizeof(struct task_user_interrupt_frame));
            frame->ds = 0x23u;
            frame->edi = 0u; frame->esi = 0u; frame->ebp = 0u;
            frame->saved_esp = 0u; frame->ebx = 0u;
            frame->edx = 0u; frame->ecx = 0u; frame->eax = 0u;
            frame->interrupt_number = 128u; frame->error_code = 0u;
            frame->eip = entry;
            frame->cs = 0x1Bu;
            frame->eflags = 0x202u;
            frame->user_esp = user_stack;
            frame->user_ss = 0x23u;

            tasks[slot].saved_irq_esp = (u32)frame;
            tasks[slot].kernel_stack_top = top;
            tasks[slot].id = next_task_id++;
            tasks[slot].switches = 0u;
            tasks[slot].address_space_id = (u32)address_space_id;
            tasks[slot].is_user = 1u;
            tasks[slot].entry = (task_entry_t)0;
            tasks[slot].user_cleanup = cleanup;
            tasks[slot].user_cleanup_context = context;
            tasks[slot].cleanup_done = 0u;
            tasks[slot].address_space_released = 0u;
            tasks[slot].state = TASK_STATE_READY;
            return (int)tasks[slot].id;
        }
    }

    (void)paging_space_release(address_space_id);
    return -1;
}

int task_create_user(task_u32 entry, task_u32 user_stack,
                     int address_space_id)
{
    return task_create_user_internal(entry, user_stack, address_space_id,
                                     (task_user_cleanup_t)0, (void *)0);
}

int task_create_user_owned(task_u32 entry, task_u32 user_stack,
                           int address_space_id,
                           task_user_cleanup_t cleanup, void *context)
{
    if (cleanup == (task_user_cleanup_t)0 || context == (void *)0) {
        return -1;
    }
    return task_create_user_internal(entry, user_stack, address_space_id,
                                     cleanup, context);
}

static void tasking_reap_zombies(void)
{
    u32 index;

    for (index = 1u; index < TASK_MAX_COUNT; ++index) {
        struct task *task = &tasks[index];
        int space_id;

        if (task->state != TASK_STATE_ZOMBIE) {
            continue;
        }
        space_id = (int)task->address_space_id;

        /* Never free mappings while this address space is still active. */
        if (tasks[current_task].is_user != 0u &&
            tasks[current_task].address_space_id == task->address_space_id) {
            continue;
        }

        if (task->cleanup_done == 0u) {
            if (!task->user_cleanup(space_id, task->user_cleanup_context)) {
                continue;
            }
            task->cleanup_done = 1u;
        }

        if (task->address_space_released == 0u) {
            if (!paging_space_release(space_id)) {
                continue;
            }
            task->address_space_released = 1u;
        }

        if (!paging_space_destroy(space_id)) {
            continue;
        }

        task->user_cleanup = (task_user_cleanup_t)0;
        task->user_cleanup_context = (void *)0;
        task->state = TASK_STATE_DEAD;
    }
}

void tasking_terminate_current(void)
{
    if (current_task != 0u && tasks[current_task].is_user != 0u &&
        tasks[current_task].state == TASK_STATE_RUNNING) {
        if (tasks[current_task].user_cleanup != (task_user_cleanup_t)0) {
            tasks[current_task].state = TASK_STATE_ZOMBIE;
        } else {
            tasks[current_task].state = TASK_STATE_DEAD;
            (void)paging_space_release((int)tasks[current_task].address_space_id);
        }
        ++user_exit_count;
    }
}

void tasking_user_fault_current(void)
{
    if (current_task != 0u && tasks[current_task].is_user != 0u &&
        tasks[current_task].state == TASK_STATE_RUNNING) {
        if (tasks[current_task].user_cleanup != (task_user_cleanup_t)0) {
            tasks[current_task].state = TASK_STATE_ZOMBIE;
        } else {
            tasks[current_task].state = TASK_STATE_DEAD;
            (void)paging_space_release((int)tasks[current_task].address_space_id);
        }
        ++user_exit_count;
        ++user_fault_count;
    }
}

int tasking_current_space_id(void)
{
    if (current_task == 0u || tasks[current_task].is_user == 0u) {
        return -1;
    }
    return (int)tasks[current_task].address_space_id;
}

task_u32 tasking_user_exit_count(void)
{
    return user_exit_count;
}

task_u32 tasking_user_fault_count(void)
{
    return user_fault_count;
}

void task_yield(void)
{
    if (tasking_ready != 0u) {
        /* INT 0x30 is a software scheduling trap, not a hardware IRQ. */
        __asm__ volatile ("int $0x30" : : : "memory", "cc");
    }
}

/*
 * Called from IRQ0 or INT 0x30 with interrupts disabled. Returns the
 * interrupt-frame address that the common ISR epilogue must restore.
 * The interrupted task resumes through the normal IRET path.
 */
void *tasking_preempt(void *frame_pointer)
{
    u32 old_task;
    u32 offset;
    u32 next_task = TASK_MAX_COUNT;

    if (tasking_ready == 0u || frame_pointer == (void *)0) {
        return frame_pointer;
    }

    old_task = current_task;
    tasks[old_task].saved_irq_esp = (u32)frame_pointer;
    if (tasks[old_task].state == TASK_STATE_RUNNING) {
        tasks[old_task].state = TASK_STATE_READY;
    }

    for (offset = 1u; offset <= TASK_MAX_COUNT; ++offset) {
        u32 candidate = (old_task + offset) % TASK_MAX_COUNT;

        if (tasks[candidate].state != TASK_STATE_READY ||
            tasks[candidate].saved_irq_esp == 0u) {
            continue;
        }

        /*
         * Activate the candidate address space before publishing it as the
         * running task. Never return to Ring 3 under another task's CR3.
         */
        if (tasks[candidate].is_user != 0u) {
            if (!paging_space_activate(
                    (int)tasks[candidate].address_space_id)) {
                if (tasks[candidate].user_cleanup !=
                    (task_user_cleanup_t)0) {
                    tasks[candidate].state = TASK_STATE_ZOMBIE;
                } else {
                    tasks[candidate].state = TASK_STATE_DEAD;
                    (void)paging_space_release(
                        (int)tasks[candidate].address_space_id);
                }
                ++user_exit_count;
                ++user_fault_count;
                ++tss_stack_switch_failures;
                continue;
            }
        } else {
            paging_space_activate_kernel();
        }

        next_task = candidate;
        break;
    }

    if (next_task == TASK_MAX_COUNT) {
        if (tasks[old_task].state != TASK_STATE_DEAD) {
            tasks[old_task].state = TASK_STATE_RUNNING;
        }
        return frame_pointer;
    }

    tasks[next_task].state = TASK_STATE_RUNNING;
    if (next_task != old_task) {
        ++tasks[old_task].switches;
    }
    current_task = next_task;
    if (next_task == 0u) {
        gdt_reset_kernel_stack();
        if (gdt_get_kernel_stack() != initial_kernel_stack) {
            ++tss_stack_switch_failures;
        }
    } else {
        gdt_set_kernel_stack(tasks[next_task].kernel_stack_top);
        if (gdt_get_kernel_stack() != tasks[next_task].kernel_stack_top) {
            ++tss_stack_switch_failures;
        }
    }
    ++tss_stack_switch_count;
    tasking_reap_zombies();
    return (void *)tasks[next_task].saved_irq_esp;
}

static volatile u32 test_counter_a;
static volatile u32 test_counter_b;
static volatile u32 preempt_counter_a;
static volatile u32 preempt_counter_b;

static void test_worker_a(void)
{
    while (test_counter_a < 4u) {
        ++test_counter_a;
        task_yield();
    }
}

static void test_worker_b(void)
{
    while (test_counter_b < 4u) {
        ++test_counter_b;
        task_yield();
    }
}

/* These workers deliberately never yield. Only the PIT can share the CPU. */
static void preempt_worker_a(void)
{
    /* Must be interrupted so worker B can release this wait condition. */
    while (preempt_counter_b == 0u) {
        ++preempt_counter_a;
    }
    while (preempt_counter_a < 20000000u) {
        ++preempt_counter_a;
    }
}

static void preempt_worker_b(void)
{
    /* Must be interrupted so worker A can release this wait condition. */
    while (preempt_counter_a == 0u) {
        ++preempt_counter_b;
    }
    while (preempt_counter_b < 20000000u) {
        ++preempt_counter_b;
    }
}

static void background_worker(void)
{
    for (;;) {
        ++background_heartbeat;
        task_yield();
    }
}

int tasking_self_test(void)
{
    int first_id;
    int second_id;

    test_counter_a = 0u;
    test_counter_b = 0u;

    first_id = task_create(test_worker_a);
    second_id = task_create(test_worker_b);
    if (first_id < 0 || second_id < 0) {
        return 0;
    }

    while (tasks[1].state != TASK_STATE_DEAD ||
           tasks[2].state != TASK_STATE_DEAD) {
        task_yield();
    }

    if (test_counter_a != 4u || test_counter_b != 4u) {
        return 0;
    }

    preempt_counter_a = 0u;
    preempt_counter_b = 0u;
    first_id = task_create(preempt_worker_a);
    second_id = task_create(preempt_worker_b);
    if (first_id < 0 || second_id < 0) {
        return 0;
    }

    /*
     * The main task yields to start the workers and wait for completion.
     * The workers themselves never yield, so they can only share the CPU
     * when the PIT interrupt preempts them.
     */
    while (tasks[1].state != TASK_STATE_DEAD ||
           tasks[2].state != TASK_STATE_DEAD) {
        task_yield();
    }

    if (preempt_counter_a != 20000000u ||
        preempt_counter_b != 20000000u ||
        gdt_get_kernel_stack() != initial_kernel_stack ||
        tss_stack_switch_count < 2u ||
        tss_stack_switch_failures != 0u) {
        return 0;
    }

    /* Ring 3 smoke test: a user task calls WRITE with a bad pointer, then
       writes a valid string and exits through the syscall gate. */
    {
        static const u8 user_code[] = {
            0xB8u, 0x03u, 0x00u, 0x00u, 0x00u,
            0xBBu, 0x00u, 0x10u, 0x00u, 0xC0u,
            0xB9u, 0x04u, 0x00u, 0x00u, 0x00u,
            0xCDu, 0x80u,
            0x3Du, 0xFFu, 0xFFu, 0xFFu, 0xFFu,
            0x75u, 0x30u,
            /* Reject a buffer that crosses into an unmapped user page. */
            0xB8u, 0x03u, 0x00u, 0x00u, 0x00u,
            0xBBu, 0xFFu, 0x2Fu, 0x00u, 0xC0u,
            0xB9u, 0x02u, 0x00u, 0x00u, 0x00u,
            0xCDu, 0x80u,
            0x3Du, 0xFFu, 0xFFu, 0xFFu, 0xFFu,
            0x75u, 0x18u,
            0xB8u, 0x03u, 0x00u, 0x00u, 0x00u,
            0xBBu, 0x58u, 0x00u, 0x00u, 0xC0u,
            0xB9u, 0x13u, 0x00u, 0x00u, 0x00u,
            0xCDu, 0x80u,
            0xB8u, 0x02u, 0x00u, 0x00u, 0x00u,
            0xCDu, 0x80u,
            0xEBu, 0xFEu,
            0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
            0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
            0x00u, 0x00u,
            'B','r','i','g','h','t','O','S',' ','R','i','n','g',' ','3',' ','O','K','\n'
        };
        int space_id = paging_space_create();
        u32 code_frame = pmm_alloc_frame();
        u32 stack_frame = pmm_alloc_frame();
        u32 exits_before = user_exit_count;
        u32 faults_before = user_fault_count;
        int user_id = -1;
        int second_user_id = -1;
        u32 index;

        if (space_id < 0 || code_frame == 0u || stack_frame == 0u) {
            if (space_id >= 0) (void)paging_space_destroy(space_id);
            if (code_frame != 0u) (void)pmm_free_frame(code_frame);
            if (stack_frame != 0u) (void)pmm_free_frame(stack_frame);
            return 0;
        }

        for (index = 0u; index < 4096u; ++index) {
            ((u8 *)code_frame)[index] = 0u;
            ((u8 *)stack_frame)[index] = 0u;
        }
        for (index = 0u; index < (u32)sizeof(user_code); ++index) {
            ((u8 *)code_frame)[index] = user_code[index];
        }

        if (!paging_space_map_page(space_id, USER_CODE_ADDRESS,
                                   code_frame, PAGING_FLAG_USER) ||
            !paging_space_map_page(space_id, USER_STACK_ADDRESS,
                                   stack_frame,
                                   PAGING_FLAG_USER | PAGING_FLAG_WRITABLE)) {
            (void)paging_space_destroy(space_id);
            (void)pmm_free_frame(code_frame);
            (void)pmm_free_frame(stack_frame);
            return 0;
        }

        /* Executable entry pages must be user-readable and not writable. */
        if (!paging_space_map_page(space_id, USER_CODE_ADDRESS + 4096u,
                                   stack_frame,
                                   PAGING_FLAG_USER | PAGING_FLAG_WRITABLE) ||
            task_create_user(USER_CODE_ADDRESS + 4096u,
                             USER_STACK_TOP, space_id) >= 0 ||
            !paging_space_unmap_page(space_id, USER_CODE_ADDRESS + 4096u) ||
            task_create_user(USER_CODE_ADDRESS, USER_STACK_TOP - 1u,
                             space_id) >= 0) {
            (void)paging_space_destroy(space_id);
            (void)pmm_free_frame(code_frame);
            (void)pmm_free_frame(stack_frame);
            return 0;
        }

        user_id = task_create_user(USER_CODE_ADDRESS, USER_STACK_TOP, space_id);
        second_user_id = task_create_user(USER_CODE_ADDRESS,
                                          USER_STACK_TOP, space_id);
        if (user_id < 0 || second_user_id < 0) {
            return 0;
        }

        /* Both queued user tasks own references to this address space. */
        if (paging_space_destroy(space_id)) {
            return 0;
        }

        while (user_exit_count < exits_before + 2u) {
            task_yield();
        }

        if (tasking_current_space_id() != -1 ||
            user_fault_count != faults_before ||
            tss_stack_switch_failures != 0u ||
            !paging_space_destroy(space_id) ||
            !pmm_free_frame(code_frame) ||
            !pmm_free_frame(stack_frame)) {
            return 0;
        }
    }
    serial_write("BRIGHTOS_RING3_MULTI_TASK_OK\n");

    /* A Ring 3 write to a read-only code page must kill only that task. */
    {
        static const u8 fault_code[] = {
            0xC6u, 0x05u, 0x00u, 0x00u, 0x00u, 0xC0u, 0xAAu,
            0xEBu, 0xFEu
        };
        int fault_space = paging_space_create();
        u32 code_frame = pmm_alloc_frame();
        u32 stack_frame = pmm_alloc_frame();
        u32 faults_before = user_fault_count;
        u32 exits_before = user_exit_count;
        int fault_id;
        u32 index;

        if (fault_space < 0 || code_frame == 0u || stack_frame == 0u) {
            if (fault_space >= 0) (void)paging_space_destroy(fault_space);
            if (code_frame != 0u) (void)pmm_free_frame(code_frame);
            if (stack_frame != 0u) (void)pmm_free_frame(stack_frame);
            return 0;
        }

        for (index = 0u; index < 4096u; ++index) {
            ((u8 *)code_frame)[index] = 0u;
            ((u8 *)stack_frame)[index] = 0u;
        }
        for (index = 0u; index < (u32)sizeof(fault_code); ++index) {
            ((u8 *)code_frame)[index] = fault_code[index];
        }

        if (!paging_space_map_page(fault_space, USER_CODE_ADDRESS,
                                   code_frame, PAGING_FLAG_USER) ||
            !paging_space_map_page(fault_space, USER_STACK_ADDRESS,
                                   stack_frame,
                                   PAGING_FLAG_USER | PAGING_FLAG_WRITABLE)) {
            (void)paging_space_destroy(fault_space);
            (void)pmm_free_frame(code_frame);
            (void)pmm_free_frame(stack_frame);
            return 0;
        }

        fault_id = task_create_user(USER_CODE_ADDRESS, USER_STACK_TOP,
                                    fault_space);
        if (fault_id < 0 || paging_space_destroy(fault_space)) {
            return 0;
        }

        while (user_fault_count == faults_before) {
            task_yield();
        }

        if (user_exit_count != exits_before + 1u ||
            tasking_current_space_id() != -1 ||
            !paging_space_destroy(fault_space) ||
            !pmm_free_frame(code_frame) ||
            !pmm_free_frame(stack_frame)) {
            return 0;
        }
    }
    serial_write("BRIGHTOS_USER_FAULT_RECOVERY_OK\n");

    return 1;
}

int tasking_start_background(void)
{
    return task_create(background_worker) >= 0;
}

task_u32 tasking_count(void)
{
    u32 index;
    u32 count = 0u;

    for (index = 0u; index < TASK_MAX_COUNT; ++index) {
        if (tasks[index].state == TASK_STATE_READY ||
            tasks[index].state == TASK_STATE_RUNNING) {
            ++count;
        }
    }

    return count;
}

task_u32 tasking_current_id(void)
{
    return tasks[current_task].id;
}

task_u32 tasking_heartbeat(void)
{
    return background_heartbeat;
}
