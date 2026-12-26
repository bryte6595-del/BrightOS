/*
 * BrightOS legacy ATA PIO driver.
 * Probes both IDE channels and master/slave devices, then uses the first
 * LBA-capable ATA disk found. LBA28 single-sector I/O, bounded polling.
 */

#include "ata.h"
#include "serial.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

#define ATA_REG_DATA       0u
#define ATA_REG_ERROR      1u
#define ATA_REG_SECTOR_CNT 2u
#define ATA_REG_LBA_LOW    3u
#define ATA_REG_LBA_MID    4u
#define ATA_REG_LBA_HIGH   5u
#define ATA_REG_DRIVE      6u
#define ATA_REG_STATUS     7u
#define ATA_REG_COMMAND    7u

#define ATA_PRIMARY_BASE   0x1F0u
#define ATA_SECONDARY_BASE 0x170u
#define ATA_PRIMARY_CTRL   0x3F6u
#define ATA_SECONDARY_CTRL 0x376u

#define ATA_CMD_IDENTIFY 0xECu
#define ATA_CMD_READ     0x20u
#define ATA_CMD_WRITE    0x30u
#define ATA_CMD_FLUSH    0xE7u
#define ATA_STATUS_BSY   0x80u
#define ATA_STATUS_DRQ   0x08u
#define ATA_STATUS_ERR   0x01u
#define ATA_STATUS_DF    0x20u
#define ATA_LBA28_MAX    0x0FFFFFFFu
#define ATA_WAIT_LIMIT   1000000u
#define ATA_FLUSH_WAIT_LIMIT 10000000u

static int drive_present;
static u32 drive_sectors;
static u16 io_base;
static u16 control_port;
static u8 drive_select;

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

static void io_delay(void)
{
    (void)inb(control_port);
    (void)inb(control_port);
    (void)inb(control_port);
    (void)inb(control_port);
}

static int wait_not_busy(void)
{
    u32 count;

    for (count = 0u; count < ATA_WAIT_LIMIT; ++count) {
        u8 status = inb(io_base + ATA_REG_STATUS);
        if (status == 0u || status == 0xFFu) {
            return 0;
        }
        if ((status & ATA_STATUS_BSY) == 0u) {
            return (status & (ATA_STATUS_ERR | ATA_STATUS_DF)) == 0u;
        }
    }

    return 0;
}

static int wait_data_ready(void)
{
    u32 count;

    for (count = 0u; count < ATA_WAIT_LIMIT; ++count) {
        u8 status = inb(io_base + ATA_REG_STATUS);

        if (status == 0u || status == 0xFFu ||
            (status & (ATA_STATUS_ERR | ATA_STATUS_DF)) != 0u) {
            return 0;
        }

        if ((status & ATA_STATUS_BSY) == 0u &&
            (status & ATA_STATUS_DRQ) != 0u) {
            return 1;
        }
    }

    return 0;
}

static int wait_flush_complete(void)
{
    u32 count;

    /*
     * FLUSH CACHE can take substantially longer than a sector PIO transfer.
     * Keep a separate bounded wait instead of reusing the short command wait.
     */
    io_delay();
    for (count = 0u; count < ATA_FLUSH_WAIT_LIMIT; ++count) {
        u8 status = inb(io_base + ATA_REG_STATUS);
        if (status == 0u || status == 0xFFu) {
            return 0;
        }
        if ((status & ATA_STATUS_BSY) == 0u) {
            return (status & (ATA_STATUS_ERR | ATA_STATUS_DF)) == 0u;
        }
        if ((count & 0x3FFFu) == 0u) {
            io_delay();
        }
    }
    return 0;
}


static int identify_selected_drive(u32 *sector_count)
{
    u16 identify[256];
    u32 index;
    u32 sectors;
    u8 status;

    outb(io_base + ATA_REG_SECTOR_CNT, 0u);
    outb(io_base + ATA_REG_LBA_LOW, 0u);
    outb(io_base + ATA_REG_LBA_MID, 0u);
    outb(io_base + ATA_REG_LBA_HIGH, 0u);
    outb(io_base + ATA_REG_COMMAND, ATA_CMD_IDENTIFY);

    status = inb(io_base + ATA_REG_STATUS);
    if (status == 0u || status == 0xFFu || !wait_not_busy()) {
        return 0;
    }

    /* ATAPI devices have a non-zero signature in these two registers. */
    if (inb(io_base + ATA_REG_LBA_MID) != 0u ||
        inb(io_base + ATA_REG_LBA_HIGH) != 0u) {
        return 0;
    }

    if (!wait_data_ready()) {
        return 0;
    }

    for (index = 0u; index < 256u; ++index) {
        identify[index] = inw(io_base + ATA_REG_DATA);
    }

    if ((identify[49] & 0x0200u) == 0u) {
        return 0; /* The current block layer requires LBA addressing. */
    }

    sectors = (u32)identify[60] | ((u32)identify[61] << 16);
    if (sectors == 0u) {
        return 0;
    }
    if (sectors > ATA_LBA28_MAX + 1u) {
        sectors = ATA_LBA28_MAX + 1u;
    }

    *sector_count = sectors;
    return 1;
}

