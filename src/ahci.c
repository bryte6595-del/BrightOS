/*
 * BrightOS AHCI SATA controller driver.
 *
 * Initializes an AHCI HBA, discovers an attached SATA disk, issues IDENTIFY
 * DEVICE and provides bounded, read-only LBA48 sector reads. All command
 * structures and data buffers use contiguous 32-bit DMA memory.
 */
#include "ahci.h"
#include "dma.h"
#include "pci.h"
#include "paging.h"
#include "serial.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;

#define AHCI_CLASS 0x01u
#define AHCI_SUBCLASS 0x06u
#define AHCI_PROGIF 0x01u
#define AHCI_PCI_BAR 5u

#define HBA_CAP 0x00u
#define HBA_GHC 0x04u
#define HBA_IS  0x08u
#define HBA_PI  0x0Cu
#define HBA_VS  0x10u
#define HBA_GHC_AE 0x80000000u

#define PORT_BASE 0x100u
#define PORT_STRIDE 0x80u
#define PX_CLB 0x00u
#define PX_CLBU 0x04u
#define PX_FB 0x08u
#define PX_FBU 0x0Cu
#define PX_IS 0x10u
#define PX_IE 0x14u
#define PX_CMD 0x18u
#define PX_TFD 0x20u
#define PX_SIG 0x24u
#define PX_SSTS 0x28u
#define PX_SERR 0x30u
#define PX_CI 0x38u
#define PX_CMD_ST 0x0001u
#define PX_CMD_FRE 0x0010u
#define PX_CMD_FR 0x4000u
#define PX_CMD_CR 0x8000u
#define PX_IS_TFES 0x40000000u
#define SATA_SIGNATURE 0x00000101u
#define AHCI_WAIT_LIMIT 10000000u
#define AHCI_SECTOR_SIZE 512u

struct ahci_command_header {
    u16 flags;
    u16 prdt_length;
    u32 transferred;
    u32 table_base;
    u32 table_base_upper;
    u32 reserved[4];
} __attribute__((packed));

struct ahci_prdt_entry {
    u32 data_base;
    u32 data_base_upper;
    u32 reserved;
    u32 byte_count;
} __attribute__((packed));

struct ahci_command_table {
    u8 fis[64];
    u8 atapi_command[16];
    u8 reserved[48];
    struct ahci_prdt_entry prdt[1];
} __attribute__((packed));

static volatile u32 *hba_registers;
static volatile u32 *active_port;
static dma_buffer_t command_list_dma;
static dma_buffer_t received_fis_dma;
static dma_buffer_t command_table_dma;
static dma_buffer_t data_dma;
static int controller_ready;
static int disk_ready;
static u32 active_port_index;
static u32 disk_sectors;
static u32 hba_version;

static void memory_clear(void *destination, u32 length)
{
    u8 *bytes = (u8 *)destination;
    u32 i;
    for (i = 0u; i < length; ++i) bytes[i] = 0u;
}

static u32 hba_read(u32 offset)
{
    return hba_registers[offset / 4u];
}

static void hba_write(u32 offset, u32 value)
{
    hba_registers[offset / 4u] = value;
    (void)hba_registers[HBA_IS / 4u];
}

static u32 port_read(u32 offset)
{
    return active_port[offset / 4u];
}

static void port_write(u32 offset, u32 value)
{
    active_port[offset / 4u] = value;
    (void)active_port[PX_TFD / 4u];
}

static void clear_dma_buffer(dma_buffer_t *buffer)
{
    buffer->virtual_address = (void *)0;
    buffer->physical_address = 0u;
    buffer->size = 0u;
    buffer->frame_count = 0u;
}

static void release_command_dma(void)
{
    dma_free(&data_dma);
    dma_free(&command_table_dma);
    dma_free(&received_fis_dma);
    dma_free(&command_list_dma);
    clear_dma_buffer(&data_dma);
    clear_dma_buffer(&command_table_dma);
    clear_dma_buffer(&received_fis_dma);
    clear_dma_buffer(&command_list_dma);
}

static int allocate_command_dma(void)
{
    clear_dma_buffer(&command_list_dma);
    clear_dma_buffer(&received_fis_dma);
    clear_dma_buffer(&command_table_dma);
    clear_dma_buffer(&data_dma);

    if (!dma_alloc(&command_list_dma, 1024u, 1024u, 32u) ||
        !dma_alloc(&received_fis_dma, 256u, 256u, 32u) ||
        !dma_alloc(&command_table_dma, 256u, 128u, 32u) ||
        !dma_alloc(&data_dma, AHCI_SECTOR_SIZE, 16u, 32u)) {
        release_command_dma();
        return 0;
    }

    memory_clear(command_list_dma.virtual_address, 1024u);
    memory_clear(received_fis_dma.virtual_address, 256u);
    memory_clear(command_table_dma.virtual_address, 256u);
    memory_clear(data_dma.virtual_address, AHCI_SECTOR_SIZE);
    return 1;
}

