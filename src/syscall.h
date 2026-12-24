#ifndef BRIGHTOS_SYSCALL_H
#define BRIGHTOS_SYSCALL_H

#include <brightos/abi.h>

struct interrupt_registers;

struct interrupt_registers *syscall_dispatch(struct interrupt_registers *registers);
int syscall_self_test(void);

#endif
