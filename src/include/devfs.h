// sudo remove eu chat control

#ifndef DEVFS_H
#define DEVFS_H

#include <block.h>
#include <vfs.h>
#include <stddef.h>

typedef struct devfs_device {
    size_t (*read)(vfs_node_t* node, void* buf, size_t len);
    size_t (*write)(vfs_node_t* node, const void* buf, size_t len);

    void *private_data;
} devfs_device_t;

typedef struct {
    int dummy;
} devfs_state_t;

extern filesystem_t devfs;

void devfs_init(void);

int devfs_read_blocks(vfs_node_t *node, uint64_t lba, uint32_t count, void *buffer);
int devfs_write_blocks(vfs_node_t *node, uint64_t lba, uint32_t count, const void *buffer);

extern bool devfs_active;

block_device_t *devfs_get_block_device(vfs_node_t *node);

vfs_node_t *devfs_register_device(const char* name, size_t (*read)(vfs_node_t* node, void* buf, size_t len), size_t (*write)(vfs_node_t* node, const void* buf, size_t len), void *private_data);
vfs_node_t *devfs_register_block_device(const char *name, block_device_t *block);

#endif