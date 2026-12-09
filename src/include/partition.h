#ifndef PARTITION_H
#define PARTITION_H

#include <block.h>

#define MBR_SIGNATURE 0xAA55
#define MBR_PARTITION_COUNT 4

typedef struct __attribute__((packed)) {
    uint8_t bootable;

    uint8_t start_head;
    uint8_t start_sector;
    uint8_t start_cylinder;

    uint8_t type;

    uint8_t end_head;
    uint8_t end_sector;
    uint8_t end_cylinder;

    uint32_t start_lba;
    uint32_t sector_count;
} mbr_partition_entry_t;

typedef struct __attribute__((packed)) {
    uint8_t boot_code[440];
    uint32_t disk_signature;
    uint16_t reserved;

    mbr_partition_entry_t partitions[4];

    uint16_t signature;
} mbr_t;

typedef enum {
    FS_UNKNOWN = 0,
    FS_FAT12,
    FS_FAT16,
    FS_FAT32,
    FS_EXT2,
    FS_EXT3,
    FS_EXT4,
    FS_EXFAT
} filesystem_type_t;

typedef struct partition_device {
    block_device_t *parent;
    block_device_t block;

    uint64_t start_lba;
    uint64_t sector_count;

    uint32_t disk_signature;

    uint8_t partition_type;
    uint8_t partition_number;

    bool bootable;

    filesystem_type_t filesystem;

    struct partition_device *next;
} partition_device_t;

int partition_scan(block_device_t *device, const char *device_name);

void partition_mark_boot(void);
void partition_mark_root(void);

partition_device_t *partition_get_boot(void);
partition_device_t *partition_get_root(void);
partition_device_t *partition_get_list(void);

extern partition_device_t *g_root_partition;
extern partition_device_t *g_boot_partition;

#endif
