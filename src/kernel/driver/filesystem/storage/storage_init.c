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

static ahci_port_context_t *ahci_get_port_context(uint32_t index) {
    for (ahci_controller_t *c = ahci_controllers; c; c = c->next) {
        for (ahci_port_context_t *p = c->ports; p; p = p->next) {
            if (p->index == index) {
                return p;
            }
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

        if (ahci_read(disk->port_ctx->index, lba, n, buffer) != 0) {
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

        if (ahci_write(disk->port_ctx->index, lba, n, buffer) != 0) {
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

    if (pci_ahci_controllers != NULL && ahci_init() == 0 && ahci_port_count > 0) {
        int boot_port = ahci_find_port();
        int disk_index = (boot_port >= 0) ? 1 : 0;

        ahci_disk_context_t *contexts = kcalloc(ahci_port_count, sizeof(*contexts));
        block_device_t *disks = kcalloc(ahci_port_count, sizeof(*disks));
        char (*names)[5] = kcalloc(ahci_port_count, sizeof(*names));

        if (!contexts || !disks || !names) {
            return;
        }

        for (uint32_t p = 0; p < ahci_port_count; p++) {
            ahci_port_context_t *port_ctx = ahci_get_port_context(p);

            if (!port_ctx || !port_ctx->controller) {
                continue;
            }

            uint8_t irq = port_ctx->controller->irq_line;

            if (irq < 3 || irq > 15) {
                log_error("AHCI: Skipping port %u: No usable IRQ!\n", p);
                continue;
            }

            ahci_device_info_t info;

            if (ahci_get_device_info(p, &info) != 0 || info.sector_size != 512) {
                continue;
            }

            int index = ((int)p == boot_port) ? 0 : disk_index++;
            char *name = names[p];

            name[0] = 's';
            name[1] = 'd';

            if (index < 26) {
                name[2] = 'a' + index;
            } else {
                name[2] = 'a' + index / 26 - 1;
                name[3] = 'a' + index % 26;
            }

            contexts[p].port_ctx = port_ctx;
            contexts[p].controller = port_ctx->controller;
            contexts[p].sector_count = info.sector_count;

            block_device_t *disk = &disks[p];

            disk->name = name;
            disk->sector_size = info.sector_size;
            disk->sector_count = info.sector_count;
            disk->type = BLOCK_DEVICE_AHCI;
            disk->read = ahci_block_read;
            disk->write = ahci_block_write;
            disk->ctx = &contexts[p];

            if (block_device_register(disk) == 0) {
                g_use_ahci = 1;

                if ((int)p == boot_port || ahci_disk_port < 0) {
                    port = p;
                    ahci_disk_port = p;
                }

                log_kernel("AHCI: Registered %s\n", disk->name);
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