int ata_init(void)
{
    static const u16 channel_bases[2] = {
        ATA_PRIMARY_BASE, ATA_SECONDARY_BASE
    };
    static const u16 control_bases[2] = {
        ATA_PRIMARY_CTRL, ATA_SECONDARY_CTRL
    };
    u32 channel;
    u32 unit;

    drive_present = 0;
    drive_sectors = 0u;
    io_base = ATA_PRIMARY_BASE;
    control_port = ATA_PRIMARY_CTRL;
    drive_select = 0xE0u;

    for (channel = 0u; channel < 2u; ++channel) {
        for (unit = 0u; unit < 2u; ++unit) {
            io_base = channel_bases[channel];
            control_port = control_bases[channel];
            drive_select = (u8)(0xE0u | (unit << 4));

            outb(io_base + ATA_REG_DRIVE,
                 (u8)(0xA0u | (unit << 4)));
            io_delay();

            if (identify_selected_drive(&drive_sectors)) {
                drive_present = 1;
                serial_write("ATA_DEVICE=");
                if (channel == 0u) {
                    serial_write(unit == 0u ? "PRIMARY_MASTER\n" :
                                              "PRIMARY_SLAVE\n");
                } else {
                    serial_write(unit == 0u ? "SECONDARY_MASTER\n" :
                                              "SECONDARY_SLAVE\n");
                }
                return 1;
            }
        }
    }

    return 0;
}

int ata_is_present(void)
{
    return drive_present;
}

ata_u32 ata_sector_count(void)
{
    return drive_sectors;
}

int ata_read_sector(ata_u32 lba, ata_u8 *buffer)
{
    u32 index;

    if (!drive_present || buffer == (ata_u8 *)0 ||
        lba > ATA_LBA28_MAX || lba >= drive_sectors) {
        return 0;
    }

    if (!wait_not_busy()) {
        return 0;
    }

    outb(io_base + ATA_REG_DRIVE,
         (u8)(drive_select | ((lba >> 24) & 0x0Fu)));
    io_delay();
    outb(io_base + ATA_REG_SECTOR_CNT, 1u);
    outb(io_base + ATA_REG_LBA_LOW, (u8)(lba & 0xFFu));
    outb(io_base + ATA_REG_LBA_MID, (u8)((lba >> 8) & 0xFFu));
    outb(io_base + ATA_REG_LBA_HIGH, (u8)((lba >> 16) & 0xFFu));
    outb(io_base + ATA_REG_COMMAND, ATA_CMD_READ);

    if (!wait_data_ready()) {
        return 0;
    }

    for (index = 0u; index < 256u; ++index) {
        u16 word = inw(io_base + ATA_REG_DATA);
        buffer[index * 2u] = (u8)(word & 0xFFu);
        buffer[index * 2u + 1u] = (u8)(word >> 8);
    }

    return 1;
}

int ata_write_sector(ata_u32 lba, const ata_u8 *buffer)
{
    u32 index;

    if (!drive_present || buffer == (const ata_u8 *)0 ||
        lba > ATA_LBA28_MAX || lba >= drive_sectors) {
        return 0;
    }

    if (!wait_not_busy()) {
        serial_write("ATA_WRITE_STAGE=pre-command-busy\n");
        serial_write_hex("ATA_WRITE_STATUS=",
                         inb(io_base + ATA_REG_STATUS));
        return 0;
    }

    outb(io_base + ATA_REG_DRIVE,
         (u8)(drive_select | ((lba >> 24) & 0x0Fu)));
    io_delay();
    outb(io_base + ATA_REG_SECTOR_CNT, 1u);
    outb(io_base + ATA_REG_LBA_LOW, (u8)(lba & 0xFFu));
    outb(io_base + ATA_REG_LBA_MID, (u8)((lba >> 8) & 0xFFu));
    outb(io_base + ATA_REG_LBA_HIGH, (u8)((lba >> 16) & 0xFFu));
    outb(io_base + ATA_REG_COMMAND, ATA_CMD_WRITE);

    if (!wait_data_ready()) {
        serial_write("ATA_WRITE_STAGE=data-not-ready\n");
        serial_write_hex("ATA_WRITE_STATUS=",
                         inb(io_base + ATA_REG_STATUS));
        serial_write_hex("ATA_WRITE_ERROR=",
                         inb(io_base + ATA_REG_ERROR));
        return 0;
    }

    for (index = 0u; index < 256u; ++index) {
        u16 word = (u16)buffer[index * 2u] |
                   ((u16)buffer[index * 2u + 1u] << 8);
        outw(io_base + ATA_REG_DATA, word);
    }

    /*
     * Legacy IDE controllers may report the completed PIO transfer with
     * BSY clear while DRQ remains set. Wait for completion, not DRQ clearing.
     */
    if (!wait_not_busy()) {
        serial_write("ATA_WRITE_STAGE=post-data-busy\n");
        serial_write_hex("ATA_WRITE_STATUS=",
                         inb(io_base + ATA_REG_STATUS));
        serial_write_hex("ATA_WRITE_ERROR=",
                         inb(io_base + ATA_REG_ERROR));
        return 0;
    }

    outb(io_base + ATA_REG_COMMAND, ATA_CMD_FLUSH);
    if (!wait_flush_complete()) {
        serial_write("ATA_WRITE_STAGE=flush\n");
        serial_write_hex("ATA_WRITE_STATUS=",
                         inb(io_base + ATA_REG_STATUS));
        serial_write_hex("ATA_WRITE_ERROR=",
                         inb(io_base + ATA_REG_ERROR));
        return 0;
    }
    serial_write("ATA_WRITE_STAGE=complete\n");
    return 1;
}
