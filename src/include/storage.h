#ifndef STORAGE_H
#define STORAGE_H

#include <stdint.h>
#include <block.h>

extern int g_use_usb;
extern int g_use_ahci;
extern int g_use_ata;

extern block_device_t boot_disk;
extern block_device_t rom_disk;

void storage_init(void);
int mbr_matches_boot_disk(const uint8_t *mbr);

#endif