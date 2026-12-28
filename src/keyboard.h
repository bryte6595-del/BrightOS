#ifndef BRIGHTOS_KEYBOARD_H
#define BRIGHTOS_KEYBOARD_H

void keyboard_init(void);
int keyboard_getchar(void);
void keyboard_inject_scancode(unsigned char scancode);

#endif
