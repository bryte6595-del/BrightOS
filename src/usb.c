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
#include "keyboard.h"
#include "mouse.h"
#include "blockdev.h"
#include "ehci.h"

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
#define USB_REQ_SET_IDLE 10u
#define USB_REQ_SET_PROTOCOL 11u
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
#define USB_MSC_RESET 0xFFu
#define USB_MSC_CBW_SIGNATURE 0x43425355u
#define USB_MSC_CSW_SIGNATURE 0x53425355u
#define USB_SCSI_INQUIRY 0x12u
#define USB_SCSI_READ_CAPACITY 0x25u
#define USB_SCSI_READ10 0x28u
#define USB_SCSI_WRITE10 0x2Au
#define USB_BULK_MAX_TRANSFER 2048u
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
    u8 host_type;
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
    u8 endpoint_in_attributes;
    u8 endpoint_out_attributes;
    u8 endpoint_in_interval;
    u8 endpoint_out_interval;
    u8 in_toggle;
    u8 bulk_in_toggle;
    u8 bulk_out_toggle;
    u8 msc_ready;
    u32 sector_count;
    u8 previous_keyboard_report[8];
    u8 previous_mouse_buttons;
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
static u32 last_usb_poll_tick;
static int usb_keyboard_input_seen;
static int usb_mouse_input_seen;
static u32 usb_storage_device_index;
static u32 usb_storage_sectors;
static u32 usb_msc_tag;
static int usb_storage_read_seen;
static int usb_storage_write_seen;

static int usb_msc_initialize(usb_device_info_t *device);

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
    last_usb_poll_tick = 0xFFFFFFFFu;
    usb_keyboard_input_seen = 0;
    usb_mouse_input_seen = 0;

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


struct usb_msc_cbw {
    u32 signature;
    u32 tag;
    u32 transfer_length;
    u8 flags;
    u8 lun;
    u8 command_length;
    u8 command[16];
} __attribute__((packed));

struct usb_msc_csw {
    u32 signature;
    u32 tag;
    u32 residue;
    u8 status;
} __attribute__((packed));

