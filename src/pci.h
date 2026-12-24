#ifndef BRIGHTOS_PCI_H
#define BRIGHTOS_PCI_H

typedef unsigned int pci_u32;
typedef unsigned short pci_u16;
typedef unsigned char pci_u8;

typedef struct pci_usb_controller_info {
    pci_u16 vendor_id;
    pci_u16 device_id;
    pci_u8 bus;
    pci_u8 device;
    pci_u8 function;
    pci_u8 programming_interface;
    pci_u32 bar4;
} pci_usb_controller_info_t;
typedef unsigned short pci_u16;

typedef struct pci_usb_controller_info {
    pci_u16 vendor_id;
    pci_u16 device_id;
    pci_u8 bus;
    pci_u8 device;
    pci_u8 function;
    pci_u8 programming_interface;
    pci_u32 bar4;
} pci_usb_controller_info_t;

int pci_init(void);
int pci_self_test(void);
pci_u32 pci_device_count(void);
pci_u32 pci_usb_controller_count(void);
int pci_usb_controller_get(pci_u32 index, pci_usb_controller_info_t *info);
pci_u32 pci_config_read32(pci_u8 bus, pci_u8 device,
                          pci_u8 function, pci_u8 offset);
void pci_config_write32(pci_u8 bus, pci_u8 device,
                        pci_u8 function, pci_u8 offset, pci_u32 value);
int pci_usb_controller_get(pci_u32 index, pci_usb_controller_info_t *info);
pci_u32 pci_config_read32(pci_u8 bus, pci_u8 device,
                          pci_u8 function, pci_u8 offset);
void pci_config_write32(pci_u8 bus, pci_u8 device,
                        pci_u8 function, pci_u8 offset, pci_u32 value);

#endif
