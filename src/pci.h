#ifndef BRIGHTOS_PCI_H
#define BRIGHTOS_PCI_H

typedef unsigned int pci_u32;

typedef struct pci_device {
    pci_u32 bus;
    pci_u32 device;
    pci_u32 function;
    pci_u32 vendor_id;
    pci_u32 device_id;
    pci_u32 bar0;
    pci_u32 irq_line;
} pci_device_t;

int pci_init(void);
int pci_self_test(void);
int pci_is_available(void);
pci_u32 pci_device_count(void);
pci_u32 pci_usb_controller_count(void);
pci_u32 pci_network_controller_count(void);
pci_u32 pci_rtl8139_count(void);
pci_u32 pci_e1000_count(void);
int pci_find_device(pci_u32 vendor, pci_u32 device, pci_u32 index,
                    pci_device_t *result);
int pci_enable_device(const pci_device_t *device, int io, int memory,
                      int bus_master);

#endif
