#ifndef BRIGHTOS_BLOCKDEV_H
#define BRIGHTOS_BLOCKDEV_H

typedef unsigned char blockdev_u8;
typedef unsigned int blockdev_u32;

typedef struct blockdev_info {
    char name[16];
    blockdev_u32 sector_count;
    int read_only;
    int present;
} blockdev_info_t;

void blockdev_init(void);
int blockdev_register_ata(blockdev_u32 sectors);
int blockdev_register_ahci(blockdev_u32 sectors);
int blockdev_register_usb(blockdev_u32 sectors);
int blockdev_is_present(void);
blockdev_u32 blockdev_sector_count(void);
int blockdev_is_read_only(void);
int blockdev_read_sector(blockdev_u32 lba, blockdev_u8 *buffer);
int blockdev_write_sector(blockdev_u32 lba, const blockdev_u8 *buffer);
int blockdev_get_info(blockdev_info_t *info);
int blockdev_self_test(void);

#endif