static int uhci_bulk_transfer(usb_device_info_t *device, u8 endpoint,
                              u8 *data, u32 length, int direction_in,
                              u32 *actual_length)
{
    struct uhci_schedule *schedule =
        (struct uhci_schedule *)schedule_dma.virtual_address;
    struct uhci_td *tds = (struct uhci_td *)((u8 *)schedule + UHCI_QH_SLOT_SIZE);
    u32 *frames = (u32 *)frame_list_dma.virtual_address;
    u8 *dma_bytes = (u8 *)transfer_dma.virtual_address;
    u32 max_packet;
    u32 packet_count;
    u32 offset = 0u;
    u32 index;
    u32 wait_count;
    u32 successful_tds = 0u;
    int pending = 1;
    u8 toggle;

    if (device == (usb_device_info_t *)0 || data == (u8 *)0 ||
        actual_length == (u32 *)0 || length == 0u ||
        length > USB_BULK_MAX_TRANSFER) return 0;
    max_packet = direction_in ? device->max_packet_in : device->max_packet_out;
    if (max_packet == 0u || max_packet > 64u) return 0;
    packet_count = (length + max_packet - 1u) / max_packet;
    if (packet_count == 0u || packet_count > UHCI_TD_COUNT) return 0;
    toggle = direction_in ? device->bulk_in_toggle : device->bulk_out_toggle;

    if (!direction_in) {
        for (index = 0u; index < length; ++index) dma_bytes[index] = data[index];
    } else {
        for (index = 0u; index < length; ++index) dma_bytes[index] = 0u;
    }

    schedule->queue_head.horizontal = UHCI_LINK_TERMINATE;
    schedule->queue_head.element = schedule_dma.physical_address +
                                   UHCI_QH_SLOT_SIZE;
    for (index = 0u; index < packet_count; ++index) {
        u32 chunk = length - offset;
        u32 status = 0x000007FFu | UHCI_TD_ACTIVE | UHCI_TD_RETRY_3;
        if (device->low_speed != 0u) status |= (1u << 26);
        if (direction_in) status |= (1u << 29);
        if (chunk > max_packet) chunk = max_packet;

        tds[index].link = index + 1u < packet_count ?
            schedule_dma.physical_address + UHCI_QH_SLOT_SIZE +
            (index + 1u) * (u32)sizeof(struct uhci_td) :
            UHCI_LINK_TERMINATE;
        tds[index].status = status;
        tds[index].token = uhci_td_token(direction_in ? USB_PID_IN : USB_PID_OUT,
                                         device->address,
                                         (u8)(endpoint & 0x0Fu),
                                         toggle, chunk);
        tds[index].buffer = transfer_dma.physical_address + offset;
        toggle ^= 1u;
        offset += chunk;
    }
    memory_barrier();
    for (index = 0u; index < 1024u; ++index) {
        frames[index] = schedule_dma.physical_address | UHCI_LINK_QH;
    }
    memory_barrier();

    for (wait_count = 0u; wait_count < 30u && pending; ++wait_count) {
        timer_wait_ticks(1u);
        pending = 0;
        for (index = 0u; index < packet_count; ++index) {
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
        serial_write("BRIGHTOS_USB_BULK_TIMEOUT\n");
        return 0;
    }

    *actual_length = 0u;
    for (index = 0u; index < packet_count; ++index) {
        u32 status = tds[index].status;
        u32 actual = status & 0x7FFu;
        if ((status & UHCI_TD_ERROR_MASK) != 0u) {
            serial_write_hex("BRIGHTOS_USB_BULK_TD_ERROR=", status);
            return 0;
        }
        if (actual != 0x7FFu) {
            actual += 1u;
            *actual_length += actual;
        } else {
            actual = 0u;
        }
        ++successful_tds;
        if (direction_in && actual < max_packet) break;
    }

    if (direction_in) {
        for (index = 0u; index < *actual_length; ++index) data[index] = dma_bytes[index];
        device->bulk_in_toggle ^= (u8)(successful_tds & 1u);
    } else {
        device->bulk_out_toggle ^= (u8)(successful_tds & 1u);
    }
    return *actual_length == length;
}

static int usb_bulk_transfer(usb_device_info_t *device, u8 endpoint,
                              u8 *data, u32 length, int direction_in,
                              u32 *actual)
{
    if (device->host_type == USB_HOST_EHCI) {
        u8 *toggle = direction_in ? &device->bulk_in_toggle :
                                    &device->bulk_out_toggle;
        u16 max_packet = direction_in ? device->max_packet_in :
                                        device->max_packet_out;
        return ehci_bulk_transfer(device->address, endpoint, max_packet,
                                  toggle, data, length, direction_in, actual);
    }
    return uhci_bulk_transfer(device, endpoint, data, length,
                              direction_in, actual);
}

static int usb_msc_control_request(usb_device_info_t *device,
                                   u8 request_type, u8 request,
                                   u16 value, u16 index)
{
    struct usb_setup_packet setup;
    u32 actual = 0u;
    setup.request_type = request_type;
    setup.request = request;
    setup.value = value;
    setup.index = index;
    setup.length = 0u;
    return usb_control_transfer(device->host_type, device->address,
                                 device->low_speed, device->max_packet0,
                                 &setup, (u8 *)0, &actual);
}

static int usb_msc_command(usb_device_info_t *device, const u8 *command,
                           u8 command_length, u8 *data, u32 data_length,
                           int direction_in)
{
    struct usb_msc_cbw cbw;
    struct usb_msc_csw csw;
    u32 actual = 0u;
    u32 index;

    if (command == (const u8 *)0 || command_length == 0u ||
        command_length > 16u) return 0;

    cbw.signature = USB_MSC_CBW_SIGNATURE;
    cbw.tag = ++usb_msc_tag;
    cbw.transfer_length = data_length;
    cbw.flags = direction_in ? 0x80u : 0u;
    cbw.lun = 0u;
    cbw.command_length = command_length;
    for (index = 0u; index < 16u; ++index) {
        cbw.command[index] = index < command_length ? command[index] : 0u;
    }

    if (!usb_bulk_transfer(device, device->endpoint_out,
                            (u8 *)&cbw, sizeof(cbw), 0, &actual) ||
        actual != sizeof(cbw)) return 0;

    if (data_length != 0u) {
        if (data == (u8 *)0 ||
            !usb_bulk_transfer(device,
                                direction_in ? device->endpoint_in :
                                               device->endpoint_out,
                                data, data_length, direction_in, &actual) ||
            actual != data_length) return 0;
    }

    actual = 0u;
    if (!uhci_bulk_transfer(device, device->endpoint_in,
                            (u8 *)&csw, sizeof(csw), 1, &actual) ||
        actual != sizeof(csw)) return 0;
    if (csw.signature != USB_MSC_CSW_SIGNATURE ||
        csw.tag != cbw.tag || csw.status != 0u) {
        serial_write("BRIGHTOS_USB_MSC_CSW_FAILED\n");
        return 0;
    }
    return 1;
}

static int usb_msc_initialize(usb_device_info_t *device)
{
    u8 inquiry_cdb[6] = { USB_SCSI_INQUIRY, 0u, 0u, 0u, 36u, 0u };
    u8 capacity_cdb[10] = { USB_SCSI_READ_CAPACITY, 0u, 0u, 0u, 0u,
                            0u, 0u, 0u, 0u, 0u };
    u8 inquiry[36];
    u8 capacity[8];
    u32 last_lba;
    u32 block_size;

    if (device == (usb_device_info_t *)0 ||
        device->endpoint_in == 0u || device->endpoint_out == 0u ||
        device->endpoint_in_attributes != 2u ||
        device->endpoint_out_attributes != 2u ||
        device->max_packet_in == 0u || device->max_packet_out == 0u) {
        return 0;
    }

    device->bulk_in_toggle = 0u;
    device->bulk_out_toggle = 0u;
    (void)usb_msc_control_request(device, 0x21u, USB_MSC_RESET,
                                  0u, device->interface_number);
    (void)usb_msc_control_request(device, 0x02u, 1u, 0u,
                                  device->endpoint_in);
    (void)usb_msc_control_request(device, 0x02u, 1u, 0u,
                                  device->endpoint_out);
    timer_wait_ticks(1u);

    if (!usb_msc_command(device, inquiry_cdb, sizeof(inquiry_cdb),
                         inquiry, sizeof(inquiry), 1)) {
        serial_write("BRIGHTOS_USB_MSC_INQUIRY_FAILED\n");
        return 0;
    }
    if (!usb_msc_command(device, capacity_cdb, sizeof(capacity_cdb),
                         capacity, sizeof(capacity), 1)) {
        serial_write("BRIGHTOS_USB_MSC_CAPACITY_FAILED\n");
        return 0;
    }

    last_lba = ((u32)capacity[0] << 24) |
               ((u32)capacity[1] << 16) |
               ((u32)capacity[2] << 8) | (u32)capacity[3];
    block_size = ((u32)capacity[4] << 24) |
                 ((u32)capacity[5] << 16) |
                 ((u32)capacity[6] << 8) | (u32)capacity[7];
    if (block_size != 512u || last_lba == 0xFFFFFFFFu) {
        serial_write_hex("BRIGHTOS_USB_MSC_UNSUPPORTED_BLOCK_SIZE=", block_size);
        return 0;
    }

    device->sector_count = last_lba + 1u;
    device->msc_ready = 1u;
    usb_storage_device_index = (u32)(device - devices);
    usb_storage_sectors = device->sector_count;
    serial_write_hex("BRIGHTOS_USB_MSC_SECTORS=", device->sector_count);
    serial_write("BRIGHTOS_USB_MASS_STORAGE_READY\n");
    return 1;
}

static int usb_control_transfer(u8 host_type, u8 address,
                                  u8 low_speed, u8 max_packet,
                                  struct usb_setup_packet *setup,
                                  u8 *data, u32 *actual)
{
    if (host_type == USB_HOST_EHCI) {
        return ehci_control_transfer(address, 0u, max_packet,
                                     (const u8 *)setup, data,
                                     setup->length, actual);
    }
    return uhci_control_transfer(address, low_speed, max_packet,
                                 setup, data, actual);
}

static int usb_get_descriptor(u8 address, u8 host_type,
                              u8 low_speed, u8 max_packet,
                              u8 descriptor_type, u8 descriptor_index,
                              u8 *buffer, u16 length, u32 *actual)
{
    struct usb_setup_packet setup;
    setup.request_type = 0x80u;
    setup.request = USB_REQ_GET_DESCRIPTOR;
    setup.value = (u16)(((u16)descriptor_type << 8) | descriptor_index);
    setup.index = 0u;
    setup.length = length;
    return usb_control_transfer(host_type, address, low_speed, max_packet,
                                 &setup, buffer, actual);
}

static int usb_set_address(u8 address, u8 new_address,
                           u8 host_type, u8 low_speed, u8 max_packet)
{
    struct usb_setup_packet setup;
    u32 actual = 0u;
    setup.request_type = 0x00u;
    setup.request = USB_REQ_SET_ADDRESS;
    setup.value = new_address;
    setup.index = 0u;
    setup.length = 0u;
    if (!usb_control_transfer(host_type, address, low_speed, max_packet,
                               &setup, (u8 *)0, &actual)) return 0;
    timer_wait_ticks(1u);
    return 1;
}

static int usb_set_configuration(u8 address, u8 configuration,
                                 u8 host_type, u8 low_speed, u8 max_packet)
{
    struct usb_setup_packet setup;
    u32 actual = 0u;
    setup.request_type = 0x00u;
    setup.request = USB_REQ_SET_CONFIGURATION;
    setup.value = configuration;
    setup.index = 0u;
    setup.length = 0u;
    return usb_control_transfer(host_type, address, low_speed, max_packet,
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
            if ((attributes & 3u) == 2u || (attributes & 3u) == 3u) {
                if ((endpoint_address & 0x80u) != 0u) {
                    device->endpoint_in = endpoint_address;
                    device->endpoint_in_attributes = (u8)(attributes & 3u);
                    device->endpoint_in_interval = configuration[offset + 6u];
                    device->max_packet_in = (u16)(max_packet & 0x07FFu);
                } else {
                    device->endpoint_out = endpoint_address;
                    device->endpoint_out_attributes = (u8)(attributes & 3u);
                    device->endpoint_out_interval = configuration[offset + 6u];
                    device->max_packet_out = (u16)(max_packet & 0x07FFu);
                }
            }
        }
        offset += descriptor_length;
    }
}