static int wait_port_command_clear(u32 mask)
{
    u32 guard;
    for (guard = 0u; guard < AHCI_WAIT_LIMIT; ++guard) {
        if ((port_read(PX_CMD) & mask) == 0u) return 1;
    }
    return 0;
}

static int stop_port_engine(void)
{
    u32 command = port_read(PX_CMD);
    port_write(PX_CMD, command & ~PX_CMD_ST);
    if (!wait_port_command_clear(PX_CMD_CR)) return 0;

    command = port_read(PX_CMD);
    port_write(PX_CMD, command & ~PX_CMD_FRE);
    if (!wait_port_command_clear(PX_CMD_FR)) return 0;
    return 1;
}

static void start_port_engine(void)
{
    u32 command = port_read(PX_CMD);
    port_write(PX_CMD, command | PX_CMD_FRE);
    port_write(PX_CMD, command | PX_CMD_FRE | PX_CMD_ST);
}

static int issue_command(u8 command, u32 lba)
{
    struct ahci_command_header *headers;
    struct ahci_command_table *table;
    u8 *fis;
    u32 guard;

    if (active_port == (volatile u32 *)0 ||
        command_list_dma.virtual_address == (void *)0 ||
        command_table_dma.virtual_address == (void *)0 ||
        data_dma.virtual_address == (void *)0 ||
        (port_read(PX_CI) & 1u) != 0u) return 0;

    headers = (struct ahci_command_header *)command_list_dma.virtual_address;
    table = (struct ahci_command_table *)command_table_dma.virtual_address;
    memory_clear(command_list_dma.virtual_address, 1024u);
    memory_clear(command_table_dma.virtual_address, 256u);
    memory_clear(data_dma.virtual_address, AHCI_SECTOR_SIZE);

    headers[0].flags = 5u;
    headers[0].prdt_length = 1u;
    headers[0].transferred = 0u;
    headers[0].table_base = command_table_dma.physical_address;
    headers[0].table_base_upper = 0u;

    fis = table->fis;
    fis[0] = 0x27u;
    fis[1] = 0x80u;
    fis[2] = command;
    fis[7] = 0x40u;

    if (command == 0x25u) {
        fis[4] = (u8)lba;
        fis[5] = (u8)(lba >> 8);
        fis[6] = (u8)(lba >> 16);
        fis[8] = (u8)(lba >> 24);
        fis[9] = 0u;
        fis[10] = 0u;
        fis[12] = 1u;
        fis[13] = 0u;
    }

    table->prdt[0].data_base = data_dma.physical_address;
    table->prdt[0].data_base_upper = 0u;
    table->prdt[0].reserved = 0u;
    table->prdt[0].byte_count = (AHCI_SECTOR_SIZE - 1u) | 0x80000000u;

    port_write(PX_IS, 0xFFFFFFFFu);
    port_write(PX_SERR, 0xFFFFFFFFu);
    __asm__ volatile ("" : : : "memory");
    port_write(PX_CI, 1u);

    for (guard = 0u; guard < AHCI_WAIT_LIMIT; ++guard) {
        u32 interrupt_status = port_read(PX_IS);
        u32 task_status = port_read(PX_TFD);
        if ((interrupt_status & PX_IS_TFES) != 0u ||
            (task_status & 1u) != 0u) return 0;
        if ((port_read(PX_CI) & 1u) == 0u) {
            __asm__ volatile ("" : : : "memory");
            return (port_read(PX_TFD) & 1u) == 0u &&
                   (port_read(PX_IS) & PX_IS_TFES) == 0u;
        }
    }
    return 0;
}

static u32 identify_sector_count(void)
{
    const u16 *identify = (const u16 *)data_dma.virtual_address;
    u32 sectors;
    if ((identify[49] & (1u << 9)) == 0u) return 0u;

    if ((identify[83] & (1u << 10)) != 0u) {
        u64 sectors48 = (u64)identify[100] |
                        ((u64)identify[101] << 16) |
                        ((u64)identify[102] << 32) |
                        ((u64)identify[103] << 48);
        if (sectors48 == 0u) return 0u;
        if (sectors48 > 0xFFFFFFFFull) return 0xFFFFFFFFu;
        return (u32)sectors48;
    }

    sectors = (u32)identify[60] | ((u32)identify[61] << 16);
    return sectors;
}

