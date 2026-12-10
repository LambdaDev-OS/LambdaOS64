#include <atapi.h>
#include <vfs.h>
#include <bootinfo.h>
#include <stdint.h>
#include <storage.h>
#include <usb.h>
#include <kprint.h>
#include <colors.h>
#include <pci.h>
#include <ahci.h>
#include <devfs.h>
#include <ata.h>
#include <block.h>
#include <partition.h>
#include <block.h>

block_device_t boot_disk;

static block_device_t rom_disk;

int g_use_usb = 0;
int g_use_ahci = 0;
int g_use_ata = 0;
int port;

static int sda_block_read(void *ctx, uint64_t lba, uint32_t count, void *buffer) {
    (void)ctx;

    if (!buffer || count == 0 || lba > UINT32_MAX) {
        return -1;
    }

    while (count > 0) {
        uint8_t n = count > 16 ? 16 : (uint8_t)count;

        int ret = ahci_read(port, (uint32_t)lba, n, buffer);

        if (ret != 0) {
            return -1;
        }

        lba += n;
        count -= n;
        buffer = (uint8_t*)buffer + n * 512;
    }

    return 0;
}

static int sda_block_write(void *ctx, uint64_t lba, uint32_t count, const void *buffer) {
    (void)ctx;

    if (!buffer || count == 0 || lba > UINT32_MAX) {
        return -1;
    }

    while (count > 0) {
        uint8_t n = count > 16 ? 16 : (uint8_t)count;

        int ret = ahci_write(port, (uint32_t)lba, n, buffer);

        if (ret != 0) {
            return -1;
        }

        lba += n;
        count -= n;
        buffer = (const uint8_t *)buffer + n * 512;
    }

    return 0;
}

static int hda_block_read(void *ctx, uint64_t lba, uint32_t count, void *buffer) {
    (void)ctx;

    if (!buffer || count == 0 || lba > UINT32_MAX) {
        return -1;
    }

    while (count > 0) {
        uint8_t n = count > 16 ? 16 : (uint8_t)count;

        if (ata_dma_read((uint32_t)lba, (uint8_t *)buffer, n) != 0) {
            return -1;
        }

        lba += n;
        count -= n;
        buffer = (uint8_t *)buffer + n * 512;
    }

    return 0;
}

static int hda_block_write(void *ctx, uint64_t lba, uint32_t count, const void *buffer) {
    (void)ctx;

    if (!buffer || count == 0 || lba > UINT32_MAX) {
        return -1;
    }

    while (count > 0) {
        uint16_t n = count > 16 ? 16 : (uint16_t)count;

        if (ata_dma_write((uint32_t)lba, n, buffer) != 0) {
            return -1;
        }

        lba += n;
        count -= n;
        buffer = (const uint8_t *)buffer + n * 512;
    }

    return 0;
}

int mbr_matches_boot_disk(const uint8_t* mbr) {
    if (mbr[510] != 0x55 || mbr[511] != 0xAA) {
        return 0;
    }

    uint32_t signature = (uint32_t)mbr[0x1B8] | ((uint32_t)mbr[0x1B9] << 8) | ((uint32_t)mbr[0x1BA] << 16) | ((uint32_t)mbr[0x1BB] << 24);
    uint32_t partition_lba = (uint32_t)mbr[0x1BE + 8] | ((uint32_t)mbr[0x1BE + 9] << 8) | ((uint32_t)mbr[0x1BE + 10] << 16) | ((uint32_t)mbr[0x1BE + 11] << 24);

    if (signature != boot_info->mbr_signature) {
        return 0;
    }

    return 1;
}

void storage_init() {
    // PCI Driver
    pci_scan();

    if (pci_ahci_found == 1) {
        ahci_init();

        port = ahci_find_port();
        
        if (port >= 0) {
            ahci_device_info_t info;

            if (ahci_get_device_info(port, &info) == 0) {
                boot_disk.name = "sda";
                boot_disk.sector_size = info.sector_size;
                boot_disk.sector_count = info.sector_count;
                boot_disk.read = sda_block_read;
                boot_disk.write = sda_block_write;
                boot_disk.ctx = NULL;

                g_use_ahci = 1;
            }
        } else {
            return;
        }
    }

    if (pci_ide_found == 1) {
        ata_device_info_t ata_info;
        ata_device_t boot_ata_device;
        block_device_t hda_disk;

        ata_dma_init();
        atapi_init();

        if (ata_find_boot_disk(&boot_ata_device) == 0 && ata_get_device_info(&ata_info) == 0) {
            boot_disk.name = "hda";
            boot_disk.sector_size = ata_info.sector_size;
            boot_disk.sector_count = ata_info.sector_count;
            boot_disk.read = hda_block_read;
            boot_disk.write = hda_block_write;
            boot_disk.ctx = &boot_ata_device;

            g_use_ata = 1;
        } else {
            return;
        }
    }

    return;
}