static int usb_enumerate_port(u32 port_index, u8 host_type)
{
    u8 device_descriptor[18];
    u8 configuration[USB_MAX_CONFIG_BYTES];
    u8 first_packet[8];
    u32 actual = 0u;
    u16 total_length;
    u8 low_speed = 0u;
    int port_low_speed = 0;
    u8 initial_packet = host_type == USB_HOST_EHCI ? 64u : 8u;
    u8 max_packet = initial_packet;
    u8 address;
    u8 configuration_value;
    usb_device_info_t *device;

    if (device_count >= USB_MAX_DEVICES) return 0;
    if (host_type == USB_HOST_EHCI) {
        if (!ehci_port_reset(port_index)) return 0;
    } else {
        if (!uhci_port_reset(port_index, &port_low_speed)) return 0;
        low_speed = (u8)(port_low_speed != 0);
    }

    if (!usb_get_descriptor(0u, host_type, low_speed, initial_packet,
                            USB_DESC_DEVICE, 0u, first_packet,
                            sizeof(first_packet), &actual) ||
        actual < 8u || first_packet[0] < 8u ||
        first_packet[1] != USB_DESC_DEVICE) {
        serial_write_hex("BRIGHTOS_USB_PORT_DESCRIPTOR_FAILED=", port_index + 1u);
        return 0;
    }

    max_packet = first_packet[7];
    if (host_type == USB_HOST_EHCI) {
        if (max_packet != 64u) {
            serial_write("BRIGHTOS_EHCI_BAD_EP0_PACKET_SIZE\n");
            return 0;
        }
    } else if (max_packet != 8u && max_packet != 16u &&
               max_packet != 32u && max_packet != 64u) {
        serial_write("BRIGHTOS_USB_BAD_EP0_PACKET_SIZE\n");
        return 0;
    }

    address = next_device_address++;
    if (address == 0u || address > 127u ||
        !usb_set_address(0u, address, host_type, low_speed, initial_packet)) {
        serial_write("BRIGHTOS_USB_SET_ADDRESS_FAILED\n");
        return 0;
    }

    actual = 0u;
    if (!usb_get_descriptor(address, host_type, low_speed, max_packet,
                            USB_DESC_DEVICE, 0u, device_descriptor,
                            sizeof(device_descriptor), &actual) ||
        actual < sizeof(device_descriptor)) {
        serial_write("BRIGHTOS_USB_DEVICE_DESCRIPTOR_FAILED\n");
        return 0;
    }

    actual = 0u;
    if (!usb_get_descriptor(address, host_type, low_speed, max_packet,
                            USB_DESC_CONFIGURATION, 0u, configuration,
                            9u, &actual) || actual < 9u) {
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
    if (!usb_get_descriptor(address, host_type, low_speed, max_packet,
                            USB_DESC_CONFIGURATION, 0u, configuration,
                            total_length, &actual) || actual < 9u) {
        serial_write("BRIGHTOS_USB_CONFIG_DESCRIPTOR_FAILED\n");
        return 0;
    }

    device = &devices[device_count];
    device->address = address;
    device->host_type = host_type;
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
                               host_type, low_speed, max_packet)) {
        serial_write("BRIGHTOS_USB_SET_CONFIGURATION_FAILED\n");
        return 0;
    }

    device->configuration = configuration_value;
    device->present = 1u;
    if (device->interface_class == USB_CLASS_HID &&
        device->interface_subclass == USB_HID_SUBCLASS_BOOT) {
        struct usb_setup_packet hid_setup;
        u32 hid_actual = 0u;
        hid_setup.request_type = 0x21u;
        hid_setup.request = USB_REQ_SET_PROTOCOL;
        hid_setup.value = 0u;
        hid_setup.index = device->interface_number;
        hid_setup.length = 0u;
        if (!usb_control_transfer(host_type, address, low_speed, max_packet,
                                  &hid_setup, (u8 *)0, &hid_actual)) {
            serial_write("BRIGHTOS_USB_HID_SET_PROTOCOL_UNAVAILABLE\n");
        }
        hid_setup.request = USB_REQ_SET_IDLE;
        hid_setup.value = 0u;
        (void)usb_control_transfer(host_type, address, low_speed, max_packet,
                                   &hid_setup, (u8 *)0, &hid_actual);
    }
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
        serial_write("BRIGHTOS_USB_MASS_STORAGE_DETECTED\n");
        if (usb_msc_initialize(device)) {
            ++storage_count;
        } else {
            serial_write("BRIGHTOS_USB_MASS_STORAGE_INIT_FAILED\n");
        }
    }
    serial_write("BRIGHTOS_USB_DEVICE_ENUMERATED\n");
    return 1;
}

