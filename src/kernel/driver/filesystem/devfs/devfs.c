#include "rom.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <vfs.h>
#include <kprint.h>
#include <colors.h>
#include <stdlib.h>
#include <string.h>
#include <devfs.h>
#include <keyboard.h>
#include <tty.h>
#include <devfs.h>
#include <ahci.h>
#include <storage.h>
#include <ata.h>
#include <heap.h>
#include <block.h>
#include <partition.h>
#include <fb.h>
#include <fs_detect.h>
#include <bootinfo.h>

bool devfs_active = false;

static devfs_state_t devfs_state;

extern block_device_t rom_disk;

static void *devfs_mount(void) {
    return &devfs_state;
}

static void devfs_load_children(vfs_node_t *node) {
    (void)node;
}

static vfs_node_t *devfs_create_file(vfs_node_t* dir, const char* name) {
    if (!dir || !dir->is_dir || !name) {
        return NULL;
    }

    vfs_node_t *node = kmalloc(sizeof(vfs_node_t));

    if (!node) {
        return NULL;
    }

    memset(node, 0, sizeof(vfs_node_t));

    node->name = strdup(name);

    if (!node->name) {
        kfree(node);
        return NULL;
    }

    node->is_dir = false;
    node->parent = dir;
    node->fs = &devfs;

    node->next = dir->children;
    dir->children = node;

    return node;
}

static vfs_node_t *devfs_register_device_at(vfs_node_t *dir, const char *name, size_t (*read)(vfs_node_t *, void *, size_t), size_t (*write)(vfs_node_t *, const void *, size_t), void *private_data) {
    if (!dir || !dir->is_dir || !name) {
        return NULL;
    }

    devfs_device_t *device = kmalloc(sizeof(devfs_device_t));

    if (!device) {
        return NULL;
    }

    device->read = read;
    device->write = write;
    device->private_data = private_data;

    vfs_node_t *node = devfs_create_file(dir, name);

    if (!node) {
        kfree(device);
        return NULL;
    }

    node->internal = device;

    return node;
}

static vfs_node_t *devfs_create_dir(vfs_node_t *dir, const char *name) {
    if (!dir || !dir->is_dir || !name) {
        return NULL;
    }

    vfs_node_t *node = kmalloc(sizeof(vfs_node_t));

    if (!node) {
        return NULL;
    }

    memset(node, 0, sizeof(vfs_node_t));

    node->name = strdup(name);

    if (!node->name) {
        kfree(node);
        return NULL;
    }

    node->is_dir = true;
    node->parent = dir;
    node->fs = &devfs;

    node->next = dir->children;
    dir->children = node;

    return node;
}

static size_t devfs_read(vfs_node_t *node, void *buf, size_t len) {
    if (!node || !node->internal) {
        return 0;
    }

    devfs_device_t *device = (devfs_device_t*)node->internal;

    if (!device->read) {
        return 0;
    }

    return device->read(node, buf, len);
}

static size_t devfs_write(vfs_node_t *node, const void *buf, size_t len) {
    if (!node || !node->internal) {
        return 0;
    }

    devfs_device_t *device = (devfs_device_t*)node->internal;

    if (!device->write) {
        return 0;
    }

    return device->write(node, buf, len);
}

static bool devfs_delete(vfs_node_t *node) {
    if (!node) {
        return false;
    }

    devfs_device_t *device = (devfs_device_t *)node->internal;

    if (device) {
        kfree(device);
        node->internal = NULL;
    }

    return true;
}

static size_t devnull_read(vfs_node_t *node, void *buf, size_t len) {
    (void)node;
    (void)buf;
    (void)len;

    return 0;
}

static size_t devnull_write(vfs_node_t *node, const void *buf, size_t len) {
    (void)node;
    (void)buf;

    return len;
}

static size_t devzero_read(vfs_node_t *node, void *buf, size_t len) {
    (void)node;

    if (!buf) {
        return 0;
    }

    memset(buf, 0, len);
    return len;
}

static size_t devzero_write(vfs_node_t *node, const void *buf, size_t len) {
    (void)node;
    (void)buf;

    return len;
}

vfs_node_t *devfs_register_device(const char *name, size_t (*read)(vfs_node_t *, void *, size_t), size_t (*write)(vfs_node_t *, const void *, size_t), void *private_data) {
    vfs_node_t *root = vfs_resolve_path("/dev");

    if (!root || root->fs != &devfs) {
        return NULL;
    }

    return devfs_register_device_at(root, name, read, write, private_data);
}

block_device_t *devfs_get_block_device(vfs_node_t *node) {
    if (!node || node->fs != &devfs || !node->internal) {
        return NULL;
    }

    devfs_device_t *device = (devfs_device_t *)node->internal;

    return (block_device_t *)device->private_data;
}

void devfs_init(void) {
    memset(&devfs_state, 0, sizeof(devfs_state));

    devfs_register_device("null", devnull_read, devnull_write, NULL);
    devfs_register_device("zero", devzero_read, devzero_write, NULL);

    fb_device_init();

    devfs_register_device("fb0", fb_device_read, fb_device_write, &fb_device);

    tty_init();

    rom_init();

    if (rom_disk.sector_count > 0) {
        devfs_register_block_device("sr0", &rom_disk);

        int found = partition_scan(&rom_disk, "sr0");

        log_kernel("ROM: Found %d partitions!\n", found);
    }

    for (block_device_t *disk = block_device_get_list(); disk; disk = disk->next) {
        if (!devfs_register_block_device(disk->name, disk)) {
            log_error("DevFS: Failed to register %s!\n", disk->name);
            continue;
        }

        log_kernel("DevFS: Registered %s\n", disk->name);

        int found = partition_scan(disk, disk->name);

        log_kernel("%s: Found %d partitions!\n", disk->name, found);
    }

    partition_mark_boot();
    partition_mark_root();

    filesystem_detect_all();

    devfs_active = true;
}

static void devfs_umount(void *internal) {
    (void)internal;

    memset(&devfs_state, 0, sizeof(devfs_state));
}

filesystem_t devfs = {
    .name = "devfs",

    .mount = devfs_mount,
    .umount = devfs_umount,
    .load_children = devfs_load_children,

    .create_file = devfs_create_file,
    .create_dir = devfs_create_dir,

    .read = devfs_read,
    .write = devfs_write,

    .delete = devfs_delete
};