/*
 * BrightOS UHCI host-controller bring-up.
 *
 * This layer initializes legacy UHCI controllers and gives each controller
 * a valid, empty frame list. It intentionally does not claim that devices
 * have been enumerated or that HID/storage transfers work yet.
 */
#include "usb_uhci.h"
#include "pci.h"
#include "serial.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

#define UHCI_MAX_CONTROLLERS 4u
#define UHCI_REG_COMMAND 0x00u
#define UHCI_REG_STATUS 0x02u
#define UHCI_REG_INTERRUPT 0x04u
#define UHCI_REG_FRAME_NUMBER 0x06u
#define UHCI_REG_FRAME_BASE 0x08u
#define UHCI_REG_SOF 0x0Cu
#define UHCI_REG_PORT1 0x10u
#define UHCI_REG_PORT2 0x12u

#define UHCI_CMD_RUN 0x0001u
#define UHCI_CMD_HOST_RESET 0x0002u
#define UHCI_CMD_CONFIGURED 0x0040u
#define UHCI_CMD_MAX_PACKET_64 0x0080u
#define UHCI_STATUS_HALTED 0x0020u
#define UHCI_PORT_CONNECTED 0x0001u
#define UHCI_PORT_CONNECT_CHANGE 0x0002u
#define UHCI_PORT_ENABLED 0x0004u
#define UHCI_PORT_ENABLE_CHANGE 0x0008u
#define UHCI_PCI_COMMAND_IO 0x0001u
#define UHCI_PCI_COMMAND_BUS_MASTER 0x0004u
#define UHCI_WAIT_LIMIT 1000000u

struct uhci_controller {
    u16 io_base;
    u8 bus;
    u8 device;
    u8 function;
    u16 port_status[2];
    u32 running;
};

static struct uhci_controller controllers[UHCI_MAX_CONTROLLERS];
static u32 controller_count;
static u32 connected_ports;

/* UHCI requires a 4 KiB-aligned frame list with 1024 physical pointers. */
static u32 frame_lists[UHCI_MAX_CONTROLLERS][1024]
    __attribute__((aligned(4096)));

static void outw(u16 port, u16 value)
{
    __asm__ volatile ("outw %0, %1" : : "a"(value), "Nd"(port));
}