static int uhci_interrupt_in(usb_device_info_t *device, u8 *report,
                             u32 requested_length, u32 *actual_length)
{
    struct uhci_schedule *schedule =
        (struct uhci_schedule *)schedule_dma.virtual_address;
    struct uhci_td *tds = (struct uhci_td *)((u8 *)schedule + UHCI_QH_SLOT_SIZE);
    u32 *frames = (u32 *)frame_list_dma.virtual_address;
    u32 index;
    u32 status;
    u32 actual;
    u32 low_speed_flag = device->low_speed != 0u ? (1u << 26) : 0u;

    if (device == (usb_device_info_t *)0 || report == (u8 *)0 ||
        actual_length == (u32 *)0 || requested_length == 0u ||
        requested_length > 64u || device->endpoint_in == 0u) return 0;

    schedule->queue_head.horizontal = UHCI_LINK_TERMINATE;
    schedule->queue_head.element = schedule_dma.physical_address +
                                   UHCI_QH_SLOT_SIZE;
    tds[0].link = UHCI_LINK_TERMINATE;
    tds[0].status = 0x000007FFu | UHCI_TD_ACTIVE | UHCI_TD_RETRY_3 |
                    low_speed_flag;
    tds[0].token = uhci_td_token(USB_PID_IN, device->address,
                                 (u8)(device->endpoint_in & 0x0Fu),
                                 device->in_toggle, requested_length);
    tds[0].buffer = transfer_dma.physical_address;
    memory_barrier();

    for (index = 0u; index < 1024u; ++index) {
        frames[index] = schedule_dma.physical_address | UHCI_LINK_QH;
    }
    memory_barrier();
    timer_wait_ticks(1u);

    status = tds[0].status;
    clear_frame_list();
    schedule->queue_head.element = UHCI_LINK_TERMINATE;
    memory_barrier();

    if ((status & UHCI_TD_ACTIVE) != 0u ||
        (status & UHCI_TD_ERROR_MASK) != 0u) return 0;

    actual = status & 0x7FFu;
    if (actual != 0x7FFu) actual += 1u;
    else actual = 0u;
    if (actual > requested_length) actual = requested_length;

    for (index = 0u; index < actual; ++index) {
        report[index] = ((u8 *)transfer_dma.virtual_address)[index];
    }
    *actual_length = actual;
    if (actual != 0u) device->in_toggle ^= 1u;
    return actual != 0u;
}

