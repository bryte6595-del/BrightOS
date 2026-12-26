/*
 * Intel 82540EM / QEMU e1000 polling-mode Ethernet driver.
 * Uses 32-bit MMIO and descriptor/buffer memory from the DMA allocator.
 */
#include "e1000.h"
#include "dma.h"
#include "pci.h"
#include "paging.h"
#include "serial.h"

typedef unsigned short u16;
typedef unsigned int u32;

#define E1000_VENDOR 0x8086u
#define E1000_DEVICE 0x100Eu
#define RX_COUNT 8u
#define TX_COUNT 8u
#define RX_BUFFER_SIZE 2048u
#define TX_BUFFER_SIZE 2048u

#define REG_CTRL 0x0000u
#define REG_STATUS 0x0008u
#define REG_RCTL 0x0100u
#define REG_TCTL 0x0400u
#define REG_TIPG 0x0410u
#define REG_RDBAL 0x2800u
#define REG_RDBAH 0x2804u
#define REG_RDLEN 0x2808u
#define REG_RDH 0x2810u
#define REG_RDT 0x2818u
#define REG_TDBAL 0x3800u
#define REG_TDBAH 0x3804u
#define REG_TDLEN 0x3808u
#define REG_TDH 0x3810u
#define REG_TDT 0x3818u
#define REG_RAL 0x5400u
#define REG_RAH 0x5404u

struct e1000_rx_desc {
    u32 address_low;
    u32 address_high;
    u16 length;
    u16 checksum;
    e1000_u8 status;
    e1000_u8 errors;
    u16 special;
} __attribute__((packed));

struct e1000_tx_desc {
    u32 address_low;
    u32 address_high;
    u16 length;
    e1000_u8 checksum_offset;
    e1000_u8 command;
    e1000_u8 status;
    e1000_u8 checksum_start;
    u16 special;
} __attribute__((packed));

static u32 mmio_base;
static volatile struct e1000_rx_desc *rx_desc;
static volatile struct e1000_tx_desc *tx_desc;
static dma_buffer_t rx_ring_dma;
static dma_buffer_t tx_ring_dma;
static dma_buffer_t rx_buffers_dma;
static dma_buffer_t tx_buffers_dma;
static u32 rx_index;
static u32 tx_index;
static int ready;
static e1000_u8 mac[6];

static volatile u32 *reg32(u32 offset)
{
    return (volatile u32 *)(mmio_base + offset);
}

static u32 read_reg(u32 offset)
{
    return *reg32(offset);
}

static void write_reg(u32 offset, u32 value)
{
    *reg32(offset) = value;
    (void)*reg32(REG_STATUS);
}

static void dma_clear(dma_buffer_t *buffer)
{
    buffer->virtual_address = (void *)0;
    buffer->physical_address = 0u;
    buffer->size = 0u;
    buffer->frame_count = 0u;
}

static void release_dma(void)
{
    dma_free(&tx_buffers_dma);
    dma_free(&rx_buffers_dma);
    dma_free(&tx_ring_dma);
    dma_free(&rx_ring_dma);
    rx_desc = (volatile struct e1000_rx_desc *)0;
    tx_desc = (volatile struct e1000_tx_desc *)0;
}

