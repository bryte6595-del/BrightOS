/*
 * BrightOS PCI configuration-space enumerator.
 *
 * Uses PCI configuration mechanism #1 (CF8/CFC). This stage only discovers
 * functions and records identifiers. The UHCI layer requests only its
 * already-assigned I/O BAR and enables I/O decoding plus bus mastering.
 */
#include "pci.h"
#include "serial.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

#define PCI_CONFIG_ADDRESS 0xCF8u
#define PCI_CONFIG_DATA 0xCFCu
#define PCI_MAX_FUNCTIONS 128u

struct pci_function {
    u8 bus;
    u8 device;
    u8 function;
    u8 class_code;
    u8 subclass;
    u8 programming_interface;
    u8 header_type;
    u16 vendor_id;
    u16 device_id;
};

static struct pci_function functions[PCI_MAX_FUNCTIONS];
static u32 function_count;
static u32 usb_controller_count;
static int initialized;

static void pci_out32(u16 port, u32 value)
{
    __asm__ volatile ("outl %0, %1" : : "a"(value), "Nd"(port));
}

static u32 pci_in32(u16 port)
{
    u32 value;
    __asm__ volatile ("inl %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static u32 pci_read32(u8 bus, u8 device, u8 function, u8 offset)
{
    u32 address = 0x80000000u |
                  ((u32)bus << 16) |
                  ((u32)device << 11) |
                  ((u32)function << 8) |
                  ((u32)offset & 0xFCu);
    pci_out32(PCI_CONFIG_ADDRESS, address);
    return pci_in32(PCI_CONFIG_DATA);
}

static u16 pci_read16(u8 bus, u8 device, u8 function, u8 offset)
{
    u32 value = pci_read32(bus, device, function, offset);
    return (u16)(value >> ((offset & 2u) * 8u));
}

static void pci_record(u8 bus, u8 device, u8 function)
{
    u32 id;
    u32 class_register;
    u32 header_register;
    struct pci_function *entry;

    if (function_count >= PCI_MAX_FUNCTIONS) {
        return;
    }

    id = pci_read32(bus, device, function, 0x00u);
    if ((id & 0xFFFFu) == 0xFFFFu) {
        return;
    }

    class_register = pci_read32(bus, device, function, 0x08u);
    header_register = pci_read32(bus, device, function, 0x0Cu);
    entry = &functions[function_count++];

    entry->bus = bus;
    entry->device = device;
    entry->function = function;
    entry->vendor_id = (u16)(id & 0xFFFFu);
    entry->device_id = (u16)(id >> 16);
    entry->class_code = (u8)(class_register >> 24);
    entry->subclass = (u8)(class_register >> 16);
    entry->programming_interface = (u8)(class_register >> 8);
    entry->header_type = (u8)(header_register >> 16);

    if (entry->class_code == 0x0Cu && entry->subclass == 0x03u) {
        ++usb_controller_count;
        serial_write("BRIGHTOS_USB_CONTROLLER_DETECTED ");
        serial_write_hex("BDF=", ((u32)bus << 16) |
                                  ((u32)device << 8) | function);
        if (entry->programming_interface == 0x00u) {
            serial_write("USB_CONTROLLER=UHCI\n");
        } else if (entry->programming_interface == 0x10u) {
            serial_write("USB_CONTROLLER=OHCI\n");
        } else if (entry->programming_interface == 0x20u) {
            serial_write("USB_CONTROLLER=EHCI\n");
        } else if (entry->programming_interface == 0x30u) {
            serial_write("USB_CONTROLLER=xHCI\n");
        } else {
            serial_write("USB_CONTROLLER=unknown\n");
        }
    }

    serial_write("PCI ");
    serial_write_hex("BDF=", ((u32)bus << 16) |
                              ((u32)device << 8) | function);
    serial_write_hex(" ID=", id);
    serial_write_hex(" CLASS=", class_register >> 8);
    serial_write("\n");
}

int pci_init(void)
{
    u32 bus;
    u32 device;

    function_count = 0u;
    usb_controller_count = 0u;
    initialized = 0;

    for (bus = 0u; bus < 256u; ++bus) {
        for (device = 0u; device < 32u; ++device) {
            u32 header;
            u32 function;

            if (pci_read16((u8)bus, (u8)device, 0u, 0x00u) == 0xFFFFu) {
                continue;
            }

            pci_record((u8)bus, (u8)device, 0u);
            header = pci_read32((u8)bus, (u8)device, 0u, 0x0Cu);
            if (((header >> 16) & 0x80u) == 0u) {
                continue;
            }

            for (function = 1u; function < 8u; ++function) {
                pci_record((u8)bus, (u8)device, (u8)function);
            }
        }
    }

    initialized = 1;
    serial_write_hex("PCI_FUNCTION_COUNT=", function_count);
    return function_count != 0u;
}

int pci_self_test(void)
{
    if (!initialized || function_count == 0u) {
        return 0;
    }

    /* QEMU's standard PC machine exposes a PCI host bridge at 00:00.0. */
    return pci_read16(0u, 0u, 0u, 0x00u) != 0xFFFFu;
}

pci_u32 pci_device_count(void)
{
    return initialized ? function_count : 0u;
}

pci_u32 pci_usb_controller_count(void)
{
    return initialized ? usb_controller_count : 0u;
}

int pci_usb_controller_get(pci_u32 index, pci_usb_controller_info_t *info)
{
    u32 found = 0u;
    u32 item;

    if (!initialized || info == (pci_usb_controller_info_t *)0) {
        return 0;
    }
    for (item = 0u; item < function_count; ++item) {
        const struct pci_function *entry = &functions[item];
        if (entry->class_code == 0x0Cu && entry->subclass == 0x03u) {
            if (found == index) {
                info->vendor_id = entry->vendor_id;
                info->device_id = entry->device_id;
                info->bus = entry->bus;
                info->device = entry->device;
                info->function = entry->function;
                info->programming_interface = entry->programming_interface;
                info->bar4 = pci_read32(entry->bus, entry->device,
                                         entry->function, 0x20u);
                return 1;
            }
            ++found;
        }
    }
    return 0;
}

pci_u32 pci_config_read32(pci_u8 bus, pci_u8 device,
                          pci_u8 function, pci_u8 offset)
{
    return pci_read32(bus, device, function, offset);
}

void pci_config_write32(pci_u8 bus, pci_u8 device,
                        pci_u8 function, pci_u8 offset, pci_u32 value)
{
    u32 address = 0x80000000u |
                  ((u32)bus << 16) |
                  ((u32)device << 11) |
                  ((u32)function << 8) |
                  ((u32)offset & 0xFCu);
    pci_out32(PCI_CONFIG_ADDRESS, address);
    pci_out32(PCI_CONFIG_DATA, value);
}
