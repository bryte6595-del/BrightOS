/*
 * BrightOS PCI configuration-space enumerator.
 *
 * Uses PCI configuration mechanism #1 (CF8/CFC). This stage only discovers
 * functions and records identifiers; it deliberately does not probe or
 * rewrite BARs, enable bus mastering, or touch device registers.
 */
#include "pci.h"
#include "serial.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

#define PCI_CONFIG_ADDRESS 0xCF8u
#define PCI_CONFIG_DATA 0xCFCu
static u32 function_count;
static u32 usb_controller_count;
static u32 network_controller_count;
static u32 rtl8139_count;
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

static void pci_write16(u8 bus, u8 device, u8 function, u8 offset, u16 value)
{
    u32 address = 0x80000000u | ((u32)bus << 16) |
                  ((u32)device << 11) | ((u32)function << 8) |
                  ((u32)offset & 0xFCu);
    pci_out32(PCI_CONFIG_ADDRESS, address);
    __asm__ volatile ("outw %0, %1" : : "a"(value),"Nd"((u16)(PCI_CONFIG_DATA + (offset & 2u))));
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
    u8 class_code;
    u8 subclass;
    u8 programming_interface;

    id = pci_read32(bus, device, function, 0x00u);
    if ((id & 0xFFFFu) == 0xFFFFu) {
        return;
    }

    class_register = pci_read32(bus, device, function, 0x08u);
    class_code = (u8)(class_register >> 24);
    subclass = (u8)(class_register >> 16);
    programming_interface = (u8)(class_register >> 8);
    ++function_count;

    if (class_code == 0x02u) {
        ++network_controller_count;
        if ((id & 0xFFFFu) == 0x10ECu && (id >> 16) == 0x8139u) {
            ++rtl8139_count;
            serial_write("BRIGHTOS_PCI_RTL8139_CANDIDATE
");
        }
        serial_write("BRIGHTOS_PCI_NETWORK_CLASS_DEVICE
");
    }

    if (class_code == 0x0Cu && subclass == 0x03u) {
        ++usb_controller_count;
        serial_write("BRIGHTOS_USB_CONTROLLER_DETECTED ");
        serial_write_hex("BDF=", ((u32)bus << 16) |
                                  ((u32)device << 8) | function);
        if (programming_interface == 0x00u) {
            serial_write("USB_CONTROLLER=UHCI
");
        } else if (programming_interface == 0x10u) {
            serial_write("USB_CONTROLLER=OHCI
");
        } else if (programming_interface == 0x20u) {
            serial_write("USB_CONTROLLER=EHCI
");
        } else if (programming_interface == 0x30u) {
            serial_write("USB_CONTROLLER=xHCI
");
        } else {
            serial_write("USB_CONTROLLER=unknown
");
        }
    }

    serial_write("PCI ");
    serial_write_hex("BDF=", ((u32)bus << 16) |
                              ((u32)device << 8) | function);
    serial_write_hex(" ID=", id);
    serial_write_hex(" CLASS=", class_register >> 8);
    serial_write("
");
}

int pci_init(void)
{
    u32 bus;
    u32 device;

    function_count = 0u;
    usb_controller_count = 0u;
    network_controller_count = 0u;
    rtl8139_count = 0u;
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

int pci_is_available(void)
{
    return initialized && function_count != 0u;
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

pci_u32 pci_network_controller_count(void)
{
    return initialized ? network_controller_count : 0u;
}

pci_u32 pci_rtl8139_count(void)
{
    return initialized ? rtl8139_count : 0u;
}

int pci_find_device(pci_u32 vendor, pci_u32 device_id, pci_u32 index,
                    pci_device_t *result)
{
    u32 bus;
    u32 dev;
    u32 function;
    u32 matches = 0u;

    if (!initialized || result == (pci_device_t *)0 ||
        vendor > 0xFFFFu || device_id > 0xFFFFu) return 0;

    for (bus = 0u; bus < 256u; ++bus) {
        for (dev = 0u; dev < 32u; ++dev) {
            for (function = 0u; function < 8u; ++function) {
                u32 id = pci_read32((u8)bus, (u8)dev, (u8)function, 0u);
                if ((id & 0xFFFFu) == 0xFFFFu) continue;
                if ((id & 0xFFFFu) == vendor &&
                    (id >> 16) == device_id) {
                    if (matches == index) {
                        result->bus = bus;
                        result->device = dev;
                        result->function = function;
                        result->vendor_id = vendor;
                        result->device_id = device_id;
                        result->bar0 = pci_read32((u8)bus, (u8)dev,
                                                  (u8)function, 0x10u);
                        result->irq_line = pci_read32((u8)bus, (u8)dev,
                                                      (u8)function, 0x3Cu) & 0xFFu;
                        return 1;
                    }
                    ++matches;
                }
            }
        }
    }
    return 0;
}

int pci_enable_device(const pci_device_t *device, int io, int memory,
                      int bus_master)
{
    u16 command;
    u8 bus;
    u8 dev;
    u8 function;

    if (device == (const pci_device_t *)0 ||
        device->bus > 255u || device->device > 31u ||
        device->function > 7u) return 0;
    bus = (u8)device->bus;
    dev = (u8)device->device;
    function = (u8)device->function;
    command = pci_read16(bus, dev, function, 0x04u);
    if (io) command |= 0x0001u;
    if (memory) command |= 0x0002u;
    if (bus_master) command |= 0x0004u;
    pci_write16(bus, dev, function, 0x04u, command);
    {
        u16 required = (u16)((io ? 1u : 0u) |
                             (memory ? 2u : 0u) |
                             (bus_master ? 4u : 0u));
        return (pci_read16(bus, dev, function, 0x04u) & required) == required;
    }
}
