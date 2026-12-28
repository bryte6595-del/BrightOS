#ifndef BRIGHTOS_MOUSE_H
#define BRIGHTOS_MOUSE_H

typedef struct mouse_event {
    int dx;
    int dy;
    unsigned char buttons;
} mouse_event_t;

int mouse_init(void);
void mouse_irq_byte(unsigned char value);
int mouse_read_event(mouse_event_t *event);
void mouse_inject_event(int dx, int dy, unsigned char buttons);

#endif
