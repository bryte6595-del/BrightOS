#ifndef BRIGHTOS_USB_UHCI_H
#define BRIGHTOS_USB_UHCI_H

typedef unsigned int usb_u32;

int usb_uhci_init(void);
usb_u32 usb_uhci_controller_count(void);
usb_u32 usb_uhci_connected_port_count(void);
int usb_uhci_is_running(void);

#endif