static int hid_key_scancode(u8 usage, u8 *scancode, u8 *extended)
{
    static const u8 letters[26] = {
        0x1Eu, 0x30u, 0x2Eu, 0x20u, 0x12u, 0x21u, 0x22u, 0x23u,
        0x17u, 0x24u, 0x25u, 0x26u, 0x32u, 0x31u, 0x18u, 0x19u,
        0x10u, 0x13u, 0x1Fu, 0x14u, 0x16u, 0x2Fu, 0x11u, 0x2Du,
        0x15u, 0x2Cu
    };
    static const u8 digits[10] = {
        0x02u, 0x03u, 0x04u, 0x05u, 0x06u,
        0x07u, 0x08u, 0x09u, 0x0Au, 0x0Bu
    };
    *extended = 0u;
    if (usage >= 4u && usage <= 29u) {
        *scancode = letters[usage - 4u];
        return 1;
    }
    if (usage >= 30u && usage <= 39u) {
        *scancode = digits[usage - 30u];
        return 1;
    }
    switch (usage) {
    case 40u: *scancode = 0x1Cu; return 1;
    case 41u: *scancode = 0x01u; return 1;
    case 42u: *scancode = 0x0Eu; return 1;
    case 43u: *scancode = 0x0Fu; return 1;
    case 44u: *scancode = 0x39u; return 1;
    case 45u: *scancode = 0x0Cu; return 1;
    case 46u: *scancode = 0x0Du; return 1;
    case 47u: *scancode = 0x1Au; return 1;
    case 48u: *scancode = 0x1Bu; return 1;
    case 49u: *scancode = 0x2Bu; return 1;
    case 51u: *scancode = 0x27u; return 1;
    case 52u: *scancode = 0x28u; return 1;
    case 53u: *scancode = 0x29u; return 1;
    case 54u: *scancode = 0x33u; return 1;
    case 55u: *scancode = 0x34u; return 1;
    case 56u: *scancode = 0x35u; return 1;
    case 57u: *scancode = 0x3Au; return 1;
    case 58u: *scancode = 0x3Bu; return 1;
    case 59u: *scancode = 0x3Cu; return 1;
    case 60u: *scancode = 0x3Du; return 1;
    case 61u: *scancode = 0x3Eu; return 1;
    case 62u: *scancode = 0x3Fu; return 1;
    case 63u: *scancode = 0x40u; return 1;
    case 64u: *scancode = 0x41u; return 1;
    case 65u: *scancode = 0x42u; return 1;
    case 66u: *scancode = 0x43u; return 1;
    case 67u: *scancode = 0x44u; return 1;
    case 68u: *scancode = 0x57u; return 1;
    case 69u: *scancode = 0x58u; return 1;
    case 73u: *scancode = 0x52u; *extended = 1u; return 1;
    case 74u: *scancode = 0x47u; *extended = 1u; return 1;
    case 75u: *scancode = 0x49u; *extended = 1u; return 1;
    case 76u: *scancode = 0x53u; *extended = 1u; return 1;
    case 77u: *scancode = 0x4Fu; *extended = 1u; return 1;
    case 78u: *scancode = 0x51u; *extended = 1u; return 1;
    case 79u: *scancode = 0x4Du; *extended = 1u; return 1;
    case 80u: *scancode = 0x4Bu; *extended = 1u; return 1;
    case 81u: *scancode = 0x50u; *extended = 1u; return 1;
    case 82u: *scancode = 0x48u; *extended = 1u; return 1;
    default: return 0;
    }
}

