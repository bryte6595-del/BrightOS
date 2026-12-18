#ifndef BRIGHTOS_SERIAL_H
#define BRIGHTOS_SERIAL_H

typedef unsigned int serial_u32;

void serial_init(void);
void serial_putc(char character);
void serial_write(const char *message);
void serial_write_hex(const char *label, serial_u32 value);
void serial_write_dec(const char *label, serial_u32 value);

#endif
