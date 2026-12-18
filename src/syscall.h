#ifndef BRIGHTOS_SYSCALL_H
#define BRIGHTOS_SYSCALL_H

struct interrupt_registers;

#define BRIGHTOS_SYS_GET_TICKS 0u
#define BRIGHTOS_SYS_YIELD     1u
#define BRIGHTOS_SYS_EXIT      2u
#define BRIGHTOS_SYS_WRITE     3u
#define BRIGHTOS_SYSCALL_VECTOR 0x80u

struct interrupt_registers *syscall_dispatch(struct interrupt_registers *registers);
int syscall_self_test(void);

#endif