static void usb_keyboard_report(usb_device_info_t *device, const u8 *report)
{
    static const u8 modifier_codes[8] = {
        0x1Du, 0x2Au, 0x38u, 0x5Bu, 0x1Du, 0x36u, 0x38u, 0x5Cu
    };
    static const u8 modifier_extended[8] = {
        0u, 0u, 0u, 1u, 1u, 0u, 1u, 1u
    };
    u32 index;
    int changed = 0;

    for (index = 0u; index < 8u; ++index) {
        u8 mask = (u8)(1u << index);
        int was_down = (device->previous_keyboard_report[0] & mask) != 0u;
        int is_down = (report[0] & mask) != 0u;
        if (was_down != is_down) {
            u8 code = modifier_codes[index];
            if (modifier_extended[index] != 0u) keyboard_inject_scancode(0xE0u);
            keyboard_inject_scancode(is_down ? code : (u8)(code | 0x80u));
            changed = 1;
        }
    }

    for (index = 2u; index < 8u; ++index) {
        u8 old_usage = device->previous_keyboard_report[index];
        u32 current_index;
        int still_down = 0;
        u8 code;
        u8 extended;
        if (old_usage < 4u) continue;
        for (current_index = 2u; current_index < 8u; ++current_index) {
            if (report[current_index] == old_usage) still_down = 1;
        }
        if (!still_down && hid_key_scancode(old_usage, &code, &extended)) {
            if (extended != 0u) keyboard_inject_scancode(0xE0u);
            keyboard_inject_scancode((u8)(code | 0x80u));
            changed = 1;
        }
    }

    for (index = 2u; index < 8u; ++index) {
        u8 new_usage = report[index];
        u32 old_index;
        int was_down = 0;
        u8 code;
        u8 extended;
        if (new_usage < 4u) continue;
        for (old_index = 2u; old_index < 8u; ++old_index) {
            if (device->previous_keyboard_report[old_index] == new_usage)
                was_down = 1;
        }
        if (!was_down && hid_key_scancode(new_usage, &code, &extended)) {
            if (extended != 0u) keyboard_inject_scancode(0xE0u);
            keyboard_inject_scancode(code);
            changed = 1;
        }
    }

    for (index = 0u; index < 8u; ++index) {
        device->previous_keyboard_report[index] = report[index];
    }
    if (changed && !usb_keyboard_input_seen) {
        usb_keyboard_input_seen = 1;
        serial_write("BRIGHTOS_USB_KEYBOARD_INPUT_OK\n");
    }
}

