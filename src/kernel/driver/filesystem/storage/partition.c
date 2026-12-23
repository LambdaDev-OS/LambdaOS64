#include <storage.h>
#include <partition.h>
#include <block.h>
#include <devfs.h>
#include <heap.h>
#include <stddef.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include <kprint.h>
#include <bootinfo.h>
#include <fs_detect.h>

static partition_device_t *g_partitions = NULL;

partition_device_t *g_boot_partition = NULL;
partition_device_t *g_root_partition = NULL;

static void partition_make_name(char *buffer, size_t size, const char *device, unsigned int number) {
    if (!buffer || !device || size == 0) {
        return;
    }

    size_t len = strlen(device);

    int needs_p = len > 0 && device[len - 1] >= '0' && device[len - 1] <= '9';

    snprintf(buffer, size, needs_p ? "%sp%u" : "%s%u", device, number);
}

static int partition_read(void *ctx, uint64_t lba, uint32_t count, void *buffer) {
    partition_device_t *part = ctx;

    if (!part || !part->parent || !part->parent->read) {
        return -1;
    }

    if (!buffer || count == 0) {
        return -1;
    }

    if (lba >= part->sector_count || count > part->sector_count - lba) {
        return -1;
    }

    return part->parent->read(part->parent->ctx, part->start_lba + lba, count, buffer);
}

static int partition_write(void *ctx, uint64_t lba, uint32_t count, const void *buffer) {
    partition_device_t *part = ctx;

    if (!part || !part->parent || !part->parent->write) {
        return -1;
    }

    if (!buffer || count == 0) {
        return -1;
    }

    if (lba >= part->sector_count || count > part->sector_count - lba) {
        return -1;
    }

    return part->parent->write(part->parent->ctx, part->start_lba + lba, count, buffer);
}

static filesystem_type_t partition_detect_type(uint8_t type) {
    switch (type) {
        case 0x01:
            return FS_FAT12;

        case 0x04:
        case 0x06:
        case 0x0E:
            return FS_FAT16;

        case 0x0B:
        case 0x0C:
            return FS_FAT32;

        case 0x83:
            return FS_UNKNOWN;

        default:
            return FS_UNKNOWN;
    }
}

int partition_scan(block_device_t *device, const char *device_name) {
    if (!device || !device->read || !device_name) {
        return -1;
    }

    if (device->sector_size != 512) {
        return -1;
    }

    uint8_t sector[512];

    if (device->read(device->ctx, 0, 1, sector) != 0) {
        log_error("Failed to read MBR\n");
        return -1;
    }

    mbr_t *mbr = (mbr_t *)sector;

    if (mbr->signature != MBR_SIGNATURE) {
        log_error("Invalid MBR on %s\n", device_name);
        return -1;
    }

    uint32_t disk_signature = mbr->disk_signature;

    log_kernel("Scanning %s\n", device_name);

    int registered = 0;

    for (int i = 0; i < MBR_PARTITION_COUNT; i++) {
        mbr_partition_entry_t *entry = &mbr->partitions[i];

        if (entry->type == 0 || entry->sector_count == 0) {
            continue;
        }

        uint64_t start = entry->start_lba;
        uint64_t count = entry->sector_count;
        uint64_t end = start + count;

        if (start >= device->sector_count || count > device->sector_count - start) {
            log_error("Invalid partition %d\n", i + 1);
            continue;
        }

        partition_device_t *part = kmalloc(sizeof(partition_device_t));

        if (!part) {
            continue;
        }

        memset(part, 0, sizeof(partition_device_t));

        part->parent = device;
        part->start_lba = start;
        part->sector_count = count;
        part->disk_signature = disk_signature;
        part->next = NULL;
        part->partition_type = entry->type;
        part->partition_number = i + 1;
        part->bootable = entry->bootable == 0x80;

        part->filesystem = partition_detect_type(entry->type);

        part->block.name = NULL;
        part->block.sector_size = device->sector_size;
        part->block.sector_count = count;

        part->block.read = partition_read;
        part->block.write = partition_write;
        part->block.ctx = part;

        char name[32];

        partition_make_name(name, sizeof(name), device_name, i + 1);

        part->block.name = strdup(name);

        if (!part->block.name) {
            kfree(part);
            continue;
        }

        if (!devfs_register_block_device(name, &part->block)) {
            log_error("Failed to register %s\n", name);

            kfree((void *)part->block.name);
            kfree(part);
            continue;
        }

        part->next = g_partitions;
        g_partitions = part;

        registered++;
    }

    return registered;
}

static bool partition_read_label(partition_device_t *part, char label[12]) {
    uint8_t sector[512];

    if (!part->block.read(&part->block, 0, 1, sector)) {
        return false;
    }

    memcpy(label, &sector[71], 11);
    
    label[11] = '\0';

    for (int i = 10; i >= 0 && label[i] == ' '; i--) {
        label[i] = '\0';
    }

    return true;
}

void partition_mark_boot(void) {
    g_boot_partition = NULL;

    if (!boot_info || boot_info->magic != 0x4B545959) {
        return;
    }

    for (partition_device_t *part = g_partitions; part; part = part->next) {
        if (part->start_lba == boot_info->boot_partition_lba && part->disk_signature == boot_info->mbr_signature) {
            g_boot_partition = part;
            log_kernel("Boot partition marked: %s -> %s\n", part->block.name, filesystem_get_name(part->filesystem));
            return;
        }
    }

    log_error("Boot partition not found!\n");
}

void partition_mark_root(void) {
    g_root_partition = NULL;

    for (partition_device_t *part = g_partitions; part; part = part->next) {
        if (part->filesystem == FS_FAT32) {
            g_root_partition = part;

            log_kernel("Root partition marked: %s -> %s\n", part->block.name, filesystem_get_name(part->filesystem));
            return;
        }
    }

    log_error("FAT32 root partition not found!\n");
}

partition_device_t *partition_get_boot(void) {
    return g_boot_partition;
}

partition_device_t *partition_get_root(void) {
    return g_root_partition;
}

partition_device_t *partition_get_list(void) {
    return g_partitions;
}