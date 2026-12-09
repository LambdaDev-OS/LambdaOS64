#ifndef BLOCK_H
#define BLOCK_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

typedef struct block_device {
    const char *name;

    uint32_t sector_size;
    uint64_t sector_count;

    int (*read)(void *ctx, uint64_t lba, uint32_t count, void *buffer);
    int (*write)(void *ctx, uint64_t lba, uint32_t count, const void *buffer);

    void *ctx;
} block_device_t;

#endif