int e1000_init(void)
{
    pci_device_t device;
    pci_bar_t mmio;
    u32 bar;
    u32 guard;
    u32 i;
    u32 low;
    u32 high;
    u32 mapped_physical;
    u32 mapped_flags;

    ready = 0;
    if (!pci_find_device(E1000_VENDOR, E1000_DEVICE, 0u, &device)) return 0;
    if (!pci_get_bar(&device, 0u, &mmio) || mmio.is_io ||
        mmio.size < 0x5408u || mmio.size > 0xFFFFFFFFull ||
        mmio.base > 0xFFFFA000u ||
        mmio.base + mmio.size > 0x100000000ull) {
        serial_write("E1000: BAR0 is missing or too small for MMIO registers.\n");
        return 0;
    }
    bar = (u32)mmio.base;
    if ((bar & 15u) != 0u || mmio.is_64) {
        serial_write("E1000: BAR0 is not a 32-bit MMIO region.\n");
        return 0;
    }
    mmio_base = bar;
    if (mmio_base < 0x10000000u ||
        mmio_base > 0xFFFFA000u) return 0;
    if (!pci_enable_device(&device, 0, 1, 1)) {
        serial_write("E1000: could not enable PCI memory and bus mastering.\n");
        return 0;
    }

    if (!paging_map_mmio(mmio_base, (u32)mmio.size) ||
        !paging_query(mmio_base, &mapped_physical, &mapped_flags) ||
        mapped_physical != mmio_base ||
        (mapped_flags & (PAGING_FLAG_WRITE_THROUGH |
                         PAGING_FLAG_CACHE_DISABLE)) !=
            (PAGING_FLAG_WRITE_THROUGH | PAGING_FLAG_CACHE_DISABLE) ||
        (mapped_flags & PAGING_FLAG_USER) != 0u) {
        serial_write("E1000: uncached MMIO mapping verification failed.\n");
        return 0;
    }
    serial_write("BRIGHTOS_E1000_MMIO_UNCACHED_OK\n");

    write_reg(REG_CTRL, read_reg(REG_CTRL) | (1u << 26));
    guard = 1000000u;
    while ((read_reg(REG_CTRL) & (1u << 26)) != 0u && guard != 0u) --guard;
    if (guard == 0u) {
        serial_write("E1000: reset timed out.\n");
        return 0;
    }

    write_reg(REG_CTRL, read_reg(REG_CTRL) | (1u << 6));

    dma_clear(&rx_ring_dma);
    dma_clear(&tx_ring_dma);
    dma_clear(&rx_buffers_dma);
    dma_clear(&tx_buffers_dma);
    if (!dma_alloc(&rx_ring_dma, RX_COUNT * 16u, 16u, 32u) ||
        !dma_alloc(&tx_ring_dma, TX_COUNT * 16u, 16u, 32u) ||
        !dma_alloc(&rx_buffers_dma, RX_COUNT * RX_BUFFER_SIZE, 16u, 32u) ||
        !dma_alloc(&tx_buffers_dma, TX_COUNT * TX_BUFFER_SIZE, 16u, 32u)) {
        release_dma();
        serial_write("E1000: DMA allocation failed.\n");
        return 0;
    }

    rx_desc = (volatile struct e1000_rx_desc *)rx_ring_dma.virtual_address;
    tx_desc = (volatile struct e1000_tx_desc *)tx_ring_dma.virtual_address;
    for (i = 0u; i < RX_COUNT; ++i) {
        rx_desc[i].address_low =
            rx_buffers_dma.physical_address + i * RX_BUFFER_SIZE;
        rx_desc[i].address_high = 0u;
        rx_desc[i].status = 0u;
        rx_desc[i].errors = 0u;
    }
    for (i = 0u; i < TX_COUNT; ++i) {
        tx_desc[i].address_low =
            tx_buffers_dma.physical_address + i * TX_BUFFER_SIZE;
        tx_desc[i].address_high = 0u;
        tx_desc[i].status = 1u;
        tx_desc[i].command = 0u;
    }

    low = read_reg(REG_RAL);
    high = read_reg(REG_RAH);
    mac[0] = (e1000_u8)low;
    mac[1] = (e1000_u8)(low >> 8);
    mac[2] = (e1000_u8)(low >> 16);
    mac[3] = (e1000_u8)(low >> 24);
    mac[4] = (e1000_u8)high;
    mac[5] = (e1000_u8)(high >> 8);
    if ((high & (1u << 31)) == 0u) {
        serial_write("E1000: receive address is not valid.\n");
        release_dma();
        return 0;
    }

    write_reg(REG_RDBAL, rx_ring_dma.physical_address);
    write_reg(REG_RDBAH, 0u);
    write_reg(REG_RDLEN, RX_COUNT * 16u);
    write_reg(REG_RDH, 0u);
    write_reg(REG_RDT, RX_COUNT - 1u);
    write_reg(REG_TDBAL, tx_ring_dma.physical_address);
    write_reg(REG_TDBAH, 0u);
    write_reg(REG_TDLEN, TX_COUNT * 16u);
    write_reg(REG_TDH, 0u);
    write_reg(REG_TDT, 0u);
    write_reg(REG_TIPG, 0x0060200Au);
    write_reg(REG_TCTL, 0x0004010Au);
    write_reg(REG_RCTL, 0x04008002u);

    rx_index = 0u;
    tx_index = 0u;
    __asm__ volatile ("" : : : "memory");
    ready = 1;
    serial_write("BRIGHTOS_E1000_READY\n");
    serial_write_hex("E1000_MMIO_BASE=", mmio_base);
    serial_write_hex("E1000_MAC_LOW=", low);
    return 1;
}

