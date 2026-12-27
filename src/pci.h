#ifndef BRIGHTOS_PCI_H
#define BRIGHTOS_PCI_H

typedef unsigned int pci_u32;
typedef unsigned long long pci_u64;

typedef struct pci_bar {
    pci_u64 base;
    pci_u64 size;
    int is_io;
    int is_64;
    int prefetchable;
} pci_bar_t;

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
pci_u32 pci_ahci_controller_count(void);
pci_u32 pci_storage_controller_count(void);
pci_u32 pci_display_controller_count(void);
pci_u32 pci_audio_controller_count(void);
pci_u32 pci_bridge_count(void);
int pci_find_device(pci_u32 vendor, pci_u32 device, pci_u32 index,
                    pci_device_t *result);
int pci_find_class(pci_u32 class_code, pci_u32 subclass,
                   pci_u32 programming_interface, pci_u32 index,
                   pci_device_t *result);
int pci_get_bar(const pci_device_t *device, pci_u32 index,
                pci_bar_t *result);
int pci_enable_device(const pci_device_t *device, int io, int memory,
                      int bus_master);

#endif
