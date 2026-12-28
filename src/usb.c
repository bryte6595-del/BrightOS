/*
 * BrightOS UHCI USB 1.1 host-controller core.
 *
 * This first USB layer performs real controller initialization, root-port
 * reset, USB device-address assignment, and descriptor/configuration parsing.
 * HID reports and mass-storage data transfers are deliberately separate
 * follow-on layers; controller detection alone is never reported as a device.
 */
#include "usb.h"
#include "pci.h"
#include "dma.h"
#include "serial.h"
#include "interrupts.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

#define UHCI_CLASS 0x0Cu
#define UHCI_SUBCLASS 0x03u
#define UHCI_PROG_IF 0x00u
#define UHCI_REG_COMMAND 0x00u
#define UHCI_REG_STATUS 0x02u
#define UHCI_REG_INTERRUPT 0x04u
#define UHCI_REG_FRAME_NUMBER 0x06u
#define UHCI_REG_FRAME_BASE 0x08u
#define UHCI_REG_SOF 0x0Cu
#define UHCI_REG_PORT1 0x10u
#define UHCI_REG_PORT2 0x12u
#define UHCI_CMD_RUN 0x0001u
#define UHCI_CMD_RESET 0x0002u
#define UHCI_CMD_CONFIGURE 0x0040u
#define UHCI_CMD_MAX_PACKET 0x0080u
#define UHCI_STATUS_HALTED 0x0020u
#define UHCI_PORT_CONNECTED 0x0001u
#define UHCI_PORT_CONNECT_CHANGE 0x0002u
#define UHCI_PORT_ENABLED 0x0004u
#define UHCI_PORT_ENABLE_CHANGE 0x0008u
#define UHCI_PORT_LOW_SPEED 0x0100u
#define UHCI_PORT_RESET 0x0200u
#define UHCI_LINK_TERMINATE 0x00000001u
#define UHCI_LINK_QH 0x00000002u
#define UHCI_TD_ACTIVE 0x00800000u
#define UHCI_TD_ERROR_MASK 0x007E0000u
#define UHCI_TD_RETRY_3 0x18000000u
#define UHCI_TD_MAX_LENGTH(length) ((length) == 0u ? 0x7FFu : ((length) - 1u))
#define USB_PID_SETUP 0x2Du
#define USB_PID_IN 0x69u
#define USB_PID_OUT 0xE1u
#define USB_REQ_GET_DESCRIPTOR 6u
#define USB_REQ_SET_ADDRESS 5u
#define USB_REQ_SET_CONFIGURATION 9u
#define USB_DESC_DEVICE 1u
#define USB_DESC_CONFIGURATION 2u
#define USB_DESC_INTERFACE 4u
#define USB_DESC_ENDPOINT 5u
#define USB_CLASS_HID 3u
#define USB_CLASS_MASS_STORAGE 8u
#define USB_HID_SUBCLASS_BOOT 1u
#define USB_HID_PROTOCOL_KEYBOARD 1u
#define USB_HID_PROTOCOL_MOUSE 2u
#define USB_MSC_SUBCLASS_SCSI 6u
#define USB_MSC_PROTOCOL_BULK_ONLY 0x50u
#define USB_MAX_DEVICES 8u
#define USB_MAX_CONFIG_BYTES 256u
#define UHCI_TD_COUNT 32u
#define UHCI_QH_SLOT_SIZE 16u

struct uhci_qh {
    u32 horizontal;
    u32 element;
} __attribute__((packed, aligned(16)));

struct uhci_td {
    u32 link;
    u32 status;
    u32 token;
    u32 buffer;
} __attribute__((packed, aligned(16)));

struct uhci_schedule {
    struct uhci_qh queue_head;
    u32 queue_head_padding[2];
    struct uhci_td descriptors[UHCI_TD_COUNT];
} __attribute__((packed, aligned(16)));