static u16 inw(u16 port)
{
    u16 value;
    __asm__ volatile ("inw %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static void outb(u16 port, u8 value)
{
    __asm__ volatile ("outb %0, %1" : : "a"(value), "Nd"(port));
}

static u8 inb(u16 port)
{
    u8 value;
    __asm__ volatile ("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static void io_delay(void)
{
    (void)inb(0x80u);
    (void)inb(0x80u);
    (void)inb(0x80u);
    (void)inb(0x80u);
}

static int wait_halted(u16 base)
{
    u32 count;
    for (count = 0u; count < UHCI_WAIT_LIMIT; ++count) {
        if ((inw((u16)(base + UHCI_REG_STATUS)) & UHCI_STATUS_HALTED) != 0u) {
            return 1;
        }
    }
    return 0;
}

static int wait_running(u16 base)
{
    u32 count;
    for (count = 0u; count < UHCI_WAIT_LIMIT; ++count) {
        if ((inw((u16)(base + UHCI_REG_STATUS)) & UHCI_STATUS_HALTED) == 0u) {
            return 1;
        }
    }
    return 0;
}

static int initialize_controller(const pci_usb_controller_info_t *pci,
                                 u32 slot)
{
    struct uhci_controller *controller = &controllers[slot];
    u32 bar;
    u32 command;
    u16 base;
    u16 status;
    u32 index;

    if (pci->programming_interface != 0x00u) {
        return 0;
    }

    bar = pci->bar4;
    if (bar == 0u || bar == 0xFFFFFFFFu || (bar & 1u) == 0u) {
        serial_write("BRIGHTOS_UHCI_UNSUPPORTED_BAR\n");
        return 0;
    }

    base = (u16)(bar & 0xFFFCu);
    if (base == 0u || base > 0xFFF0u) {
        return 0;
    }

    command = pci_config_read32(pci->bus, pci->device, pci->function, 0x04u);
    command |= UHCI_PCI_COMMAND_IO | UHCI_PCI_COMMAND_BUS_MASTER;
    pci_config_write32(pci->bus, pci->device, pci->function, 0x04u, command);

    controller->io_base = base;
    controller->bus = pci->bus;
    controller->device = pci->device;
    controller->function = pci->function;
    controller->running = 0u;

    /* Stop schedules and mask controller interrupts before resetting. */
    outw((u16)(base + UHCI_REG_INTERRUPT), 0u);
    outw((u16)(base + UHCI_REG_COMMAND), 0u);
    if (!wait_halted(base)) {
        serial_write("BRIGHTOS_UHCI_STOP_TIMEOUT\n");
        return 0;
    }

    outw((u16)(base + UHCI_REG_COMMAND), UHCI_CMD_HOST_RESET);
    for (index = 0u; index < UHCI_WAIT_LIMIT; ++index) {
        if ((inw((u16)(base + UHCI_REG_COMMAND)) &
             UHCI_CMD_HOST_RESET) == 0u) {
            break;
        }
    }
    if (index == UHCI_WAIT_LIMIT) {
        serial_write("BRIGHTOS_UHCI_RESET_TIMEOUT\n");
        return 0;
    }

    status = inw((u16)(base + UHCI_REG_STATUS));
    outw((u16)(base + UHCI_REG_STATUS), status);
    outw((u16)(base + UHCI_REG_FRAME_NUMBER), 0u);
    for (index = 0u; index < 1024u; ++index) {
        frame_lists[slot][index] = 0x00000001u; /* Terminate schedule. */
    }
    outw((u16)(base + UHCI_REG_SOF), 0x40u);
    /* A 32-bit physical frame-list address; kernel memory is identity mapped. */
    {
        u32 frame_address = (u32)&frame_lists[slot][0];
        __asm__ volatile ("outl %0, %1" : :
                          "a"(frame_address), "Nd"((u16)(base + UHCI_REG_FRAME_BASE)));
    }
    outw((u16)(base + UHCI_REG_INTERRUPT), 0u);
    outw((u16)(base + UHCI_REG_COMMAND),
         UHCI_CMD_CONFIGURED | UHCI_CMD_MAX_PACKET_64);
    outb((u16)(base + 0x40u), 1u); /* CONFIGFLAG: route ports to UHCI. */
    io_delay();

    outw((u16)(base + UHCI_REG_COMMAND),
         UHCI_CMD_RUN | UHCI_CMD_CONFIGURED | UHCI_CMD_MAX_PACKET_64);
    if (!wait_running(base)) {
        outw((u16)(base + UHCI_REG_COMMAND), 0u);
        serial_write("BRIGHTOS_UHCI_START_TIMEOUT\n");
        return 0;
    }

    controller->port_status[0] = inw((u16)(base + UHCI_REG_PORT1));
    controller->port_status[1] = inw((u16)(base + UHCI_REG_PORT2));
    if ((controller->port_status[0] & UHCI_PORT_CONNECTED) != 0u) {
        ++connected_ports;
    }
    if ((controller->port_status[1] & UHCI_PORT_CONNECTED) != 0u) {
        ++connected_ports;
    }
    controller->running = 1u;
    serial_write("BRIGHTOS_UHCI_INITIALIZED ");
    serial_write_hex("BDF=", ((u32)pci->bus << 16) |
                              ((u32)pci->device << 8) | pci->function);
    serial_write_hex(" IO=", base);
    serial_write("\n");
    return 1;
}

int usb_uhci_init(void)
{
    pci_u32 index;
    pci_usb_controller_info_t info;

    controller_count = 0u;
    connected_ports = 0u;

    for (index = 0u; index < pci_usb_controller_count(); ++index) {
        if (controller_count >= UHCI_MAX_CONTROLLERS) {
            break;
        }
        if (!pci_usb_controller_get(index, &info)) {
            continue;
        }
        if (initialize_controller(&info, controller_count)) {
            ++controller_count;
        }
    }

    serial_write_dec("BRIGHTOS_UHCI_RUNNING_COUNT=", controller_count);
    return controller_count != 0u;
}

usb_u32 usb_uhci_controller_count(void)
{
    return controller_count;
}

usb_u32 usb_uhci_connected_port_count(void)
{
    return connected_ports;
}

int usb_uhci_is_running(void)
{
    u32 index;
    if (controller_count == 0u) {
        return 0;
    }
    for (index = 0u; index < controller_count; ++index) {
        if (controllers[index].running == 0u) {
            return 0;
        }
    }
    return 1;
}
