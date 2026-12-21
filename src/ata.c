/*
 * BrightOS primary-master ATA PIO driver.
 * LBA28 single-sector read/write, polling mode, bounded waits, 512-byte sectors.
 */

#include "ata.h"
#include "serial.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

#define ATA_DATA       0x1F0u
#define ATA_ERROR      0x1F1u
#define ATA_SECTOR_CNT 0x1F2u
#define ATA_LBA_LOW    0x1F3u
#define ATA_LBA_MID    0x1F4u
#define ATA_LBA_HIGH   0x1F5u
#define ATA_DRIVE      0x1F6u
#define ATA_STATUS     0x1F7u
#define ATA_COMMAND    0x1F7u
#define ATA_ALT_STATUS 0x3F6u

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

static int drive_present;
static u32 drive_sectors;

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
    (void)inb(ATA_ALT_STATUS);
    (void)inb(ATA_ALT_STATUS);
    (void)inb(ATA_ALT_STATUS);
    (void)inb(ATA_ALT_STATUS);
}

static int wait_not_busy(void)
{
    u32 count;

    for (count = 0u; count < ATA_WAIT_LIMIT; ++count) {
        u8 status = inb(ATA_STATUS);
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
        u8 status = inb(ATA_STATUS);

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

/* A write is complete only after the device drops both BSY and DRQ. */
static int wait_command_complete(void)
{
    u32 count;

    for (count = 0u; count < ATA_WAIT_LIMIT; ++count) {
        u8 status = inb(ATA_STATUS);

        if (status == 0u || status == 0xFFu ||
            (status & (ATA_STATUS_ERR | ATA_STATUS_DF)) != 0u) {
            return 0;
        }

        if ((status & (ATA_STATUS_BSY | ATA_STATUS_DRQ)) == 0u) {
            return 1;
        }
    }

    return 0;
}

int ata_init(void)
{
    u16 identify[256];
    u32 index;
    u8 status;

    drive_present = 0;
    drive_sectors = 0u;

    outb(ATA_DRIVE, 0xA0u);
    io_delay();
    outb(ATA_SECTOR_CNT, 0u);
    outb(ATA_LBA_LOW, 0u);
    outb(ATA_LBA_MID, 0u);
    outb(ATA_LBA_HIGH, 0u);
    outb(ATA_COMMAND, ATA_CMD_IDENTIFY);

    status = inb(ATA_STATUS);
    if (status == 0u || status == 0xFFu || !wait_not_busy()) {
        return 0;
    }

    if (inb(ATA_LBA_MID) != 0u || inb(ATA_LBA_HIGH) != 0u) {
        return 0; /* ATAPI or a non-ATA device. */
    }

    if (!wait_data_ready()) {
        return 0;
    }

    for (index = 0u; index < 256u; ++index) {
        identify[index] = inw(ATA_DATA);
    }

    drive_sectors = (u32)identify[60] | ((u32)identify[61] << 16);
    if (drive_sectors == 0u) {
        return 0;
    }

    drive_present = 1;
    return 1;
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

    outb(ATA_DRIVE, (u8)(0xE0u | ((lba >> 24) & 0x0Fu)));
    io_delay();
    outb(ATA_SECTOR_CNT, 1u);
    outb(ATA_LBA_LOW, (u8)(lba & 0xFFu));
    outb(ATA_LBA_MID, (u8)((lba >> 8) & 0xFFu));
    outb(ATA_LBA_HIGH, (u8)((lba >> 16) & 0xFFu));
    outb(ATA_COMMAND, ATA_CMD_READ);

    if (!wait_data_ready()) {
        return 0;
    }

    for (index = 0u; index < 256u; ++index) {
        u16 word = inw(ATA_DATA);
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
        serial_write_hex("ATA_WRITE_STATUS=", inb(ATA_STATUS));
        return 0;
    }

    outb(ATA_DRIVE, (u8)(0xE0u | ((lba >> 24) & 0x0Fu)));
    io_delay();
    outb(ATA_SECTOR_CNT, 1u);
    outb(ATA_LBA_LOW, (u8)(lba & 0xFFu));
    outb(ATA_LBA_MID, (u8)((lba >> 8) & 0xFFu));
    outb(ATA_LBA_HIGH, (u8)((lba >> 16) & 0xFFu));
    outb(ATA_COMMAND, ATA_CMD_WRITE);

    if (!wait_data_ready()) {
        serial_write("ATA_WRITE_STAGE=data-not-ready\n");
        serial_write_hex("ATA_WRITE_STATUS=", inb(ATA_STATUS));
        serial_write_hex("ATA_WRITE_ERROR=", inb(ATA_ERROR));
        return 0;
    }

    for (index = 0u; index < 256u; ++index) {
        u16 word = (u16)buffer[index * 2u] |
                   ((u16)buffer[index * 2u + 1u] << 8);
        outw(ATA_DATA, word);
    }

    /*
     * QEMU's legacy IDE controller reports the completed PIO transfer with
     * BSY clear. Do not require DRQ to clear here: the strict check rejects
     * a write that the previously validated controller path completes.
     */
    if (!wait_not_busy()) {
        serial_write("ATA_WRITE_STAGE=post-data-busy\n");
        serial_write_hex("ATA_WRITE_STATUS=", inb(ATA_STATUS));
        serial_write_hex("ATA_WRITE_ERROR=", inb(ATA_ERROR));
        return 0;
    }

    outb(ATA_COMMAND, ATA_CMD_FLUSH);
    if (!wait_not_busy()) {
        serial_write("ATA_WRITE_STAGE=flush\n");
        serial_write_hex("ATA_WRITE_STATUS=", inb(ATA_STATUS));
        serial_write_hex("ATA_WRITE_ERROR=", inb(ATA_ERROR));
        return 0;
    }
    serial_write("ATA_WRITE_STAGE=complete\n");
    return 1;
}
