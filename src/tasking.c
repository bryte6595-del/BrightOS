/*
 * BrightOS cooperative kernel task scheduler.
 *
 * This is deliberately cooperative: tasks must call task_yield().
 * It is not a preemptive scheduler and does not provide user-mode isolation.
 */

#include "tasking.h"

typedef unsigned char u8;
typedef unsigned int u32;

#define TASK_MAX_COUNT 4u
#define TASK_STACK_SIZE 4096u
#define TASK_STATE_UNUSED 0u
#define TASK_STATE_READY 1u
#define TASK_STATE_RUNNING 2u
#define TASK_STATE_DEAD 3u

struct task {
    u32 saved_esp;
    u32 saved_irq_esp;
    volatile u32 state;
    u32 id;
    u32 switches;
    task_entry_t entry;
};

struct task_interrupt_frame {
    u32 ds;
    u32 edi, esi, ebp, saved_esp, ebx, edx, ecx, eax;
    u32 interrupt_number, error_code, eip, cs, eflags;
};

static struct task tasks[TASK_MAX_COUNT];
static u8 task_stacks[TASK_MAX_COUNT][TASK_STACK_SIZE]
    __attribute__((aligned(16)));
static u32 current_task;
static u32 next_task_id;
static u32 tasking_ready;
static volatile u32 background_heartbeat;

extern void task_switch(u32 *old_esp, u32 new_esp);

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
        tasks[index].saved_esp = 0u;
        tasks[index].saved_irq_esp = 0u;
        tasks[index].state = TASK_STATE_UNUSED;
        tasks[index].id = 0u;
        tasks[index].switches = 0u;
        tasks[index].entry = (task_entry_t)0;
    }

    tasks[0].state = TASK_STATE_RUNNING;
    tasks[0].id = 0u;
    current_task = 0u;
    next_task_id = 1u;
    background_heartbeat = 0u;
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
            u32 top = (u32)&task_stacks[slot][TASK_STACK_SIZE];
            u32 *stack;

            top &= 0xFFFFFFF0u;
            top -= 4u; /* New C function entry must have ESP == 12 mod 16. */
            stack = (u32 *)top;

            /* Build the stack image consumed by POPAD, POPFD, and RET. */
            *--stack = (u32)task_bootstrap; /* Return address. */
            *--stack = 0x00000202u;         /* EFLAGS: reserved bit + IF. */
            *--stack = 0u;                  /* EAX */
            *--stack = 0u;                  /* ECX */
            *--stack = 0u;                  /* EDX */
            *--stack = 0u;                  /* EBX */
            *--stack = 0u;                  /* Saved ESP slot for POPAD. */
            *--stack = 0u;                  /* EBP */
            *--stack = 0u;                  /* ESI */
            *--stack = 0u;                  /* EDI */

            tasks[slot].saved_esp = (u32)stack;

            /* A first-run task must also be resumable through the IRQ/IRET path. */
            {
                struct task_interrupt_frame *frame =
                    (struct task_interrupt_frame *)
                    ((u32)stack - 64u);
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
            tasks[slot].id = next_task_id++;
            tasks[slot].switches = 0u;
            tasks[slot].entry = entry;
            /* Publish READY last so IRQ0 cannot observe a half-built task. */
            tasks[slot].state = TASK_STATE_READY;
            return (int)tasks[slot].id;
        }
    }

    return -1;
}

void task_yield(void)
{
    u32 old_task;
    u32 offset;
    u32 next_task = TASK_MAX_COUNT;
    u32 saved_flags;

    if (tasking_ready == 0u) {
        return;
    }

    __asm__ volatile ("pushfl; popl %0; cli" : "=r"(saved_flags) : : "memory");
    old_task = current_task;
    if (tasks[old_task].state == TASK_STATE_RUNNING) {
        tasks[old_task].state = TASK_STATE_READY;
    }

    for (offset = 1u; offset <= TASK_MAX_COUNT; ++offset) {
        u32 candidate = (old_task + offset) % TASK_MAX_COUNT;
        if (candidate != old_task &&
            tasks[candidate].state == TASK_STATE_READY) {
            next_task = candidate;
            break;
        }
    }

    if (next_task == TASK_MAX_COUNT) {
        if (tasks[old_task].state == TASK_STATE_READY) {
            tasks[old_task].state = TASK_STATE_RUNNING;
        }
        __asm__ volatile ("pushl %0; popfl" : : "r"(saved_flags) : "memory", "cc");
        return;
    }

    tasks[next_task].state = TASK_STATE_RUNNING;
    ++tasks[old_task].switches;
    current_task = next_task;
    task_switch(&tasks[old_task].saved_esp, tasks[next_task].saved_esp);
    __asm__ volatile ("pushl %0; popfl" : : "r"(saved_flags) : "memory", "cc");
}


/*
 * Called from the timer interrupt with interrupts disabled. Returns the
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
        if (tasks[candidate].state == TASK_STATE_READY &&
            tasks[candidate].saved_irq_esp != 0u) {
            next_task = candidate;
            break;
        }
    }

    if (next_task == TASK_MAX_COUNT) {
        tasks[old_task].state = TASK_STATE_RUNNING;
        return frame_pointer;
    }

    tasks[next_task].state = TASK_STATE_RUNNING;
    if (next_task != old_task) {
        ++tasks[old_task].switches;
    }
    current_task = next_task;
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
    while (preempt_counter_a < 20000000u) {
        ++preempt_counter_a;
    }
}

static void preempt_worker_b(void)
{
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

    return preempt_counter_a == 20000000u &&
           preempt_counter_b == 20000000u;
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
