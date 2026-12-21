#ifndef BLOCK_H
#define BLOCK_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#define BLOCK_DEVICE_NAME_MAX 32

typedef enum {
    BLOCK_DEVICE_UNKNOWN = 0,
    BLOCK_DEVICE_ATA,
    BLOCK_DEVICE_AHCI,
    BLOCK_DEVICE_NVME,
    BLOCK_DEVICE_USB,
    BLOCK_DEVICE_ATAPI
} block_device_type_t;

typedef struct block_device {
    const char *name;

    uint32_t sector_size;
    uint64_t sector_count;

    block_device_type_t type;

    int (*read)(void *ctx, uint64_t lba, uint32_t count, void *buffer);
    int (*write)(void *ctx, uint64_t lba, uint32_t count, const void *buffer);

    void *ctx;

    bool registered;
    struct block_device *next;
} block_device_t;

int block_device_register(block_device_t *device);
int block_device_unregister(block_device_t *device);
int block_device_read(block_device_t *device, uint64_t lba, uint32_t count, void *buffer);
int block_device_write(block_device_t *device, uint64_t lba, uint32_t count, const void *buffer);

block_device_t *block_device_find(const char *name);
block_device_t *block_device_get_list(void);

#endif
