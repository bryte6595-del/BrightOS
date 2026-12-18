#ifndef BRIGHTOS_PCI_H
#define BRIGHTOS_PCI_H

typedef unsigned int pci_u32;

int pci_init(void);
int pci_self_test(void);
pci_u32 pci_device_count(void);

#endif
