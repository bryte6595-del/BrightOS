#ifndef BRIGHTOS_AHCI_H
#define BRIGHTOS_AHCI_H

typedef unsigned int ahci_u32;
typedef unsigned char ahci_u8;

int ahci_init(void);
int ahci_is_ready(void);
int ahci_disk_present(void);
ahci_u32 ahci_sector_count(void);
ahci_u32 ahci_port_index(void);
int ahci_read_sector(ahci_u32 lba, ahci_u8 *buffer);
int ahci_self_test(void);

#endif