int e1000_is_ready(void)
{
    return ready;
}

int e1000_send(const e1000_u8 *frame, e1000_u32 length)
{
    u32 slot;
    u32 next;
    u32 guard;
    u32 i;
    e1000_u8 *buffer;

    if (!ready || frame == (const e1000_u8 *)0 ||
        length < 14u || length > 1514u) return 0;
    slot = tx_index;
    guard = 1000000u;
    while ((tx_desc[slot].status & 1u) == 0u && guard != 0u) --guard;
    if (guard == 0u) return 0;

    buffer = (e1000_u8 *)tx_buffers_dma.virtual_address +
             slot * TX_BUFFER_SIZE;
    for (i = 0u; i < length; ++i) buffer[i] = frame[i];
    tx_desc[slot].address_low =
        tx_buffers_dma.physical_address + slot * TX_BUFFER_SIZE;
    tx_desc[slot].address_high = 0u;
    tx_desc[slot].length = (u16)length;
    tx_desc[slot].checksum_offset = 0u;
    tx_desc[slot].checksum_start = 0u;
    tx_desc[slot].special = 0u;
    tx_desc[slot].status = 0u;
    tx_desc[slot].command = 0x0Bu;
    __asm__ volatile ("" : : : "memory");
    next = (slot + 1u) % TX_COUNT;
    write_reg(REG_TDT, next);
    guard = 1000000u;
    while ((tx_desc[slot].status & 1u) == 0u && guard != 0u) --guard;
    if (guard == 0u) return 0;
    tx_index = next;
    return 1;
}

int e1000_receive(e1000_u8 *frame, e1000_u32 capacity, e1000_u32 *length)
{
    volatile struct e1000_rx_desc *descriptor;
    e1000_u8 *buffer;
    u32 frame_length;
    u32 i;

    if (length != (e1000_u32 *)0) *length = 0u;
    if (!ready || frame == (e1000_u8 *)0 ||
        length == (e1000_u32 *)0) return 0;
    descriptor = &rx_desc[rx_index];
    __asm__ volatile ("" : : : "memory");
    if ((descriptor->status & 1u) == 0u) return 0;

    frame_length = descriptor->length;
    if (descriptor->errors != 0u || frame_length < 14u ||
        frame_length > RX_BUFFER_SIZE || frame_length > capacity) {
        descriptor->status = 0u;
        write_reg(REG_RDT, rx_index);
        rx_index = (rx_index + 1u) % RX_COUNT;
        return -1;
    }

    buffer = (e1000_u8 *)rx_buffers_dma.virtual_address +
             rx_index * RX_BUFFER_SIZE;
    for (i = 0u; i < frame_length; ++i) frame[i] = buffer[i];
    descriptor->status = 0u;
    __asm__ volatile ("" : : : "memory");
    write_reg(REG_RDT, rx_index);
    rx_index = (rx_index + 1u) % RX_COUNT;
    *length = frame_length;
    return 1;
}

const e1000_u8 *e1000_mac_address(void)
{
    return ready ? mac : (const e1000_u8 *)0;
}