static void usb_mouse_report(usb_device_info_t *device, const u8 *report,
                             u32 length)
{
    u8 buttons;
    int dx;
    int dy;
    if (length < 3u) return;
    buttons = (u8)(report[0] & 7u);
    dx = (int)(signed char)report[1];
    dy = -(int)(signed char)report[2];
    if (dx != 0 || dy != 0 || buttons != device->previous_mouse_buttons) {
        mouse_inject_event(dx, dy, buttons);
        device->previous_mouse_buttons = buttons;
        if (!usb_mouse_input_seen) {
            usb_mouse_input_seen = 1;
            serial_write("BRIGHTOS_USB_MOUSE_INPUT_OK\n");
        }
    }
}

static int usb_interrupt_in(usb_device_info_t *device, u8 *report,
                             u32 requested_length, u32 *actual_length)
{
    if (device->host_type == USB_HOST_EHCI) {
        return ehci_interrupt_in(device->address, device->endpoint_in,
                                 device->max_packet_in, &device->in_toggle,
                                 report, requested_length, actual_length);
    }
    return uhci_interrupt_in(device, report, requested_length, actual_length);
}

void usb_poll(void)
{
    u32 tick;
    u32 index;
    u8 report[64];

    if (!uhci_ready) return;
    tick = timer_ticks();
    if (tick == last_usb_poll_tick) return;
    last_usb_poll_tick = tick;

    for (index = 0u; index < device_count; ++index) {
        usb_device_info_t *device = &devices[index];
        u32 actual = 0u;
        u32 requested;
        if (device->present == 0u || device->interface_class != USB_CLASS_HID ||
            device->interface_subclass != USB_HID_SUBCLASS_BOOT ||
            device->endpoint_in_attributes != 3u ||
            device->max_packet_in == 0u) continue;

        requested = device->max_packet_in;
        if (requested > sizeof(report)) requested = sizeof(report);
        if (!usb_interrupt_in(device, report, requested, &actual)) continue;

        if (device->interface_protocol == USB_HID_PROTOCOL_KEYBOARD &&
            actual >= 8u) {
            int rollover = 0;
            u32 key_index;
            for (key_index = 2u; key_index < 8u; ++key_index) {
                if (report[key_index] >= 1u && report[key_index] <= 3u)
                    rollover = 1;
            }
            if (!rollover) usb_keyboard_report(device, report);
        } else if (device->interface_protocol == USB_HID_PROTOCOL_MOUSE &&
                   actual >= 3u) {
            usb_mouse_report(device, report, actual);
        }
    }
}

