#ifndef BRIGHTOS_PCI_H
#define BRIGHTOS_PCI_H

typedef unsigned int pci_u32;

int pci_init(void);
int pci_self_test(void);
int pci_is_available(void);
pci_u32 pci_device_count(void);
pci_u32 pci_usb_controller_count(void);
pci_u32 pci_network_controller_count(void);
pci_u32 pci_rtl8139_count(void);

#endif
