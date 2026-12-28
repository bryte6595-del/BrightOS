/*
 * BrightOS single-disk block-device facade.
 * Controller drivers own transport; filesystems use bounded 512-byte sectors.
 * ATA is preferred when present because it currently supports writes. AHCI
 * remains available as a read-only fallback until its write path is verified.
 */
#include "blockdev.h"
#include "usb.h"
#include "ata.h"
#include "ahci.h"
#include "serial.h"

typedef int (*blockdev_read_fn)(blockdev_u32, blockdev_u8 *);
typedef int (*blockdev_write_fn)(blockdev_u32, const blockdev_u8 *);

static blockdev_info_t active_device;
static blockdev_read_fn active_read;
static blockdev_write_fn active_write;

static void copy_name(char destination[16], const char *source)
{
    blockdev_u32 i = 0u;
    while (i < 15u && source[i] != '\0') {
        destination[i] = source[i];
        ++i;
    }
    destination[i] = '\0';
    while (++i < 16u) destination[i] = '\0';
}

void blockdev_init(void)
{
    blockdev_u32 i;
    for (i = 0u; i < 16u; ++i) active_device.name[i] = '\0';
    active_device.sector_count = 0u;
    active_device.read_only = 1;
    active_device.present = 0;
    active_read = (blockdev_read_fn)0;
    active_write = (blockdev_write_fn)0;
}

int blockdev_register_ata(blockdev_u32 sectors)
{
    if (!ata_is_present() || sectors == 0u) return 0;
    copy_name(active_device.name, "ATA PIO");
    active_device.sector_count = sectors;
    active_device.read_only = 0;
    active_device.present = 1;
    active_read = (blockdev_read_fn)ata_read_sector;
    active_write = (blockdev_write_fn)ata_write_sector;
    serial_write("BLOCKDEV_SELECTED=ATA_PIO\n");
    return 1;
}


int blockdev_register_usb(blockdev_u32 sectors)
{
    if (sectors == 0u || usb_storage_sector_count() != sectors) return 0;
    if (active_device.present && !active_device.read_only) return 0;
    copy_name(active_device.name, "USB MASS STORAGE");
    active_device.sector_count = sectors;
    active_device.read_only = 0;
    active_device.present = 1;
    active_read = (blockdev_read_fn)usb_storage_read_sector;
    active_write = (blockdev_write_fn)usb_storage_write_sector;
    serial_write("BLOCKDEV_SELECTED=USB_MASS_STORAGE\n");
    return 1;
}

int blockdev_register_ahci(blockdev_u32 sectors)
{
    if (active_device.present || !ahci_disk_present() || sectors == 0u)
        return 0;
    copy_name(active_device.name, "AHCI SATA");
    active_device.sector_count = sectors;
    active_device.read_only = 1;
    active_device.present = 1;
    active_read = (blockdev_read_fn)ahci_read_sector;
    active_write = (blockdev_write_fn)0;
    serial_write("BLOCKDEV_SELECTED=AHCI_READ_ONLY\n");
    return 1;
}

int blockdev_is_present(void)
{
    return active_device.present;
}

blockdev_u32 blockdev_sector_count(void)
{
    return active_device.sector_count;
}

int blockdev_is_read_only(void)
{
    return !active_device.present || active_device.read_only;
}

int blockdev_read_sector(blockdev_u32 lba, blockdev_u8 *buffer)
{
    if (!active_device.present || active_read == (blockdev_read_fn)0 ||
        buffer == (blockdev_u8 *)0 || lba >= active_device.sector_count)
        return 0;
    return active_read(lba, buffer);
}

int blockdev_write_sector(blockdev_u32 lba, const blockdev_u8 *buffer)
{
    if (!active_device.present || active_device.read_only ||
        active_write == (blockdev_write_fn)0 ||
        buffer == (const blockdev_u8 *)0 || lba >= active_device.sector_count)
        return 0;
    return active_write(lba, buffer);
}

int blockdev_get_info(blockdev_info_t *info)
{
    blockdev_u32 i;
    if (info == (blockdev_info_t *)0) return 0;
    for (i = 0u; i < 16u; ++i) info->name[i] = active_device.name[i];
    info->sector_count = active_device.sector_count;
    info->read_only = active_device.read_only;
    info->present = active_device.present;
    return 1;
}

int blockdev_self_test(void)
{
    blockdev_info_t info;
    if (!blockdev_get_info(&info)) return 0;
    if (!info.present) return info.sector_count == 0u;
    if (info.sector_count == 0u || active_read == (blockdev_read_fn)0)
        return 0;
    if (info.read_only && active_write != (blockdev_write_fn)0) return 0;
    if (!info.read_only && active_write == (blockdev_write_fn)0) return 0;
    return 1;
}
