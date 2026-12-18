#ifndef BRIGHTOS_GRAPHICS_H
#define BRIGHTOS_GRAPHICS_H

typedef unsigned int graphics_u32;

int graphics_init(graphics_u32 multiboot_info_address);
int graphics_is_active(void);
int graphics_self_test(void);
void graphics_console_init(void);
void graphics_console_clear(void);
void graphics_console_putc(graphics_u32 column, graphics_u32 row, char character);
void graphics_console_scroll(void);

#endif
