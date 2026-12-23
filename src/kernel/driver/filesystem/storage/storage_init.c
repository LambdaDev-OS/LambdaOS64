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
#include <nvme.h>
#include <heap.h>

block_device_t boot_disk;
block_device_t rom_disk;

int g_use_usb = 0;
int g_use_ahci = 0;
int g_use_ata = 0;
int port;

static ahci_disk_context_t ahci_contexts[32];

static block_device_t extra_ahci_disks[31];

static char ahci_disk_names[32][4];

static ahci_port_context_t *ahci_get_port_context(ahci_controller_t *controller, uint8_t port_num) {
    if (!controller) {
        return NULL;
    }

    for (ahci_port_context_t *p = controller->ports; p; p = p->next) {
        if (p->port_num == port_num) {
            return p;
        }
    }

    return NULL;
}

static int ahci_block_read(void *ctx, uint64_t lba, uint32_t count, void *buffer) {
    ahci_disk_context_t *disk = ctx;

    if (!disk || !disk->port_ctx || !buffer || count == 0) {
        return -1;
    }

    if (lba >= disk->sector_count ||
        count > disk->sector_count - lba) {
        return -1;
    }

    while (count > 0) {
        uint16_t n = count > 16 ? 16 : (uint16_t)count;

        if (ahci_read(disk->port_ctx->port_num, lba, n, buffer) != 0) {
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

    if (!disk || !disk->port_ctx || !buffer || count == 0) {
        return -1;
    }

    if (lba >= disk->sector_count ||
        count > disk->sector_count - lba) {
        return -1;
    }

    while (count > 0) {
        uint16_t n = count > 16 ? 16 : (uint16_t)count;

        if (ahci_write(disk->port_ctx->port_num, lba, n, buffer) != 0) {
            return -1;
        }

        lba += n;
        count -= n;
        buffer = (const uint8_t *)buffer + (size_t)n * 512;
    }

    return 0;
}

static int ata_block_read(void *ctx, uint64_t lba, uint32_t count, void *buffer) {
    ata_disk_context_t *disk = ctx;

    if (!disk || !buffer || count == 0) {
        return -1;
    }

    while (count > 0) {
        uint8_t n = count > 255 ? 255 : (uint8_t)count;

        if (ata_read_device(&disk->device, lba, n, buffer) != 0) {
            return -1;
        }

        lba += n;
        count -= n;
        buffer = (uint8_t *)buffer + (size_t)n * 512;
    }

    return 0;
}

static int ata_block_write(void *ctx, uint64_t lba, uint32_t count, const void *buffer) {
    ata_disk_context_t *disk = ctx;

    if (!disk || !buffer || count == 0) {
        return -1;
    }

    while (count > 0) {
        uint8_t n = count > 255 ? 255 : (uint8_t)count;

        if (ata_write_device(&disk->device, lba, n, buffer) != 0) {
            return -1;
        }

        lba += n;
        count -= n;
        buffer = (const uint8_t *)buffer + (size_t)n * 512;
    }

    return 0;
}

int mbr_matches_boot_disk(const uint8_t *mbr) {
    if (!mbr || !boot_info) {
        return 0;
    }

    if (mbr[510] != 0x55 || mbr[511] != 0xAA) {
        return 0;
    }

    uint32_t signature = (uint32_t)mbr[0x1B8] | ((uint32_t)mbr[0x1B9] << 8) | ((uint32_t)mbr[0x1BA] << 16) | ((uint32_t)mbr[0x1BB] << 24);

    return signature == boot_info->mbr_signature;
}

void storage_init(void) {
    pci_scan();

    if (pci_nvme_found) {
        if (nvme_init() != 0) {
            log_error("NVMe: Initialization failed!\n");
        }
    }

    if (pci_ahci_controllers != NULL && ahci_init() == 0) {
        int boot_port = ahci_find_port();
        int disk_index = 0;

        ahci_device_info_t info;

        if (boot_port >= 0 &&
            ahci_get_device_info(boot_port, &info) == 0 &&
            info.sector_size == 512) {

            ahci_contexts[boot_port].controller = ahci_controllers;
            ahci_contexts[boot_port].port_ctx = ahci_get_port_context(ahci_controllers, (uint8_t)boot_port);
            ahci_contexts[boot_port].sector_count = info.sector_count;

            if (!ahci_contexts[boot_port].port_ctx) {
                log_error("AHCI: Boot port context not found!\n");
                return;
            }
            
            memset(&boot_disk, 0, sizeof(boot_disk));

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

        for (int p = 0; p < 32 && disk_index < 31; p++) {
            if (p == boot_port || !ahci_port_is_sata(p)) {
                continue;
            }

            if (ahci_get_device_info(p, &info) != 0 ||
                info.sector_size != 512) {
                continue;
            }

            ahci_disk_context_t *ctx = &ahci_contexts[p];

            ctx->controller = ahci_controllers;
            ctx->port_ctx = ahci_get_port_context(ahci_controllers, (uint8_t)p);
            ctx->sector_count = info.sector_count;

            if (!ctx->port_ctx) {
                continue;
            }

            int name_index = disk_index;

            ahci_disk_names[name_index][0] = 's';
            ahci_disk_names[name_index][1] = 'd';
            ahci_disk_names[name_index][2] = 'a' + name_index;
            ahci_disk_names[name_index][3] = '\0';

            block_device_t *disk = &extra_ahci_disks[disk_index];

            memset(disk, 0, sizeof(*disk));

            disk->name = ahci_disk_names[name_index];
            disk->sector_size = info.sector_size;
            disk->sector_count = info.sector_count;
            disk->type = BLOCK_DEVICE_AHCI;
            disk->read = ahci_block_read;
            disk->write = ahci_block_write;
            disk->ctx = ctx;

            if (block_device_register(disk) == 0) {
                g_use_ahci = 1;

                log_kernel("AHCI: Registered %s on port %d\n", disk->name, p);

                disk_index++;
            }
        }
    }
    
    if (pci_ide_found == 1) {
        ata_probe_channels();
        atapi_init();

        size_t drives = ata_channel_count * 2;
        ata_disk_context_t *ata_contexts = kcalloc(drives, sizeof(*ata_contexts));
        block_device_t *ata_disks = kcalloc(drives, sizeof(*ata_disks));
        char (*names)[5] = kcalloc(drives, sizeof(*names));

        if (!ata_contexts || !ata_disks || !names) {
            return;
        }

        for (size_t index = 0; index < drives; index++) {
            ata_disk_context_t *ctx = &ata_contexts[index];
            block_device_t *disk = &ata_disks[index];
            char *name = names[index];

            name[0] = 'h';
            name[1] = 'd';

            if (index < 26) {
                name[2] = 'a' + index;
            } else {
                name[2] = 'a' + index / 26 - 1;
                name[3] = 'a' + index % 26;
            }

            ctx->device.channel = ata_get_channel(index / 2);
            ctx->device.drive = index % 2;

            ata_device_info_t info;

            if (ata_get_device_info_for(&ctx->device, &info) != 0 || info.sector_size != 512) {
                continue;
            }

            disk->name = name;
            disk->sector_size = info.sector_size;
            disk->sector_count = info.sector_count;
            disk->type = BLOCK_DEVICE_ATA;
            disk->read = ata_block_read;
            disk->write = ata_block_write;
            disk->ctx = ctx;

            if (block_device_register(disk) == 0) {
                g_use_ata = 1;

                if (!boot_ata_device.channel) {
                    boot_ata_device = ctx->device;
                }

                log_kernel("ATA: Registered %s\n", disk->name);
            }

            uint8_t mbr[512];

            if (ata_read_device(&ctx->device, 0, 1, mbr) == 0 &&
                mbr_matches_boot_disk(mbr)) {
                boot_ata_device = ctx->device;
                log_kernel("ATA: Boot disk is %s\n", disk->name);
            }
        }
    }
}