int ahci_init(void)
{
    pci_device_t device;
    pci_bar_t abar;
    u32 cap;
    u32 implemented_ports;
    u32 port_limit;
    u32 index;

    controller_ready = 0;
    disk_ready = 0;
    disk_sectors = 0u;
    active_port_index = 0xFFFFFFFFu;
    active_port = (volatile u32 *)0;
    hba_registers = (volatile u32 *)0;

    if (!pci_find_class(AHCI_CLASS, AHCI_SUBCLASS, AHCI_PROGIF, 0u,
                        &device)) return 0;
    if (!pci_get_bar(&device, AHCI_PCI_BAR, &abar) || abar.is_io ||
        abar.base < 0x10000000ull || abar.base > 0xFFFFF000ull ||
        abar.size < 0x400ull || abar.size > 0xFFFFFFFFull ||
        abar.base + abar.size > 0x100000000ull) {
        serial_write("AHCI: invalid or unsupported ABAR resource.\n");
        return 0;
    }
    if (!pci_enable_device(&device, 0, 1, 1)) {
        serial_write("AHCI: could not enable PCI memory and bus mastering.\n");
        return 0;
    }
    if (!paging_map_mmio((u32)abar.base, (u32)abar.size)) {
        serial_write("AHCI: could not map ABAR as uncached MMIO.\n");
        return 0;
    }

    hba_registers = (volatile u32 *)(u32)abar.base;
    hba_version = hba_read(HBA_VS);
    hba_write(HBA_GHC, hba_read(HBA_GHC) | HBA_GHC_AE);
    if ((hba_read(HBA_GHC) & HBA_GHC_AE) == 0u) {
        serial_write("AHCI: HBA did not enable AHCI mode.\n");
        return 0;
    }

    cap = hba_read(HBA_CAP);
    implemented_ports = hba_read(HBA_PI);
    port_limit = (cap & 0x1Fu) + 1u;
    controller_ready = 1;
    serial_write("BRIGHTOS_AHCI_READY\n");
    serial_write_hex("AHCI_VERSION=", hba_version);
    serial_write_hex("AHCI_PORT_IMPLEMENTED_MASK=", implemented_ports);

    for (index = 0u; index < port_limit; ++index) {
        u32 port_offset;
        u32 ssts;
        u32 signature;

        if ((implemented_ports & (1u << index)) == 0u) continue;
        port_offset = PORT_BASE + index * PORT_STRIDE;
        if ((u64)port_offset + PORT_STRIDE > abar.size) continue;

        active_port = (volatile u32 *)((u8 *)hba_registers + port_offset);
        ssts = port_read(PX_SSTS);
        signature = port_read(PX_SIG);
        if ((ssts & 0x0Fu) != 3u || ((ssts >> 8) & 0x0Fu) != 1u ||
            signature != SATA_SIGNATURE) {
            active_port = (volatile u32 *)0;
            continue;
        }

        if (!stop_port_engine() || !allocate_command_dma()) {
            active_port = (volatile u32 *)0;
            continue;
        }

        port_write(PX_CLB, command_list_dma.physical_address);
        port_write(PX_CLBU, 0u);
        port_write(PX_FB, received_fis_dma.physical_address);
        port_write(PX_FBU, 0u);
        port_write(PX_IE, 0u);
        port_write(PX_IS, 0xFFFFFFFFu);
        port_write(PX_SERR, 0xFFFFFFFFu);
        start_port_engine();

        if (issue_command(0xECu, 0u)) {
            u32 sectors = identify_sector_count();
            if (sectors != 0u) {
                active_port_index = index;
                disk_sectors = sectors;
                disk_ready = 1;
                serial_write("BRIGHTOS_AHCI_DISK_OK\n");
                serial_write_dec("AHCI_SECTOR_COUNT=", disk_sectors);
                return 1;
            }
        }

        if (stop_port_engine()) release_command_dma();
        active_port = (volatile u32 *)0;
    }

    active_port = (volatile u32 *)0;
    return 1;
}

int ahci_is_ready(void)
{
    return controller_ready;
}

int ahci_disk_present(void)
{
    return disk_ready;
}

ahci_u32 ahci_sector_count(void)
{
    return disk_ready ? disk_sectors : 0u;
}

ahci_u32 ahci_port_index(void)
{
    return disk_ready ? active_port_index : 0xFFFFFFFFu;
}

int ahci_read_sector(ahci_u32 lba, ahci_u8 *buffer)
{
    u32 i;
    u8 *source;
    if (!disk_ready || active_port == (volatile u32 *)0 ||
        buffer == (ahci_u8 *)0 || lba >= disk_sectors ||
        !issue_command(0x25u, lba)) return 0;

    source = (u8 *)data_dma.virtual_address;
    for (i = 0u; i < AHCI_SECTOR_SIZE; ++i) buffer[i] = source[i];
    return 1;
}

int ahci_self_test(void)
{
    u8 sector[AHCI_SECTOR_SIZE];
    if (!disk_ready || !ahci_read_sector(0u, sector)) return 0;
    return sector[510] == 0x55u && sector[511] == 0xAAu;
}
