#ifndef BRIGHTOS_GRAPHICS_H
#define BRIGHTOS_GRAPHICS_H

typedef unsigned int graphics_u32;

int graphics_init(graphics_u32 multiboot_info_address);
int graphics_is_active(void);
graphics_u32 graphics_width(void);
graphics_u32 graphics_height(void);
int graphics_self_test(void);

graphics_u32 graphics_color_rgb(unsigned char red, unsigned char green,
                                unsigned char blue);
void graphics_fill_rect(graphics_u32 x, graphics_u32 y,
                        graphics_u32 width, graphics_u32 height,
                        graphics_u32 color);
void graphics_draw_rect(graphics_u32 x, graphics_u32 y,
                        graphics_u32 width, graphics_u32 height,
                        graphics_u32 color);
void graphics_draw_text(graphics_u32 x, graphics_u32 y, const char *text,
                        graphics_u32 foreground,
                        graphics_u32 background);
void graphics_console_init(void);
void graphics_console_clear(void);
void graphics_console_putc(graphics_u32 column, graphics_u32 row, char character);
void graphics_console_scroll(void);

#endif
