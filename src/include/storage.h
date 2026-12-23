#ifndef STORAGE_H
#define STORAGE_H

#include <stdint.h>
#include <block.h>
#include <ata.h>
#include <ahci.h>

typedef struct {
    ahci_controller_t *controller;
    ahci_port_context_t *port_ctx;
    uint64_t sector_count;
} ahci_disk_context_t;

typedef struct {
    ata_device_t device;
} ata_disk_context_t;

extern int g_use_usb;
extern int g_use_ahci;
extern int g_use_ata;

extern block_device_t boot_disk;
extern block_device_t rom_disk;

void storage_init(void);

int mbr_matches_boot_disk(const uint8_t *mbr);

#endif