#include <vfs.h>
#include <block.h>
#include <devfs.h>

int devfs_read_blocks(vfs_node_t *node, uint64_t lba, uint32_t count, void *buffer) {
    if (!node || !buffer || count == 0) {
        return -1;
    }

    devfs_device_t *device = (devfs_device_t*)node->internal;

    if (!device) {
        return -1;
    }

    block_device_t *block = (block_device_t*)device->private_data;

    if (!block || !block->read) {
        return -1;
    }

    if (lba >= block->sector_count || count > block->sector_count - lba) {
        return -1;
    }

    return block->read(block->ctx, lba, count, buffer);
}

int devfs_write_blocks(vfs_node_t *node, uint64_t lba, uint32_t count, const void *buffer) {
    if (!node || !buffer || count == 0) {
        return -1;
    }

    devfs_device_t *device = (devfs_device_t*)node->internal;

    if (!device) {
        return -1;
    }

    block_device_t *block = (block_device_t*)device->private_data;

    if (!block || !block->write) {
        return -1;
    }

    if (lba >= block->sector_count || count > block->sector_count - lba) {
        return -1;
    }

    return block->write(block->ctx, lba, count, buffer);
}

vfs_node_t *devfs_register_block_device(const char *name, block_device_t *block) {
    if (!name || !block) {
        return NULL;
    }

    return devfs_register_device(name, NULL, NULL, block);
}

block_device_t *devfs_get_block_device(vfs_node_t *node) {
    if (!node || node->fs != &devfs || !node->internal) {
        return NULL;
    }

    devfs_device_t *device = (devfs_device_t*)node->internal;

    return (block_device_t*)device->private_data;
}