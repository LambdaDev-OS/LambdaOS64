#include <vfs.h>
#include <block.h>
#include <devfs.h>
#include <string.h>
#include <stdint.h>

static block_device_t *g_block_devices = NULL;

int block_device_register(block_device_t *device) {
    if (!device || !device->name ||
        !device->read ||
        device->sector_size == 0 ||
        device->sector_count == 0) {
        return -1;
    }

    if (device->registered) {
        return -1;
    }

    if (block_device_find(device->name)) {
        return -1;
    }

    if (devfs_active) {
        if (!devfs_register_block_device(device->name, device)) {
            return -1;
        }
    }

    device->next = g_block_devices;
    g_block_devices = device;
    device->registered = true;

    return 0;
}

int block_device_unregister(block_device_t *device) {
    if (!device || !device->registered) {
        return -1;
    }

    block_device_t **link = &g_block_devices;

    while (*link && *link != device) {
        link = &(*link)->next;
    }

    if (!*link) {
        return -1;
    }

    *link = device->next;
    device->next = NULL;
    device->registered = false;

    return 0;
}

block_device_t *block_device_find(const char *name) {
    if (!name) {
        return NULL;
    }

    for (block_device_t *device = g_block_devices;
         device;
         device = device->next) {

        if (strcmp(device->name, name) == 0) {
            return device;
        }
    }

    return NULL;
}

block_device_t *block_device_get_list(void) {
    return g_block_devices;
}

int block_device_read(block_device_t *device, uint64_t lba, uint32_t count, void *buffer) {
    if (!device || !device->read || !buffer || count == 0) {
        return -1;
    }

    if (lba >= device->sector_count ||
        count > device->sector_count - lba) {
        return -1;
    }

    return device->read(device->ctx, lba, count, buffer);
}

int block_device_write(block_device_t *device, uint64_t lba, uint32_t count, const void *buffer) {
    if (!device || !device->write || !buffer || count == 0) {
        return -1;
    }

    if (lba >= device->sector_count ||
        count > device->sector_count - lba) {
        return -1;
    }

    return device->write(device->ctx, lba, count, buffer);
}

int devfs_read_blocks(vfs_node_t *node, uint64_t lba, uint32_t count, void *buffer) {
    block_device_t *device = devfs_get_block_device(node);

    return block_device_read(device, lba, count, buffer);
}

int devfs_write_blocks(vfs_node_t *node, uint64_t lba, uint32_t count, const void *buffer) {
    block_device_t *device = devfs_get_block_device(node);

    return block_device_write(device, lba, count, buffer);
}

static size_t block_vfs_read(vfs_node_t *node, void *buffer, size_t length) {
    if (!node || !buffer || length == 0) {
        return 0;
    }

    block_device_t *device = devfs_get_block_device(node);

    if (!device || device->sector_size == 0 ||
        length % device->sector_size != 0) {
        return 0;
    }

    uint64_t lba = node->read_offset / device->sector_size;
    uint64_t count = length / device->sector_size;

    if (count > UINT32_MAX ||
        block_device_read(device, lba, (uint32_t)count, buffer) != 0) {
        return 0;
    }

    node->read_offset += length;
    return length;
}

static size_t block_vfs_write(vfs_node_t *node, const void *buffer, size_t length) {
    if (!node || !buffer || length == 0) {
        return 0;
    }

    block_device_t *device = devfs_get_block_device(node);

    if (!device || device->sector_size == 0 ||
        length % device->sector_size != 0) {
        return 0;
    }

    uint64_t lba = node->write_offset / device->sector_size;
    uint64_t count = length / device->sector_size;

    if (count > UINT32_MAX ||
        block_device_write(device, lba, (uint32_t)count, buffer) != 0) {
        return 0;
    }

    node->write_offset += length;
    return length;
}

vfs_node_t *devfs_register_block_device(const char *name, block_device_t *block) {
    if (!name || !block) {
        return NULL;
    }

    return devfs_register_device(name, block_vfs_read, block_vfs_write, block);
}