int usb_init(void)
{
    u32 port;
    u32 index;
    int host_ready = 0;

    uhci_ready = 0;
    device_count = 0u;
    keyboard_count = 0u;
    mouse_count = 0u;
    storage_count = 0u;
    next_device_address = 1u;
    last_usb_poll_tick = 0xFFFFFFFFu;
    usb_keyboard_input_seen = 0;
    usb_mouse_input_seen = 0;
    usb_storage_device_index = 0xFFFFFFFFu;
    usb_storage_sectors = 0u;
    usb_msc_tag = 0u;
    usb_storage_read_seen = 0;
    usb_storage_write_seen = 0;
    for (index = 0u; index < USB_MAX_DEVICES; ++index) {
        u8 *bytes = (u8 *)&devices[index];
        u32 byte_index;
        for (byte_index = 0u; byte_index < sizeof(devices[index]); ++byte_index)
            bytes[byte_index] = 0u;
    }

    if (ehci_init()) {
        host_ready = 1;
        for (port = 0u; port < ehci_port_count(); ++port) {
            (void)usb_enumerate_port(port, USB_HOST_EHCI);
        }
    }

    if (uhci_init()) {
        uhci_ready = 1;
        host_ready = 1;
        for (port = 0u; port < 2u; ++port) {
            (void)usb_enumerate_port(port, USB_HOST_UHCI);
        }
    }

    if (!host_ready) {
        serial_write("BRIGHTOS_USB_HOST_UNAVAILABLE\n");
        return 0;
    }

    serial_write_hex("BRIGHTOS_USB_DEVICE_COUNT=", device_count);
    serial_write_hex("BRIGHTOS_USB_KEYBOARD_COUNT=", keyboard_count);
    serial_write_hex("BRIGHTOS_USB_MOUSE_COUNT=", mouse_count);
    serial_write_hex("BRIGHTOS_USB_STORAGE_COUNT=", storage_count);
    if (storage_count != 0u && usb_storage_sectors != 0u) {
        if (blockdev_register_usb(usb_storage_sectors)) {
            serial_write("BRIGHTOS_USB_BLOCKDEV_REGISTERED\n");
        }
    }
    serial_write("BRIGHTOS_USB_ENUM_OK\n");
    return 1;
}

int usb_storage_read_sector(unsigned int lba, unsigned char *buffer)
{
    usb_device_info_t *device;
    u8 cdb[10] = { USB_SCSI_READ10, 0u, 0u, 0u, 0u,
                   0u, 0u, 0u, 1u, 0u };
    if (usb_storage_device_index >= device_count ||
        buffer == (unsigned char *)0 || lba >= usb_storage_sectors) return 0;
    device = &devices[usb_storage_device_index];
    cdb[2] = (u8)(lba >> 24);
    cdb[3] = (u8)(lba >> 16);
    cdb[4] = (u8)(lba >> 8);
    cdb[5] = (u8)lba;
    if (device->msc_ready == 0u ||
        !usb_msc_command(device, cdb, sizeof(cdb), buffer, 512u, 1)) return 0;
    if (!usb_storage_read_seen) {
        usb_storage_read_seen = 1;
        serial_write("BRIGHTOS_USB_STORAGE_READ_OK\n");
    }
    return 1;
}

int usb_storage_write_sector(unsigned int lba, const unsigned char *buffer)
{
    usb_device_info_t *device;
    u8 cdb[10] = { USB_SCSI_WRITE10, 0u, 0u, 0u, 0u,
                   0u, 0u, 0u, 1u, 0u };
    if (usb_storage_device_index >= device_count ||
        buffer == (const unsigned char *)0 || lba >= usb_storage_sectors) return 0;
    device = &devices[usb_storage_device_index];
    cdb[2] = (u8)(lba >> 24);
    cdb[3] = (u8)(lba >> 16);
    cdb[4] = (u8)(lba >> 8);
    cdb[5] = (u8)lba;
    if (device->msc_ready == 0u ||
        !usb_msc_command(device, cdb, sizeof(cdb),
                         (u8 *)buffer, 512u, 0)) return 0;
    if (!usb_storage_write_seen) {
        usb_storage_write_seen = 1;
        serial_write("BRIGHTOS_USB_STORAGE_WRITE_OK\n");
    }
    return 1;
}

unsigned int usb_storage_sector_count(void)
{
    return usb_storage_sectors;
}

int usb_controller_available(void)
{
    return uhci_ready || ehci_is_ready();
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
