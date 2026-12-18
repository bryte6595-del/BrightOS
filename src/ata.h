#ifndef BRIGHTOS_ATA_H
#define BRIGHTOS_ATA_H

typedef unsigned char ata_u8;
typedef unsigned int ata_u32;

int ata_init(void);
int ata_is_present(void);
ata_u32 ata_sector_count(void);
int ata_read_sector(ata_u32 lba, ata_u8 *buffer);
int ata_write_sector(ata_u32 lba, const ata_u8 *buffer);

#endif
