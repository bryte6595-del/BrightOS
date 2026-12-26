#ifndef BRIGHTOS_RTL8139_H
#define BRIGHTOS_RTL8139_H

typedef unsigned char rtl_u8;
typedef unsigned int rtl_u32;

int rtl8139_init(void);
int rtl8139_is_ready(void);
int rtl8139_send(const rtl_u8 *frame, rtl_u32 length);
int rtl8139_receive(rtl_u8 *frame, rtl_u32 capacity, rtl_u32 *length);
const rtl_u8 *rtl8139_mac_address(void);

#endif
