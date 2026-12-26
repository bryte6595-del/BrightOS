#ifndef BRIGHTOS_GRAPHICS_H
#define BRIGHTOS_GRAPHICS_H

typedef unsigned int graphics_u32;

int graphics_init(graphics_u32 multiboot_info_address);
int graphics_is_active(void);
int graphics_self_test(void);
graphics_u32 graphics_width(void);
graphics_u32 graphics_height(void);
graphics_u32 graphics_color(unsigned char red, unsigned char green,
                            unsigned char blue);
void graphics_fill(graphics_u32 x, graphics_u32 y, graphics_u32 width,
                   graphics_u32 height, graphics_u32 color);
void graphics_line(graphics_u32 x0, graphics_u32 y0,
                   graphics_u32 x1, graphics_u32 y1,
                   graphics_u32 color);
void graphics_cursor_reset(void);
void graphics_cursor_hide(void);
int graphics_cursor_self_test(void);
void graphics_cursor_update(graphics_u32 x, graphics_u32 y);
void graphics_text(graphics_u32 x, graphics_u32 y, const char *text,
                   graphics_u32 foreground, graphics_u32 background);
void graphics_console_init(void);
void graphics_console_clear(void);
void graphics_console_putc(graphics_u32 column, graphics_u32 row, char character);
void graphics_console_scroll(void);

#endif
