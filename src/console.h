#ifndef BRIGHTOS_CONSOLE_H
#define BRIGHTOS_CONSOLE_H

void console_init(void);
void console_clear(void);
void console_putc(char character);
void console_write(const char *message);

#endif
