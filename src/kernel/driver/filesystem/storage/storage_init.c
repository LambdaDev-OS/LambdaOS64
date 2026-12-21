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
#include <string.h>

block_device_t boot_disk;
block_device_t rom_disk;

int g_use_usb = 0;
int g_use_ahci = 0;
int g_use_ata = 0;
int port;

typedef struct {
    uint8_t port;
    uint64_t sector_count;
} ahci_disk_context_t;

static ahci_disk_context_t ahci_contexts[32];
static block_device_t extra_ahci_disks[31];
static char ahci_disk_names[32][4];

static int ahci_block_read(void *ctx, uint64_t lba, uint32_t count, void *buffer) {
    ahci_disk_context_t *disk = ctx;

    if (!disk || !buffer || count == 0) {
        return -1;
    }

    if (lba >= disk->sector_count ||
        count > disk->sector_count - lba) {
        return -1;
    }

    while (count > 0) {
        uint16_t n = count > 16 ? 16 : (uint16_t)count;

        if (ahci_read(disk->port, lba, n, buffer) != 0) {
            return -1;
        }

        lba += n;
        count -= n;
        buffer = (uint8_t *)buffer + (size_t)n * 512;
    }

    return 0;
}

static int ahci_block_write(void *ctx, uint64_t lba, uint32_t count, const void *buffer) {
    ahci_disk_context_t *disk = ctx;

    if (!disk || !buffer || count == 0) {
        return -1;
    }

    if (lba >= disk->sector_count ||
        count > disk->sector_count - lba) {
        return -1;
    }

    while (count > 0) {
        uint16_t n = count > 16 ? 16 : (uint16_t)count;

        if (ahci_write(disk->port, lba, n, buffer) != 0) {
            return -1;
        }

        lba += n;
        count -= n;
        buffer = (const uint8_t *)buffer + (size_t)n * 512;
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

void storage_init(void) {
    pci_scan();

    if (pci_ahci_found == 1 && ahci_init() == 0) {
        int boot_port = ahci_find_port();

        if (boot_port >= 0) {
            int disk_index = 0;

            ahci_device_info_t info;

            if (ahci_get_device_info(boot_port, &info) == 0 &&
                info.sector_size == 512) {

                memset(&boot_disk, 0, sizeof(boot_disk));

                ahci_contexts[boot_port].port = (uint8_t)boot_port;
                ahci_contexts[boot_port].sector_count = info.sector_count;

                boot_disk.name = "sda";
                boot_disk.sector_size = info.sector_size;
                boot_disk.sector_count = info.sector_count;
                boot_disk.type = BLOCK_DEVICE_AHCI;
                boot_disk.read = ahci_block_read;
                boot_disk.write = ahci_block_write;
                boot_disk.ctx = &ahci_contexts[boot_port];

                if (block_device_register(&boot_disk) == 0) {
                    g_use_ahci = 1;
                    port = boot_port;
                    ahci_disk_port = boot_port;
                    disk_index = 1;
                }
            }

            if (g_use_ahci) {
                for (int p = 0; p < 32 && disk_index < 32; p++) {
                    if (p == boot_port || !ahci_port_is_sata(p)) {
                        continue;
                    }

                    if (ahci_get_device_info(p, &info) != 0 ||
                        info.sector_size != 512) {
                        continue;
                    }

                    ahci_disk_context_t *ctx = &ahci_contexts[p];

                    ctx->port = (uint8_t)p;
                    ctx->sector_count = info.sector_count;

                    ahci_disk_names[disk_index][0] = 's';
                    ahci_disk_names[disk_index][1] = 'd';
                    ahci_disk_names[disk_index][2] = (char)('a' + disk_index);
                    ahci_disk_names[disk_index][3] = '\0';

                    block_device_t *disk = &extra_ahci_disks[disk_index - 1];

                    memset(disk, 0, sizeof(*disk));

                    disk->name = ahci_disk_names[disk_index];
                    disk->sector_size = info.sector_size;
                    disk->sector_count = info.sector_count;
                    disk->type = BLOCK_DEVICE_AHCI;
                    disk->read = ahci_block_read;
                    disk->write = ahci_block_write;
                    disk->ctx = ctx;

                    if (block_device_register(disk) == 0) {
                        log_kernel("AHCI: Registered %s on port %d\n", disk->name, p);

                        disk_index++;
                    }
                }
            }
        }
    }

    if (!g_use_ahci && pci_ide_found == 1) {
        ata_device_info_t ata_info;

        ata_dma_init();
        atapi_init();

        if (ata_find_boot_disk(&boot_ata_device) == 0 &&
            ata_get_device_info(&ata_info) == 0) {

            memset(&boot_disk, 0, sizeof(boot_disk));

            boot_disk.name = "hda";
            boot_disk.sector_size = ata_info.sector_size;
            boot_disk.sector_count = ata_info.sector_count;
            boot_disk.type = BLOCK_DEVICE_ATA;
            boot_disk.read = hda_block_read;
            boot_disk.write = hda_block_write;
            boot_disk.ctx = &boot_ata_device;

            g_use_ata = 1;
            block_device_register(&boot_disk);
        }
    }
}