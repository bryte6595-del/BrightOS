/*
 * BrightOS PCI configuration-space enumerator and lookup service.
 * PCI discovery is optional; drivers must explicitly claim devices.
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
static u32 e1000_count;
static u32 ahci_count;
static u32 storage_controller_count;
static u32 display_controller_count;
static u32 audio_controller_count;
static u32 bridge_count;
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


static void pci_write32(u8 bus, u8 device, u8 function, u8 offset,
                        u32 value)
{
    u32 address = 0x80000000u |
                  ((u32)bus << 16) |
                  ((u32)device << 11) |
                  ((u32)function << 8) |
                  ((u32)offset & 0xFCu);
    pci_out32(PCI_CONFIG_ADDRESS, address);
    pci_out32(PCI_CONFIG_DATA, value);
}

static void pci_write16(u8 bus, u8 device, u8 function, u8 offset,
                        u16 value)
{
    u32 address = 0x80000000u |
                  ((u32)bus << 16) |
                  ((u32)device << 11) |
                  ((u32)function << 8) |
                  ((u32)offset & 0xFCu);
    pci_out32(PCI_CONFIG_ADDRESS, address);
    __asm__ volatile ("outw %0, %1" : :
                      "a"(value),
                      "Nd"((u16)(PCI_CONFIG_DATA + (offset & 2u))));
}

static void pci_record(u8 bus, u8 device, u8 function)
{
    u32 id = pci_read32(bus, device, function, 0x00u);
    u32 class_register;
    u8 class_code;
    u8 subclass;
    u8 programming_interface;

    if ((id & 0xFFFFu) == 0xFFFFu) return;

    class_register = pci_read32(bus, device, function, 0x08u);
    class_code = (u8)(class_register >> 24);
    subclass = (u8)(class_register >> 16);
    programming_interface = (u8)(class_register >> 8);
    ++function_count;
    if (class_code == 0x01u) ++storage_controller_count;
    if (class_code == 0x03u) ++display_controller_count;
    if (class_code == 0x04u) ++audio_controller_count;
    if (class_code == 0x06u) ++bridge_count;

    if ((id & 0xFFFFu) == 0x8086u && (id >> 16) == 0x100Eu) {
        ++e1000_count;
        serial_write("BRIGHTOS_PCI_E1000_CANDIDATE\n");
    }

    if (class_code == 0x01u && subclass == 0x06u &&
        programming_interface == 0x01u) {
        ++ahci_count;
        serial_write("BRIGHTOS_PCI_AHCI_CANDIDATE\n");
    }

    if (class_code == 0x02u) {
        ++network_controller_count;
        if ((id & 0xFFFFu) == 0x10ECu && (id >> 16) == 0x8139u) {
            ++rtl8139_count;
            serial_write("BRIGHTOS_PCI_RTL8139_CANDIDATE\n");
        }
        serial_write("BRIGHTOS_PCI_NETWORK_CLASS_DEVICE\n");
    }

    if (class_code == 0x0Cu && subclass == 0x03u) {
        ++usb_controller_count;
        serial_write("BRIGHTOS_USB_CONTROLLER_DETECTED ");
        serial_write_hex("BDF=", ((u32)bus << 16) |
                                  ((u32)device << 8) | function);
        if (programming_interface == 0x00u) {
            serial_write("USB_CONTROLLER=UHCI\n");
        } else if (programming_interface == 0x10u) {
            serial_write("USB_CONTROLLER=OHCI\n");
        } else if (programming_interface == 0x20u) {
            serial_write("USB_CONTROLLER=EHCI\n");
        } else if (programming_interface == 0x30u) {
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
    network_controller_count = 0u;
    rtl8139_count = 0u;
    e1000_count = 0u;
    ahci_count = 0u;
    storage_controller_count = 0u;
    display_controller_count = 0u;
    audio_controller_count = 0u;
    bridge_count = 0u;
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
            if (((header >> 16) & 0x80u) == 0u) continue;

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
    if (!initialized || function_count == 0u) return 0;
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

pci_u32 pci_e1000_count(void)
{
    return initialized ? e1000_count : 0u;
}

pci_u32 pci_ahci_controller_count(void)
{
    return initialized ? ahci_count : 0u;
}

pci_u32 pci_storage_controller_count(void)
{
    return initialized ? storage_controller_count : 0u;
}

pci_u32 pci_display_controller_count(void)
{
    return initialized ? display_controller_count : 0u;
}

pci_u32 pci_audio_controller_count(void)
{
    return initialized ? audio_controller_count : 0u;
}

pci_u32 pci_bridge_count(void)
{
    return initialized ? bridge_count : 0u;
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
                if ((id & 0xFFFFu) == vendor && (id >> 16) == device_id) {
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



int pci_find_class(pci_u32 class_code, pci_u32 subclass,
                   pci_u32 programming_interface, pci_u32 index,
                   pci_device_t *result)
{
    u32 bus;
    u32 dev;
    u32 function;
    u32 matches = 0u;

    if (!initialized || result == (pci_device_t *)0 ||
        class_code > 0xFFu || subclass > 0xFFu ||
        programming_interface > 0xFFu) return 0;

    for (bus = 0u; bus < 256u; ++bus) {
        for (dev = 0u; dev < 32u; ++dev) {
            for (function = 0u; function < 8u; ++function) {
                u32 id = pci_read32((u8)bus, (u8)dev, (u8)function, 0u);
                u32 class_register;
                if ((id & 0xFFFFu) == 0xFFFFu) continue;
                class_register = pci_read32((u8)bus, (u8)dev,
                                             (u8)function, 0x08u);
                if ((class_register >> 24) != class_code ||
                    ((class_register >> 16) & 0xFFu) != subclass ||
                    ((class_register >> 8) & 0xFFu) !=
                        programming_interface) continue;
                if (matches++ != index) continue;

                result->bus = bus;
                result->device = dev;
                result->function = function;
                result->vendor_id = id & 0xFFFFu;
                result->device_id = id >> 16;
                result->bar0 = pci_read32((u8)bus, (u8)dev,
                                          (u8)function, 0x10u);
                result->irq_line = pci_read32((u8)bus, (u8)dev,
                                              (u8)function, 0x3Cu) & 0xFFu;
                return 1;
            }
        }
    }
    return 0;
}

int pci_get_bar(const pci_device_t *device, pci_u32 index,
                pci_bar_t *result)
{
    u8 bus;
    u8 dev;
    u8 function;
    u32 header_type;
    u32 bar_count;
    u32 offset;
    u32 original_low;
    u32 original_high = 0u;
    u32 mask_low;
    u32 mask_high = 0u;
    u16 command;
    u16 disabled_command;
    pci_u64 base;
    pci_u64 mask;
    pci_u64 size;
    int is_io;
    int is_64;

    if (!initialized || device == (const pci_device_t *)0 ||
        result == (pci_bar_t *)0 || device->bus > 255u ||
        device->device > 31u || device->function > 7u || index > 5u) {
        return 0;
    }

    bus = (u8)device->bus;
    dev = (u8)device->device;
    function = (u8)device->function;
    if (pci_read16(bus, dev, function, 0u) == 0xFFFFu) return 0;

    header_type = (pci_read32(bus, dev, function, 0x0Cu) >> 16) & 0x7Fu;
    if (header_type == 0u) bar_count = 6u;
    else if (header_type == 1u) bar_count = 2u;
    else return 0;
    if (index >= bar_count) return 0;

    if (index != 0u) {
        u32 previous = pci_read32(bus, dev, function,
                                  (u8)(0x10u + (index - 1u) * 4u));
        if ((previous & 1u) == 0u && ((previous >> 1) & 3u) == 2u) {
            return 0; /* This index is the upper half of a 64-bit BAR. */
        }
    }

    offset = 0x10u + index * 4u;
    original_low = pci_read32(bus, dev, function, (u8)offset);
    is_io = (original_low & 1u) != 0u;
    is_64 = 0;
    if (!is_io) {
        u32 memory_type = (original_low >> 1) & 3u;
        if (memory_type == 2u) {
            if (index + 1u >= bar_count) return 0;
            is_64 = 1;
            original_high = pci_read32(bus, dev, function,
                                       (u8)(offset + 4u));
        } else if (memory_type != 0u) {
            return 0;
        }
    }

    command = pci_read16(bus, dev, function, 0x04u);
    disabled_command = (u16)(command & (u16)~3u);
    pci_write16(bus, dev, function, 0x04u, disabled_command);

    pci_write32(bus, dev, function, (u8)offset, 0xFFFFFFFFu);
    if (is_64) {
        pci_write32(bus, dev, function, (u8)(offset + 4u), 0xFFFFFFFFu);
    }
    mask_low = pci_read32(bus, dev, function, (u8)offset);
    if (is_64) {
        mask_high = pci_read32(bus, dev, function, (u8)(offset + 4u));
    }

    pci_write32(bus, dev, function, (u8)offset, original_low);
    if (is_64) {
        pci_write32(bus, dev, function, (u8)(offset + 4u), original_high);
    }
    pci_write16(bus, dev, function, 0x04u, command);

    if (is_io) {
        u32 address_mask = mask_low & ~3u;
        base = (pci_u64)(original_low & ~3u);
        mask = (pci_u64)address_mask;
        size = (pci_u64)((~address_mask) + 1u);
    } else if (is_64) {
        base = ((pci_u64)original_high << 32) |
               (pci_u64)(original_low & ~15u);
        mask = ((pci_u64)mask_high << 32) |
               (pci_u64)(mask_low & ~15u);
        size = (~mask) + 1u;
    } else {
        u32 address_mask = mask_low & ~15u;
        base = (pci_u64)(original_low & ~15u);
        mask = (pci_u64)address_mask;
        size = (pci_u64)((~address_mask) + 1u);
    }

    if (mask == 0u || size == 0u ||
        (size & (size - 1u)) != 0u) return 0;

    result->base = base;
    result->size = size;
    result->is_io = is_io;
    result->is_64 = is_64;
    result->prefetchable = !is_io && ((original_low & 8u) != 0u);
    return 1;
}

int pci_enable_device(const pci_device_t *device, int io, int memory,
                      int bus_master)
{
    u16 command;
    u16 required;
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
    required = (u16)((io ? 1u : 0u) |
                     (memory ? 2u : 0u) |
                     (bus_master ? 4u : 0u));
    pci_write16(bus, dev, function, 0x04u, (u16)(command | required));
    return (pci_read16(bus, dev, function, 0x04u) & required) == required;
}
