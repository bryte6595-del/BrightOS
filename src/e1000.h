#ifndef BRIGHTOS_E1000_H
#define BRIGHTOS_E1000_H

typedef unsigned char e1000_u8;
typedef unsigned int e1000_u32;

int e1000_init(void);
int e1000_is_ready(void);
int e1000_send(const e1000_u8 *frame, e1000_u32 length);
int e1000_receive(e1000_u8 *frame, e1000_u32 capacity, e1000_u32 *length);
const e1000_u8 *e1000_mac_address(void);

#endif
