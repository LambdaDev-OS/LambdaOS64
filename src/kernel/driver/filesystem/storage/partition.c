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

static uint64_t read_le(const uint8_t *p, int bytes) {
    uint64_t value = 0;

    for (int i = bytes - 1; i >= 0; i--) {
        value = (value << 8) | p[i];
    }

    return value;
}

static int partition_add(block_device_t *device, const char *device_name, uint64_t start, uint64_t count, uint32_t number, uint8_t type, bool bootable, uint32_t disk_signature) {
    if (count == 0 || start >= device->sector_count || count > device->sector_count - start) {
        log_error("Invalid partition %u\n", number);
        return 0;
    }

    partition_device_t *part = kmalloc(sizeof(*part));

    if (!part) {
        return 0;
    }

    memset(part, 0, sizeof(*part));

    part->parent = device;
    part->start_lba = start;
    part->sector_count = count;
    part->disk_signature = disk_signature;
    part->partition_type = type;
    part->partition_number = number;
    part->bootable = bootable;

    part->block.sector_size = device->sector_size;
    part->block.sector_count = count;
    part->block.read = partition_read;
    part->block.write = partition_write;
    part->block.ctx = part;

    char name[32];
    partition_make_name(name, sizeof(name), device_name, number);
    part->block.name = strdup(name);

    if (!part->block.name) {
        kfree(part);
        return 0;
    }

    part->filesystem = filesystem_detect(part);

    if (part->filesystem == FS_UNKNOWN) {
        part->filesystem = partition_detect_type(type);
    }

    if (!devfs_register_block_device(name, &part->block)) {
        log_error("Failed to register %s\n", name);
        kfree((void *)part->block.name);
        kfree(part);
        return 0;
    }

    part->next = g_partitions;
    g_partitions = part;

    return 1;
}

static int partition_scan_gpt(block_device_t *device, const char *device_name, uint32_t disk_signature) {
    uint8_t sector[512];

    if (device->read(device->ctx, 1, 1, sector) != 0 || memcmp(sector, "EFI PART", 8) != 0) {
        log_error("Invalid GPT on %s\n", device_name);
        return -1;
    }

    uint64_t table_lba = read_le(&sector[72], 8);
    uint32_t entries = (uint32_t)read_le(&sector[80], 4);
    uint32_t entry_size = (uint32_t)read_le(&sector[84], 4);

    if (entry_size < 128 || entry_size > 512 || 512 % entry_size != 0 || entries > 255) {
        log_error("Unsupported GPT on %s\n", device_name);
        return -1;
    }

    static const uint8_t unused[16] = {0};
    uint32_t per_sector = 512 / entry_size;
    int registered = 0;

    for (uint32_t i = 0; i < entries; i++) {
        if (i % per_sector == 0 &&
            device->read(device->ctx, table_lba + i / per_sector, 1, sector) != 0) {
            break;
        }

        uint8_t *entry = sector + (i % per_sector) * entry_size;

        if (memcmp(entry, unused, 16) == 0) {
            continue;
        }

        uint64_t first = read_le(&entry[32], 8);
        uint64_t last = read_le(&entry[40], 8);

        if (last < first) {
            continue;
        }

        registered += partition_add(device, device_name, first, last - first + 1, i + 1, 0, false, disk_signature);
    }

    return registered;
}

int partition_scan(block_device_t *device, const char *device_name) {
    if (!device || !device->read || !device_name || device->sector_size != 512) {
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

    for (int i = 0; i < MBR_PARTITION_COUNT; i++) {
        if (mbr->partitions[i].type == 0xEE) {
            return partition_scan_gpt(device, device_name, disk_signature);
        }
    }

    int registered = 0;

    for (int i = 0; i < MBR_PARTITION_COUNT; i++) {
        mbr_partition_entry_t *entry = &mbr->partitions[i];

        if (entry->type == 0 || entry->sector_count == 0) {
            continue;
        }

        registered += partition_add(device, device_name, entry->start_lba, entry->sector_count, i + 1, entry->type, entry->bootable == 0x80, disk_signature);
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

    if (!boot_info || boot_info->magic != 0x4B545959 || boot_info->mbr_signature == 0) {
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

    if (!g_boot_partition) {
        log_error("No boot disk found, not mounting any root!\n");
        return;
    }

    for (partition_device_t *part = g_partitions; part; part = part->next) {
        if (part->filesystem == FS_FAT32 && part->parent == g_boot_partition->parent) {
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