struct usb_setup_packet {
    u8 request_type;
    u8 request;
    u16 value;
    u16 index;
    u16 length;
} __attribute__((packed));

typedef struct usb_device_info {
    u8 address;
    u8 port;
    u8 low_speed;
    u8 max_packet0;
    u8 configuration;
    u8 interface_number;
    u8 interface_class;
    u8 interface_subclass;
    u8 interface_protocol;
    u8 endpoint_in;
    u8 endpoint_out;
    u16 max_packet_in;
    u16 max_packet_out;
    u16 vendor_id;
    u16 product_id;
    u8 present;
} usb_device_info_t;

static u16 uhci_io_base;
static int uhci_ready;
static dma_buffer_t frame_list_dma;
static dma_buffer_t schedule_dma;
static dma_buffer_t transfer_dma;
static usb_device_info_t devices[USB_MAX_DEVICES];
static u32 device_count;
static u32 keyboard_count;
static u32 mouse_count;
static u32 storage_count;
static u8 next_device_address;

static void outb(u16 port, u8 value)
{
    __asm__ volatile ("outb %0, %1" : : "a"(value), "Nd"(port));
}

static void outw(u16 port, u16 value)
{
    __asm__ volatile ("outw %0, %1" : : "a"(value), "Nd"(port));
}

static void outl(u16 port, u32 value)
{
    __asm__ volatile ("outl %0, %1" : : "a"(value), "Nd"(port));
}

