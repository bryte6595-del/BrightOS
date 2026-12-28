#ifndef BRIGHTOS_USB_H
#define BRIGHTOS_USB_H

typedef unsigned int usb_u32;

int usb_init(void);
void usb_poll(void);
int usb_controller_available(void);
usb_u32 usb_device_count(void);
usb_u32 usb_keyboard_count(void);
usb_u32 usb_mouse_count(void);
usb_u32 usb_storage_count(void);

#endif
