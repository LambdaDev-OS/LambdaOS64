#ifndef FAT32_H
#define FAT32_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <block.h>
#include <vfs.h>

#define FAT32_MAX_SLOTS 22
#define FAT32_SECTOR_SIZE 512

typedef struct {
    uint16_t bytes_per_sector;
    uint8_t sectors_per_cluster;
    uint16_t reserved_sectors;
    uint8_t fat_count;

    uint32_t total_sectors;
    uint32_t fat_size;
    uint32_t root_cluster;

    uint32_t fat_start;
    uint32_t data_start;
    uint32_t cluster_count;
} fat32_info_t;

typedef struct {
    uint32_t lba;
    uint16_t offset;
} fat32_slot_t;

typedef struct {
    block_device_t *block;
    fat32_info_t info;
} fat32_state_t;

extern filesystem_t fat32_fs;

bool fat32_mount(const char *device_path, const char *mount_path);

void fat32_populate_directory(vfs_node_t *node, uint32_t cluster);

#endif