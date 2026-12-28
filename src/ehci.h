#ifndef BRIGHTOS_EHCI_H
#define BRIGHTOS_EHCI_H

typedef unsigned char ehci_u8;
typedef unsigned short ehci_u16;
typedef unsigned int ehci_u32;

int ehci_init(void);
int ehci_is_ready(void);
ehci_u32 ehci_port_count(void);
int ehci_port_reset(ehci_u32 port_index);
int ehci_control_transfer(ehci_u8 address, ehci_u8 endpoint,
                          ehci_u16 max_packet, const ehci_u8 *setup,
                          ehci_u8 *data, ehci_u32 length,
                          ehci_u32 *actual_length);
int ehci_bulk_transfer(ehci_u8 address, ehci_u8 endpoint,
                       ehci_u16 max_packet, ehci_u8 *toggle,
                       ehci_u8 *data, ehci_u32 length, int direction_in,
                       ehci_u32 *actual_length);
int ehci_interrupt_in(ehci_u8 address, ehci_u8 endpoint,
                      ehci_u16 max_packet, ehci_u8 *toggle,
                      ehci_u8 *data, ehci_u32 length,
                      ehci_u32 *actual_length);

#endif
