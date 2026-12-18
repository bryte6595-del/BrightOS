#ifndef BRIGHTOS_INTERRUPTS_H
#define BRIGHTOS_INTERRUPTS_H

typedef unsigned int irq_u32;

void interrupts_init(void);
irq_u32 timer_ticks(void);
int interrupts_self_test(void);
void timer_wait_ticks(irq_u32 count);
int keyboard_read_scancode(void);

#endif
