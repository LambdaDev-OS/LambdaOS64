#ifndef FAT12_H
#define FAT12_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <block.h>
#include <vfs.h>

#define FAT12_SECTOR_SIZE 512

#define FAT12_EOC       0x0FF8
#define FAT12_BAD       0x0FF7
#define FAT12_MASK      0x0FFF
#define FAT12_LFN_MAX   255

typedef struct {
    uint16_t bytes_per_sector;
    uint8_t  sectors_per_cluster;

    uint16_t reserved_sectors;
    uint8_t  fat_count;

    uint16_t root_entry_count;
    uint32_t root_sectors;

    uint32_t total_sectors;
    uint32_t fat_size;

    uint32_t fat_start;
    uint32_t root_start;
    uint32_t data_start;

    uint32_t cluster_count;
} fat12_info_t;

typedef struct {
    block_device_t *block;
    fat12_info_t info;
} fat12_state_t;

extern filesystem_t fat12_fs;

bool fat12_mount(const char *device_path, const char *mount_path);

void fat12_populate_directory(vfs_node_t *node, uint32_t cluster);

#endif