static u16 inw(u16 port)
{
    u16 value;
    __asm__ volatile ("inw %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static void memory_barrier(void)
{
    __asm__ volatile ("" : : : "memory");
}

static void clear_frame_list(void)
{
    u32 *frames = (u32 *)frame_list_dma.virtual_address;
    u32 index;
    for (index = 0u; index < 1024u; ++index) {
        frames[index] = UHCI_LINK_TERMINATE;
    }
    memory_barrier();
}

static int uhci_reset(void)
{
    u32 limit;
    u16 command;

    outw((u16)(uhci_io_base + UHCI_REG_COMMAND), UHCI_CMD_RESET);
    limit = 1000000u;
    while ((inw((u16)(uhci_io_base + UHCI_REG_COMMAND)) &
            UHCI_CMD_RESET) != 0u && limit != 0u) {
        --limit;
    }
    if (limit == 0u) return 0;

    outw((u16)(uhci_io_base + UHCI_REG_STATUS), 0x003Fu);
    outw((u16)(uhci_io_base + UHCI_REG_INTERRUPT), 0u);
    outw((u16)(uhci_io_base + UHCI_REG_FRAME_NUMBER), 0u);
    outl((u16)(uhci_io_base + UHCI_REG_FRAME_BASE),
         frame_list_dma.physical_address);
    outb((u16)(uhci_io_base + UHCI_REG_SOF), 0x40u);

    clear_frame_list();
    command = (u16)(UHCI_CMD_CONFIGURE | UHCI_CMD_MAX_PACKET);
    outw((u16)(uhci_io_base + UHCI_REG_COMMAND), command);
    outw((u16)(uhci_io_base + UHCI_REG_COMMAND),
         (u16)(command | UHCI_CMD_RUN));

    limit = 1000000u;
    while ((inw((u16)(uhci_io_base + UHCI_REG_STATUS)) &
            UHCI_STATUS_HALTED) != 0u && limit != 0u) {
        --limit;
    }
    if (limit == 0u) return 0;
    return 1;
}

static int uhci_init(void)
{
    pci_device_t controller;
    pci_bar_t bar;
    u32 index;

    if (!pci_find_class(UHCI_CLASS, UHCI_SUBCLASS, UHCI_PROG_IF,
                        0u, &controller)) return 0;
    if (!pci_get_bar(&controller, 4u, &bar) || !bar.is_io ||
        bar.base == 0u || bar.base > 0xFFF0u || bar.size < 0x20u) {
        serial_write("BRIGHTOS_UHCI_BAD_IO_BAR\n");
        return 0;
    }
    if (!pci_enable_device(&controller, 1, 0, 1)) {
        serial_write("BRIGHTOS_UHCI_PCI_ENABLE_FAILED\n");
        return 0;
    }

    uhci_io_base = (u16)bar.base;
    frame_list_dma.virtual_address = (void *)0;
    frame_list_dma.physical_address = 0u;
    frame_list_dma.size = 0u;
    frame_list_dma.frame_count = 0u;
    schedule_dma.virtual_address = (void *)0;
    schedule_dma.physical_address = 0u;
    schedule_dma.size = 0u;
    schedule_dma.frame_count = 0u;
    transfer_dma.virtual_address = (void *)0;
    transfer_dma.physical_address = 0u;
    transfer_dma.size = 0u;
    transfer_dma.frame_count = 0u;

    if (!dma_alloc(&frame_list_dma, 4096u, 4096u, 32u) ||
        !dma_alloc(&schedule_dma, 4096u, 4096u, 32u) ||
        !dma_alloc(&transfer_dma, 4096u, 4096u, 32u)) {
        serial_write("BRIGHTOS_UHCI_DMA_ALLOC_FAILED\n");
        return 0;
    }

    for (index = 0u; index < USB_MAX_DEVICES; ++index) {
        u8 *bytes = (u8 *)&devices[index];
        u32 byte_index;
        for (byte_index = 0u; byte_index < sizeof(devices[index]); ++byte_index) {
            bytes[byte_index] = 0u;
        }
    }
    device_count = 0u;
    keyboard_count = 0u;
    mouse_count = 0u;
    storage_count = 0u;
    next_device_address = 1u;

    if (!uhci_reset()) {
        serial_write("BRIGHTOS_UHCI_RESET_FAILED\n");
        return 0;
    }
    serial_write_hex("BRIGHTOS_UHCI_IO_BASE=", uhci_io_base);
    serial_write("BRIGHTOS_UHCI_READY\n");
    return 1;
}

static int uhci_port_reset(u32 port_index, int *low_speed)
{
    u16 port = (u16)(uhci_io_base +
                     (port_index == 0u ? UHCI_REG_PORT1 : UHCI_REG_PORT2));
    u16 value = inw(port);
    u32 wait_count;

    if ((value & UHCI_PORT_CONNECTED) == 0u) return 0;

    /*
     * UHCI requires change bits to be acknowledged separately from reset.
     * Keep reset asserted for 100 ms, deassert it, allow 50 ms recovery, then
     * set Port Enable and wait for the controller to report it enabled.
     */
    outw(port, UHCI_PORT_CONNECT_CHANGE);
    outw(port, UHCI_PORT_ENABLE_CHANGE);

    value = inw(port);
    outw(port, (u16)((value & 0x01C0u) | UHCI_PORT_RESET));
    timer_wait_ticks(10u);

    value = inw(port);
    outw(port, (u16)(value & 0x01C0u));
    timer_wait_ticks(5u);

    value = inw(port);
    outw(port, (u16)((value & 0x01C0u) | UHCI_PORT_ENABLED));

    for (wait_count = 0u; wait_count < 10u; ++wait_count) {
        value = inw(port);
        if ((value & UHCI_PORT_ENABLED) != 0u) break;
        timer_wait_ticks(1u);
    }

    value = inw(port);
    serial_write_hex("BRIGHTOS_UHCI_PORT_STATUS=", value);
    if ((value & UHCI_PORT_CONNECTED) == 0u ||
        (value & UHCI_PORT_ENABLED) == 0u) {
        serial_write_hex("BRIGHTOS_UHCI_PORT_NOT_ENABLED=", port_index + 1u);
        return 0;
    }

    *low_speed = (value & UHCI_PORT_LOW_SPEED) != 0u;
    serial_write_hex("BRIGHTOS_UHCI_PORT_ENABLED=", port_index + 1u);
    return 1;
}

static u32 uhci_td_token(u8 pid, u8 address, u8 endpoint,
                         u8 toggle, u32 length)
{
    return (u32)pid |
           ((u32)(address & 0x7Fu) << 8) |
           ((u32)(endpoint & 0x0Fu) << 15) |
           ((u32)(toggle & 1u) << 19) |
           (UHCI_TD_MAX_LENGTH(length) << 21);
}

static int uhci_control_transfer(u8 address, u8 low_speed, u8 max_packet,
                                 const struct usb_setup_packet *setup,
                                 u8 *data, u32 *actual_length)
{
    struct uhci_schedule *schedule =
        (struct uhci_schedule *)schedule_dma.virtual_address;
    struct uhci_td *tds = (struct uhci_td *)((u8 *)schedule + UHCI_QH_SLOT_SIZE);
    u8 *buffer = (u8 *)transfer_dma.virtual_address;
    u32 transfer_length;
    u32 packet_count;
    u32 td_count;
    u32 index;
    u32 offset = 0u;
    u32 low_speed_flag = low_speed ? (1u << 26) : 0u;
    u32 *frames = (u32 *)frame_list_dma.virtual_address;
    u32 wait_count;
    int pending;

    if (setup == (const struct usb_setup_packet *)0 ||
        actual_length == (u32 *)0) return 0;
    transfer_length = setup->length;
    packet_count = transfer_length == 0u ? 0u :
        (transfer_length + max_packet - 1u) / max_packet;
    td_count = packet_count + 2u;
    if (td_count > UHCI_TD_COUNT || transfer_length > 1024u ||
        max_packet == 0u) return 0;

    {
        const u8 *setup_bytes = (const u8 *)setup;
        for (index = 0u; index < 8u; ++index) buffer[index] = setup_bytes[index];
    }
    for (index = 8u; index < 8u + transfer_length; ++index) buffer[index] = 0u;

    schedule->queue_head.horizontal = UHCI_LINK_TERMINATE;
    schedule->queue_head.element = schedule_dma.physical_address +
                                  (u32)UHCI_QH_SLOT_SIZE;
    for (index = 0u; index < td_count; ++index) {
        tds[index].link = index + 1u < td_count ?
            schedule_dma.physical_address +
            (u32)UHCI_QH_SLOT_SIZE +
            (index + 1u) * (u32)sizeof(struct uhci_td) :
            UHCI_LINK_TERMINATE;
        tds[index].status = 0x000007FFu | UHCI_TD_ACTIVE |
                            UHCI_TD_RETRY_3 | low_speed_flag;
        tds[index].buffer = 0u;
    }

    tds[0].token = uhci_td_token(USB_PID_SETUP, address, 0u, 0u, 8u);
    tds[0].buffer = transfer_dma.physical_address;

    for (index = 0u; index < packet_count; ++index) {
        u32 chunk = transfer_length - offset;
        u8 toggle = (u8)((index + 1u) & 1u);
        u8 pid = (setup->request_type & 0x80u) != 0u ?
                 USB_PID_IN : USB_PID_OUT;
        if (chunk > max_packet) chunk = max_packet;
        tds[index + 1u].token =
            uhci_td_token(pid, address, 0u, toggle, chunk);
        tds[index + 1u].buffer = transfer_dma.physical_address + 8u + offset;
        offset += chunk;
    }

    tds[td_count - 1u].token =
        uhci_td_token((setup->request_type & 0x80u) != 0u ?
                      USB_PID_OUT : USB_PID_IN,
                      address, 0u, 1u, 0u);
    tds[td_count - 1u].buffer = 0u;

    memory_barrier();
    for (index = 0u; index < 1024u; ++index) {
        frames[index] = schedule_dma.physical_address | UHCI_LINK_QH;
    }
    memory_barrier();
    outw((u16)(uhci_io_base + UHCI_REG_STATUS), 0x003Fu);

    pending = 1;
    for (wait_count = 0u; wait_count < 30u && pending; ++wait_count) {
        timer_wait_ticks(1u);
        pending = 0;
        for (index = 0u; index < td_count; ++index) {
            if ((tds[index].status & UHCI_TD_ACTIVE) != 0u) {
                pending = 1;
                break;
            }
        }
    }

    clear_frame_list();
    schedule->queue_head.element = UHCI_LINK_TERMINATE;
    memory_barrier();

    if (pending) {
        serial_write("BRIGHTOS_UHCI_TRANSFER_TIMEOUT\n");
        return 0;
    }

    for (index = 0u; index < td_count; ++index) {
        if ((tds[index].status & UHCI_TD_ERROR_MASK) != 0u) {
            serial_write_hex("BRIGHTOS_UHCI_TD_ERROR=", tds[index].status);
            return 0;
        }
    }

    *actual_length = 0u;
    for (index = 0u; index < packet_count; ++index) {
        u32 status = tds[index + 1u].status;
        u32 actual = status & 0x7FFu;
        if (actual != 0x7FFu) {
            actual += 1u;
            *actual_length += actual;
        }
    }
    if (data != (u8 *)0) {
        for (index = 0u; index < *actual_length; ++index) {
            data[index] = buffer[8u + index];
        }
    }
    return 1;
}

static int usb_get_descriptor(u8 address, u8 low_speed, u8 max_packet,
                              u8 descriptor_type, u8 descriptor_index,
                              u8 *buffer, u16 length, u32 *actual)
{
    struct usb_setup_packet setup;
    setup.request_type = 0x80u;
    setup.request = USB_REQ_GET_DESCRIPTOR;
    setup.value = (u16)(((u16)descriptor_type << 8) | descriptor_index);
    setup.index = 0u;
    setup.length = length;
    return uhci_control_transfer(address, low_speed, max_packet,
                                 &setup, buffer, actual);
}

static int usb_set_address(u8 address, u8 new_address,
                           u8 low_speed, u8 max_packet)
{
    struct usb_setup_packet setup;
    u32 actual = 0u;
    setup.request_type = 0x00u;
    setup.request = USB_REQ_SET_ADDRESS;
    setup.value = new_address;
    setup.index = 0u;
    setup.length = 0u;
    if (!uhci_control_transfer(address, low_speed, max_packet,
                               &setup, (u8 *)0, &actual)) return 0;
    timer_wait_ticks(1u);
    return 1;
}

static int usb_set_configuration(u8 address, u8 configuration,
                                 u8 low_speed, u8 max_packet)
{
    struct usb_setup_packet setup;
    u32 actual = 0u;
    setup.request_type = 0x00u;
    setup.request = USB_REQ_SET_CONFIGURATION;
    setup.value = configuration;
    setup.index = 0u;
    setup.length = 0u;
    return uhci_control_transfer(address, low_speed, max_packet,
                                 &setup, (u8 *)0, &actual);
}

static void usb_parse_configuration(usb_device_info_t *device,
                                    const u8 *configuration, u32 length)
{
    u32 offset = 0u;
    u8 current_class = 0u;
    u8 current_subclass = 0u;
    u8 current_protocol = 0u;
    u8 current_interface = 0u;
    int interface_selected = 0;

    while (offset + 2u <= length) {
        u8 descriptor_length = configuration[offset];
        u8 descriptor_type = configuration[offset + 1u];
        if (descriptor_length < 2u || offset + descriptor_length > length) {
            break;
        }

        if (descriptor_type == USB_DESC_INTERFACE && descriptor_length >= 9u) {
            current_interface = configuration[offset + 2u];
            current_class = configuration[offset + 5u];
            current_subclass = configuration[offset + 6u];
            current_protocol = configuration[offset + 7u];
            if (current_class == USB_CLASS_HID ||
                current_class == USB_CLASS_MASS_STORAGE) {
                device->interface_number = current_interface;
                device->interface_class = current_class;
                device->interface_subclass = current_subclass;
                device->interface_protocol = current_protocol;
                interface_selected = 1;
            } else {
                interface_selected = 0;
            }
        } else if (descriptor_type == USB_DESC_ENDPOINT &&
                   descriptor_length >= 7u && interface_selected) {
            u8 endpoint_address = configuration[offset + 2u];
            u8 attributes = configuration[offset + 3u];
            u16 max_packet = (u16)(configuration[offset + 4u] |
                                   ((u16)configuration[offset + 5u] << 8));
            if ((attributes & 3u) == 2u) {
                if ((endpoint_address & 0x80u) != 0u) {
                    device->endpoint_in = endpoint_address;
                    device->max_packet_in = (u16)(max_packet & 0x07FFu);
                } else {
                    device->endpoint_out = endpoint_address;
                    device->max_packet_out = (u16)(max_packet & 0x07FFu);
                }
            }
        }
        offset += descriptor_length;
    }
}

static int usb_enumerate_port(u32 port_index)
{
    u8 device_descriptor[18];
    u8 configuration[USB_MAX_CONFIG_BYTES];
    u8 first_packet[8];
    u32 actual = 0u;
    u16 total_length;
    u8 low_speed = 0u;
    int port_low_speed = 0;
    u8 max_packet = 8u;
    u8 address;
    u8 configuration_value;
    usb_device_info_t *device;

    if (device_count >= USB_MAX_DEVICES ||
        !uhci_port_reset(port_index, &port_low_speed)) return 0;
    low_speed = (u8)(port_low_speed != 0);

    if (!usb_get_descriptor(0u, low_speed, 8u, USB_DESC_DEVICE, 0u,
                            first_packet, sizeof(first_packet), &actual) ||
        actual < 8u || first_packet[0] < 8u ||
        first_packet[1] != USB_DESC_DEVICE) {
        serial_write_hex("BRIGHTOS_USB_PORT_DESCRIPTOR_FAILED=", port_index + 1u);
        return 0;
    }

    max_packet = first_packet[7];
    if (max_packet != 8u && max_packet != 16u &&
        max_packet != 32u && max_packet != 64u) {
        serial_write("BRIGHTOS_USB_BAD_EP0_PACKET_SIZE\n");
        return 0;
    }

    address = next_device_address++;
    if (address == 0u || address > 127u ||
        !usb_set_address(0u, address, low_speed, 8u)) {
        serial_write("BRIGHTOS_USB_SET_ADDRESS_FAILED\n");
        return 0;
    }

    actual = 0u;
    if (!usb_get_descriptor(address, low_speed, max_packet,
                            USB_DESC_DEVICE, 0u,
                            device_descriptor, sizeof(device_descriptor),
                            &actual) || actual < sizeof(device_descriptor)) {
        serial_write("BRIGHTOS_USB_DEVICE_DESCRIPTOR_FAILED\n");
        return 0;
    }

    actual = 0u;
    if (!usb_get_descriptor(address, low_speed, max_packet,
                            USB_DESC_CONFIGURATION, 0u,
                            configuration, 9u, &actual) || actual < 9u) {
        serial_write("BRIGHTOS_USB_CONFIG_HEADER_FAILED\n");
        return 0;
    }
    total_length = (u16)(configuration[2] |
                         ((u16)configuration[3] << 8));
    if (total_length < 9u || total_length > USB_MAX_CONFIG_BYTES) {
        serial_write("BRIGHTOS_USB_CONFIG_LENGTH_INVALID\n");
        return 0;
    }

    actual = 0u;
    if (!usb_get_descriptor(address, low_speed, max_packet,
                            USB_DESC_CONFIGURATION, 0u,
                            configuration, total_length, &actual) ||
        actual < 9u) {
        serial_write("BRIGHTOS_USB_CONFIG_DESCRIPTOR_FAILED\n");
        return 0;
    }

    device = &devices[device_count];
    device->address = address;
    device->port = (u8)port_index;
    device->low_speed = low_speed;
    device->max_packet0 = max_packet;
    device->vendor_id = (u16)(device_descriptor[8] |
                              ((u16)device_descriptor[9] << 8));
    device->product_id = (u16)(device_descriptor[10] |
                               ((u16)device_descriptor[11] << 8));
    configuration_value = configuration[5];
    usb_parse_configuration(device, configuration, actual);

    if (!usb_set_configuration(address, configuration_value,
                               low_speed, max_packet)) {
        serial_write("BRIGHTOS_USB_SET_CONFIGURATION_FAILED\n");
        return 0;
    }

    device->configuration = configuration_value;
    device->present = 1u;
    ++device_count;

    serial_write_hex("BRIGHTOS_USB_DEVICE_ADDRESS=", address);
    serial_write_hex("BRIGHTOS_USB_DEVICE_VENDOR=", device->vendor_id);
    serial_write_hex("BRIGHTOS_USB_DEVICE_PRODUCT=", device->product_id);
    serial_write_hex("BRIGHTOS_USB_DEVICE_CLASS=", device->interface_class);

    if (device->interface_class == USB_CLASS_HID &&
        device->interface_subclass == USB_HID_SUBCLASS_BOOT &&
        device->interface_protocol == USB_HID_PROTOCOL_KEYBOARD) {
        ++keyboard_count;
        serial_write("BRIGHTOS_USB_HID_KEYBOARD_DETECTED\n");
    } else if (device->interface_class == USB_CLASS_HID &&
               device->interface_subclass == USB_HID_SUBCLASS_BOOT &&
               device->interface_protocol == USB_HID_PROTOCOL_MOUSE) {
        ++mouse_count;
        serial_write("BRIGHTOS_USB_HID_MOUSE_DETECTED\n");
    } else if (device->interface_class == USB_CLASS_MASS_STORAGE &&
               device->interface_subclass == USB_MSC_SUBCLASS_SCSI &&
               device->interface_protocol == USB_MSC_PROTOCOL_BULK_ONLY) {
        ++storage_count;
        serial_write("BRIGHTOS_USB_MASS_STORAGE_DETECTED\n");
    }
    serial_write("BRIGHTOS_USB_DEVICE_ENUMERATED\n");
    return 1;
}

int usb_init(void)
{
    u32 port;

    uhci_ready = 0;
    device_count = 0u;
    keyboard_count = 0u;
    mouse_count = 0u;
    storage_count = 0u;

    if (!uhci_init()) {
        serial_write("BRIGHTOS_USB_HOST_UNAVAILABLE\n");
        return 0;
    }
    uhci_ready = 1;

    for (port = 0u; port < 2u; ++port) {
        (void)usb_enumerate_port(port);
    }

    serial_write_hex("BRIGHTOS_USB_DEVICE_COUNT=", device_count);
    serial_write_hex("BRIGHTOS_USB_KEYBOARD_COUNT=", keyboard_count);
    serial_write_hex("BRIGHTOS_USB_MOUSE_COUNT=", mouse_count);
    serial_write_hex("BRIGHTOS_USB_STORAGE_COUNT=", storage_count);
    serial_write("BRIGHTOS_USB_ENUM_OK\n");
    return 1;
}

int usb_controller_available(void)
{
    return uhci_ready;
}

usb_u32 usb_device_count(void)
{
    return device_count;
}

usb_u32 usb_keyboard_count(void)
{
    return keyboard_count;
}

usb_u32 usb_mouse_count(void)
{
    return mouse_count;
}

usb_u32 usb_storage_count(void)
{
    return storage_count;
}
