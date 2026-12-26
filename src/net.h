#ifndef BRIGHTOS_NET_H
#define BRIGHTOS_NET_H

int net_init(void);
int net_self_test(void);
unsigned int net_controller_count(void);
unsigned int net_rtl8139_count(void);
const char *net_hardware_status(void);
const char *net_stack_status(void);

#endif
