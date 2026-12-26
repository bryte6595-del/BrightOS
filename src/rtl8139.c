/*
 * RTL8139 10/100 Ethernet driver, polling mode.
 * Uses the PCI I/O BAR and 32-bit DMA buffers in the identity-mapped kernel.
 */
#include "rtl8139.h"
#include "dma.h"
#include "pci.h"
#include "serial.h"

typedef unsigned short u16;
typedef unsigned int u32;

#define RTL_VENDOR 0x10ECu
#define RTL_DEVICE 0x8139u
#define RX_RING_SIZE 8192u
#define RX_BUFFER_SIZE (RX_RING_SIZE + 16u + 1536u)
#define TX_BUFFER_SIZE 1536u
#define TX_COUNT 4u

static u32 io_base;
static u32 rx_offset;
static u32 tx_index;
static int tx_busy[TX_COUNT];
static int ready;
static rtl_u8 mac[6];
static dma_buffer_t rx_dma;
static dma_buffer_t tx_dma;
static rtl_u8 *rx_ring;
static rtl_u8 *tx_buffers;

static void out8(u16 port, rtl_u8 value)
{
    __asm__ volatile ("outb %0, %1" : : "a"(value), "Nd"(port));
}
static void out16(u16 port, u16 value)
{
    __asm__ volatile ("outw %0, %1" : : "a"(value), "Nd"(port));
}
static void out32(u16 port, u32 value)
{
    __asm__ volatile ("outl %0, %1" : : "a"(value), "Nd"(port));
}
static rtl_u8 in8(u16 port)
{
    rtl_u8 value;
    __asm__ volatile ("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}
static u32 in32(u16 port)
{
    u32 value;
    __asm__ volatile ("inl %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static u16 rx_read16(u32 offset)
{
    return (u16)((u16)rx_ring[offset & (RX_RING_SIZE - 1u)] |
        ((u16)rx_ring[(offset + 1u) & (RX_RING_SIZE - 1u)] << 8));
}

static void rx_copy(rtl_u8 *destination, u32 offset, u32 length)
{
    u32 i;
    for (i = 0u; i < length; ++i) {
        destination[i] = rx_ring[(offset + i) & (RX_RING_SIZE - 1u)];
    }
}

int rtl8139_init(void)
{
    pci_device_t device;
    pci_bar_t io_bar;
    u32 guard;
    u32 bar;
    u32 i;

    ready = 0;
    rx_ring = (rtl_u8 *)0;
    tx_buffers = (rtl_u8 *)0;
    if (!pci_find_device(RTL_VENDOR, RTL_DEVICE, 0u, &device)) {
        return 0;
    }

    if (!pci_get_bar(&device, 0u, &io_bar) || !io_bar.is_io ||
        io_bar.size < 0x54u || io_bar.base > 0xFF00u) {
        serial_write("RTL8139: BAR0 is missing or too small for I/O registers.\\n");
        return 0;
    }
    bar = (u32)io_bar.base;
    if ((bar & 3u) != 0u) {
        serial_write("RTL8139: BAR0 is not an I/O region; unsupported mapping.\n");
        return 0;
    }
    io_base = bar;
    if (io_base == 0u || io_base > 0xFF00u) return 0;
    if (!pci_enable_device(&device, 1, 0, 1)) {
        serial_write("RTL8139: could not enable PCI I/O and bus mastering.\n");
        return 0;
    }

    out8((u16)(io_base + 0x52u), 0u);
    out8((u16)(io_base + 0x37u), 0x10u);
    guard = 1000000u;
    while ((in8((u16)(io_base + 0x37u)) & 0x10u) != 0u && guard != 0u) {
        --guard;
    }
    if (guard == 0u) {
        serial_write("RTL8139: reset timed out.\n");
        return 0;
    }

    for (i = 0u; i < 6u; ++i) {
        mac[i] = in8((u16)(io_base + i));
    }

    rx_dma.virtual_address = (void *)0;
    rx_dma.physical_address = 0u;
    rx_dma.size = 0u;
    rx_dma.frame_count = 0u;
    tx_dma.virtual_address = (void *)0;
    tx_dma.physical_address = 0u;
    tx_dma.size = 0u;
    tx_dma.frame_count = 0u;
    if (!dma_alloc(&rx_dma, RX_BUFFER_SIZE, 256u, 32u)) {
        serial_write("RTL8139: cannot allocate receive DMA ring.\n");
        return 0;
    }
    if (!dma_alloc(&tx_dma, TX_COUNT * TX_BUFFER_SIZE, 256u, 32u)) {
        dma_free(&rx_dma);
        serial_write("RTL8139: cannot allocate transmit DMA buffers.\n");
        return 0;
    }
    rx_ring = (rtl_u8 *)rx_dma.virtual_address;
    tx_buffers = (rtl_u8 *)tx_dma.virtual_address;
    rx_offset = 0u;
    tx_index = 0u;
    for (i = 0u; i < TX_COUNT; ++i) tx_busy[i] = 0;

    out32((u16)(io_base + 0x30u), rx_dma.physical_address);
    out32((u16)(io_base + 0x40u), 0x03000700u);
    out32((u16)(io_base + 0x44u), 0x0000008Fu);
    out16((u16)(io_base + 0x3Cu), 0u);
    out16((u16)(io_base + 0x3Eu), 0xFFFFu);
    out16((u16)(io_base + 0x38u), 0xFFF0u);
    out8((u16)(io_base + 0x37u), 0x0Cu);
    guard = 100000u;
    while ((in8((u16)(io_base + 0x37u)) & 0x0Cu) != 0x0Cu &&
           guard != 0u) --guard;
    if (guard == 0u) {
        serial_write("RTL8139: receiver/transmitter enable timed out.\n");
        return 0;
    }

    ready = 1;
    serial_write("BRIGHTOS_RTL8139_READY\n");
    serial_write_hex("RTL8139_IO_BASE=", io_base);
    serial_write_hex("RTL8139_MAC_LOW=", (u32)mac[0] |
        ((u32)mac[1] << 8) | ((u32)mac[2] << 16) | ((u32)mac[3] << 24));
    return 1;
}

int rtl8139_is_ready(void)
{
    return ready;
}

int rtl8139_send(const rtl_u8 *frame, rtl_u32 length)
{
    u32 slot;
    u32 i;
    u32 guard;
    u32 status;
    u32 wire_length;
    rtl_u8 *buffer;

    if (!ready || frame == (const rtl_u8 *)0 ||
        length < 14u || length > 1514u) return 0;
    slot = tx_index;
    buffer = tx_buffers + slot * TX_BUFFER_SIZE;
    guard = 1000000u;
    while (tx_busy[slot]) {
        status = in32((u16)(io_base + 0x10u + slot * 4u));
        if ((status & 0xC000u) != 0u) {
            tx_busy[slot] = 0;
            break;
        }
        if (--guard == 0u) return 0;
    }

    for (i = 0u; i < length; ++i) buffer[i] = frame[i];
    wire_length = length < 60u ? 60u : length;
    for (i = length; i < wire_length; ++i) buffer[i] = 0u;

    __asm__ volatile ("" : : : "memory");
    out32((u16)(io_base + 0x20u + slot * 4u),
          tx_dma.physical_address + slot * TX_BUFFER_SIZE);
    out32((u16)(io_base + 0x10u + slot * 4u), wire_length);
    tx_busy[slot] = 1;
    __asm__ volatile ("" : : : "memory");

    guard = 1000000u;
    do {
        status = in32((u16)(io_base + 0x10u + slot * 4u));
        if ((status & 0xC000u) != 0u) break;
        --guard;
    } while (guard != 0u);
    if (guard == 0u || (status & 0x4000u) != 0u ||
        (status & 0x8000u) == 0u) return 0;
    tx_busy[slot] = 0;
    tx_index = (slot + 1u) % TX_COUNT;
    return 1;
}

int rtl8139_receive(rtl_u8 *frame, rtl_u32 capacity, rtl_u32 *length)
{
    rtl_u8 command;
    u16 packet_status;
    u16 packet_size;
    u32 frame_length;

    if (length != (rtl_u32 *)0) *length = 0u;
    if (!ready || frame == (rtl_u8 *)0 || length == (rtl_u32 *)0) return 0;

    command = in8((u16)(io_base + 0x37u));
    if ((command & 1u) != 0u) return 0;

    packet_status = rx_read16(rx_offset);
    packet_size = rx_read16(rx_offset + 2u);
    if ((packet_status & 1u) == 0u || packet_size < 4u ||
        packet_size > 1522u) {
        ready = 0;
        serial_write("RTL8139: invalid receive descriptor; device stopped.\n");
        return -1;
    }

    frame_length = (u32)packet_size - 4u;
    if (frame_length > capacity) {
        rx_offset = (rx_offset + 4u + (u32)packet_size + 3u) & ~3u;
        rx_offset &= RX_RING_SIZE - 1u;
        out16((u16)(io_base + 0x38u), (u16)(rx_offset - 16u));
        return -1;
    }

    rx_copy(frame, (rx_offset + 4u) & (RX_RING_SIZE - 1u), frame_length);
    rx_offset = (rx_offset + 4u + (u32)packet_size + 3u) & ~3u;
    rx_offset &= RX_RING_SIZE - 1u;
    out16((u16)(io_base + 0x38u), (u16)(rx_offset - 16u));
    *length = frame_length;
    return 1;
}

const rtl_u8 *rtl8139_mac_address(void)
{
    return ready ? mac : (const rtl_u8 *)0;
}
