#include <block.h>
#include <fat12.h>
#include <devfs.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <vfs.h>
#include <heap.h>
#include <stdlib.h>
#include <string.h>
#include <kprint.h>

#define FAT12_EOC       0x0FF8
#define FAT12_BAD       0x0FF7
#define FAT12_MASK      0x0FFF
#define FAT12_LFN_MAX   255

static char fat12_lfn_name[FAT12_LFN_MAX + 1];

static void fat12_lfn_reset(void) {
    memset(fat12_lfn_name, 0, sizeof(fat12_lfn_name));
}

static uint16_t read16(const uint8_t *p) {
    return p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t read32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool fat12_read_sector(block_device_t *block, uint32_t lba, void *buffer) {
    if (!block || !block->read || !buffer) {
        return false;
    }

    if (lba >= block->sector_count) {
        return false;
    }

    return block->read(block->ctx, lba, 1, buffer) == 0;
}

static bool fat12_write_sector(block_device_t *block, uint32_t lba, const void *buffer) {
    if (!block || !block->write || !buffer) {
        return false;
    }

    if (lba >= block->sector_count) {
        return false;
    }

    return block->write(block->ctx, lba, 1, (void *)buffer) == 0;
}

static fat12_state_t *fat12_get_state(vfs_node_t *node) {
    while (node) {
        if (node->fs == &fat12_fs && node->internal) {
            return (fat12_state_t *)node->internal;
        }

        node = node->parent;
    }

    return NULL;
}

static uint32_t fat12_next_cluster(fat12_state_t *state, uint32_t cluster) {
    uint8_t sector[FAT12_SECTOR_SIZE];
    uint32_t fat_offset = cluster + cluster / 2;
    uint32_t fat_sector = state->info.fat_start + fat_offset / FAT12_SECTOR_SIZE;
    uint32_t offset = fat_offset % FAT12_SECTOR_SIZE;

    if (!fat12_read_sector(state->block, fat_sector, sector)) {
        return 0;
    }

    uint16_t value = sector[offset];

    if (offset == FAT12_SECTOR_SIZE - 1) {
        uint8_t next_sector[FAT12_SECTOR_SIZE];

        if (!fat12_read_sector(state->block, fat_sector + 1, next_sector)) {
            return 0;
        }

        value |= (uint16_t)next_sector[0] << 8;
    } else {
        value |= (uint16_t)sector[offset + 1] << 8;
    }

    uint32_t next;

    if (cluster & 1) {
        next = value >> 4;
    } else {
        next = value & FAT12_MASK;
    }

    if (next >= FAT12_EOC || next == FAT12_BAD) {
        return 0;
    }

    if (next < 2 || next >= state->info.cluster_count + 2) {
        return 0;
    }

    return next;
}

static bool fat12_set_cluster(fat12_state_t *state, uint32_t cluster, uint16_t value) {
    uint32_t fat_offset = cluster + cluster / 2;
    uint32_t fat_sector = state->info.fat_start + fat_offset / FAT12_SECTOR_SIZE;
    uint32_t offset = fat_offset % FAT12_SECTOR_SIZE;
    uint8_t sector[FAT12_SECTOR_SIZE];

    if (!fat12_read_sector(state->block, fat_sector, sector)) {
        return false;
    }

    if (offset == FAT12_SECTOR_SIZE - 1) {
        uint8_t next_sector[FAT12_SECTOR_SIZE];

        if (!fat12_read_sector(state->block, fat_sector + 1, next_sector)) {
            return false;
        }

        if (cluster & 1) {
            sector[offset] = (sector[offset] & 0x0F) | ((value << 4) & 0xF0);
            next_sector[0] = value >> 4;
        } else {
            sector[offset] = value & 0xFF;
            next_sector[0] = (next_sector[0] & 0xF0) | ((value >> 8) & 0x0F);
        }

        if (!fat12_write_sector(state->block, fat_sector, sector)) {
            return false;
        }

        if (!fat12_write_sector(state->block, fat_sector + 1, next_sector)) {
            return false;
        }
    } else {
        if (cluster & 1) {
            sector[offset] = (sector[offset] & 0x0F) | ((value << 4) & 0xF0);
            sector[offset + 1] = value >> 4;
        } else {
            sector[offset] = value & 0xFF;
            sector[offset + 1] = (sector[offset + 1] & 0xF0) | ((value >> 8) & 0x0F);
        }

        if (!fat12_write_sector(state->block, fat_sector, sector)) {
            return false;
        }
    }

    return true;
}

static uint32_t fat12_cluster_sector(fat12_state_t *state, uint32_t cluster) {
    return state->info.data_start + (cluster - 2) * state->info.sectors_per_cluster;
}

static bool fat12_read_cluster(fat12_state_t *state, uint32_t cluster, void *buffer) {
    if (cluster < 2 || cluster >= state->info.cluster_count + 2) {
        return false;
    }

    uint32_t first_sector = fat12_cluster_sector(state, cluster);
    uint8_t *out = buffer;

    for (uint32_t i = 0; i < state->info.sectors_per_cluster; i++) {

        if (!fat12_read_sector(state->block, first_sector + i, out + i * FAT12_SECTOR_SIZE)) {
            return false;
        }
    }

    return true;
}

static bool fat12_write_cluster(fat12_state_t *state, uint32_t cluster, const void *buffer) {
    if (cluster < 2 || cluster >= state->info.cluster_count + 2) {
        return false;
    }

    uint32_t first_sector = fat12_cluster_sector(state, cluster);

    const uint8_t *in = buffer;

    for (uint32_t i = 0; i < state->info.sectors_per_cluster; i++) {

        if (!fat12_write_sector(state->block, first_sector + i, in + i * FAT12_SECTOR_SIZE))
            return false;
    }

    return true;
}

static uint32_t fat12_allocate_cluster(fat12_state_t *state) {
    uint8_t sector[FAT12_SECTOR_SIZE];

    for (uint32_t cluster = 2; cluster < state->info.cluster_count + 2; cluster++) {

        uint32_t fat_offset = cluster + cluster / 2;
        uint32_t fat_sector = state->info.fat_start + fat_offset / FAT12_SECTOR_SIZE;
        uint32_t offset = fat_offset % FAT12_SECTOR_SIZE;

        if (!fat12_read_sector(state->block, fat_sector, sector)) {
            return 0;
        }

        uint16_t value = sector[offset];

        if (offset == FAT12_SECTOR_SIZE - 1) {
            uint8_t next[FAT12_SECTOR_SIZE];

            if (!fat12_read_sector(state->block, fat_sector + 1, next))
                return 0;

            value |= (uint16_t)next[0] << 8;
        } else {
            value |= (uint16_t)sector[offset + 1] << 8;
        }

        value = (cluster & 1) ? (value >> 4) : (value & FAT12_MASK);

        if (value == 0) {
            if (!fat12_set_cluster(state, cluster, FAT12_MASK)) {
                return 0;
            }

            size_t cluster_size = state->info.sectors_per_cluster * FAT12_SECTOR_SIZE;
            uint8_t *zero = kmalloc(cluster_size);

            if (!zero) {
                return 0;
            }

            memset(zero, 0, cluster_size);

            bool ok = fat12_write_cluster(state, cluster, zero);

            kfree(zero);

            return ok ? cluster : 0;
        }
    }

    return 0;
}

static void fat12_lfn_read_entry(uint8_t *entry) {
    static const uint8_t offsets[] = {
        1, 3, 5, 7, 9,
        14, 16, 18, 20, 22, 24,
        28, 30
    };

    uint8_t sequence = entry[0] & 0x1F;

    if (!sequence) {
        return;
    }

    size_t base = (sequence - 1) * 13;

    if (base >= FAT12_LFN_MAX) {
        return;
    }

    for (size_t i = 0; i < 13; i++) {
        uint16_t c = read16(&entry[offsets[i]]);

        if (c == 0 || c == 0xFFFF) {
            break;
        }

        if (base + i >= FAT12_LFN_MAX) {
            break;
        }

        fat12_lfn_name[base + i] = (c < 0x80) ? (char)c : '?';
    }
}

static void fat12_add_entry(vfs_node_t *dir, const uint8_t *entry, const char *long_name) {
    if (entry[0] == 0xE5 || entry[0] == 0x00) {
        return;
    }

    uint8_t attributes = entry[11];

    if (attributes == 0x0F || (attributes & 0x08)) {
        return;
    }

    char name[256];

    if (long_name && long_name[0]) {
        strncpy(name, long_name, sizeof(name) - 1);
        name[sizeof(name) - 1] = '\0';
    } else {
        size_t pos = 0;

        for (int i = 0; i < 8 && entry[i] != ' '; i++) {
            name[pos++] = entry[i];
        }

        bool has_extension = false;

        for (int i = 8; i < 11; i++) {
            if (entry[i] != ' ') {
                has_extension = true;
            }
        }

        if (has_extension) {
            name[pos++] = '.';

            for (int i = 8; i < 11 && entry[i] != ' '; i++) {
                name[pos++] = entry[i];
            }
        }

        name[pos] = '\0';
    }

    if (!strcmp(name, ".") || !strcmp(name, "..")) {
        return;
    }

    vfs_node_t *new_node = kmalloc(sizeof(vfs_node_t));

    if (!new_node) {
        return;
    }

    memset(new_node, 0, sizeof(vfs_node_t));

    new_node->name = strdup(name);

    if (!new_node->name) {
        kfree(new_node);
        return;
    }

    uint32_t cluster_high = read16(&entry[20]);
    uint32_t cluster_low = read16(&entry[26]);

    new_node->cluster = (cluster_high << 16) | cluster_low;
    new_node->size = read32(&entry[28]);
    new_node->is_dir = (attributes & 0x10) != 0;
    new_node->parent = dir;
    new_node->fs = &fat12_fs;
    new_node->next = dir->children;
    dir->children = new_node;
}

static size_t fat12_read(vfs_node_t *node, void *buffer, size_t length) {
    if (!node || !buffer || node->is_dir) {
        return 0;
    }

    fat12_state_t *state = fat12_get_state(node);

    if (!state || node->read_offset >= node->size) {
        return 0;
    }

    if (length > node->size - node->read_offset) {
        length = node->size - node->read_offset;
    }

    uint32_t cluster_size = state->info.sectors_per_cluster * FAT12_SECTOR_SIZE;
    uint8_t sector[FAT12_SECTOR_SIZE];
    size_t total_read = 0;

    while (total_read < length) {
        uint64_t file_offset = node->read_offset;
        uint32_t cluster_index = file_offset / cluster_size;
        uint32_t cluster = node->cluster;

        if (cluster < 2) {
            break;
        }

        for (uint32_t i = 0; i < cluster_index; i++) {
            cluster = fat12_next_cluster(state, cluster);

            if (!cluster) {
                return total_read;
            }
        }

        uint32_t offset_in_cluster = file_offset % cluster_size;
        uint32_t sector_index = offset_in_cluster / FAT12_SECTOR_SIZE;
        uint32_t sector_offset = offset_in_cluster % FAT12_SECTOR_SIZE;
        uint32_t lba = fat12_cluster_sector(state, cluster) + sector_index;

        if (!fat12_read_sector(state->block, lba, sector)) {
            break;
        }

        size_t available = FAT12_SECTOR_SIZE - sector_offset;
        size_t remaining = length - total_read;
        size_t amount = available < remaining ? available : remaining;

        memcpy((uint8_t *)buffer + total_read, sector + sector_offset, amount);

        total_read += amount;
        node->read_offset += amount;
    }

    return total_read;
}

static void fat12_lfn_reset_and_load(vfs_node_t *node, uint8_t *buffer, size_t size) {
    fat12_lfn_reset();

    for (size_t offset = 0; offset + 32 <= size; offset += 32) {
        uint8_t *entry = &buffer[offset];

        if (entry[0] == 0x00) {
            break;
        }

        if (entry[0] == 0xE5) {
            fat12_lfn_reset();
            continue;
        }

        if (entry[11] == 0x0F) {
            fat12_lfn_read_entry(entry);
            continue;
        }

        if (entry[11] & 0x08) {
            fat12_lfn_reset();
            continue;
        }

        fat12_add_entry(node, entry, fat12_lfn_name[0] ? fat12_lfn_name : NULL);

        fat12_lfn_reset();
    }
}

static void fat12_populate_root(vfs_node_t *node) {
    fat12_state_t *state = fat12_get_state(node);

    if (!state) {
        return;
    }

    uint8_t sector[FAT12_SECTOR_SIZE];

    uint32_t current = state->info.root_start;
    uint32_t remaining = state->info.root_entry_count;

    fat12_lfn_reset();

    while (remaining) {
        if (!fat12_read_sector(state->block, current++, sector)) {
            break;
        }

        for (size_t offset = 0; offset + 32 <= FAT12_SECTOR_SIZE && remaining; offset += 32, remaining--) {

            uint8_t *entry = &sector[offset];

            if (entry[0] == 0x00)
                return;

            if (entry[0] == 0xE5) {
                fat12_lfn_reset();
                continue;
            }

            if (entry[11] == 0x0F) {
                fat12_lfn_read_entry(entry);
                continue;
            }

            if (entry[11] & 0x08) {
                fat12_lfn_reset();
                continue;
            }

            fat12_add_entry(node, entry, fat12_lfn_name[0] ? fat12_lfn_name : NULL);
            fat12_lfn_reset();
        }
    }
}

void fat12_populate_directory(vfs_node_t *node, uint32_t cluster) {
    if (!node || !node->is_dir) {
        return;
    }

    fat12_state_t *state = fat12_get_state(node);

    if (!state) {
        return;
    }

    if (cluster < 2 || cluster >= state->info.cluster_count + 2) {
        return;
    }

    uint32_t current_cluster = cluster;
    size_t cluster_size = state->info.sectors_per_cluster * FAT12_SECTOR_SIZE;
    uint8_t *buffer = kmalloc(cluster_size);

    if (!buffer) {
        return;
    }

    fat12_lfn_reset();

    for (uint32_t count = 0; count < state->info.cluster_count; count++) {

        if (!fat12_read_cluster(state, current_cluster, buffer)) {
            break;
        }

        bool finished = false;

        for (size_t offset = 0; offset + 32 <= cluster_size; offset += 32) {

            uint8_t *entry = &buffer[offset];

            if (entry[0] == 0x00) {
                finished = true;
                break;
            }

            if (entry[0] == 0xE5) {
                fat12_lfn_reset();
                continue;
            }

            if (entry[11] == 0x0F) {
                fat12_lfn_read_entry(entry);
                continue;
            }

            if (entry[11] & 0x08) {
                fat12_lfn_reset();
                continue;
            }

            fat12_add_entry(node, entry, fat12_lfn_name[0] ? fat12_lfn_name : NULL);

            fat12_lfn_reset();
        }

        if (finished) {
            break;
        }

        uint32_t next = fat12_next_cluster(state, current_cluster);

        if (!next) {
            break;
        }

        current_cluster = next;
    }

    kfree(buffer);
}

static void fat12_load_children(vfs_node_t *node) {
    if (!node || !node->is_dir || node->children_loaded) {
        return;
    }

    if (node->parent == NULL) {
        fat12_populate_root(node);
    } else {
        fat12_populate_directory(node, node->cluster);
    }

    node->children_loaded = true;
}

static void *fat12_fs_mount(void) {
    return NULL;
}

static void fat12_umount(void *internal) {
    if (internal) {
        kfree(internal);
    }
}

static vfs_node_t *fat12_create_file(vfs_node_t *dir, const char *name) {
    (void)dir;
    (void)name;
    return NULL;
}

static vfs_node_t *fat12_create_dir(vfs_node_t *dir, const char *name) {
    (void)dir;
    (void)name;
    return NULL;
}

static size_t fat12_write(vfs_node_t *node, const void *buffer, size_t length) {
    (void)node;
    (void)buffer;
    (void)length;

    return 0;
}

static bool fat12_delete(vfs_node_t *node) {
    (void)node;

    return false;
}

bool fat12_mount(const char *device_path, const char *mount_path) {
    if (!device_path || !mount_path) {
        return false;
    }

    log_kernel("Mounting FAT12 %s on %s\n", device_path, mount_path);

    vfs_node_t *device_node = vfs_resolve(device_path);

    if (!device_node) {
        log_error("Device not found!\n");
        return false;
    }

    block_device_t *block = devfs_get_block_device(device_node);

    if (!block || !block->read || block->sector_size != FAT12_SECTOR_SIZE) {
        log_error("Invalid block device!\n");
        return false;
    }

    uint8_t sector[FAT12_SECTOR_SIZE];

    if (!fat12_read_sector(block, 0, sector)) {
        log_error("Boot sector read failed!\n");
        return false;
    }

    fat12_state_t *state = kmalloc(sizeof(fat12_state_t));

    if (!state) {
        return false;
    }

    memset(state, 0, sizeof(fat12_state_t));

    state->block = block;

    fat12_info_t *info = &state->info;

    info->bytes_per_sector = read16(&sector[11]);
    info->sectors_per_cluster = sector[13];
    info->reserved_sectors = read16(&sector[14]);
    info->fat_count = sector[16];
    info->root_entry_count = read16(&sector[17]);
    info->total_sectors = read16(&sector[19]);

    if (!info->total_sectors) {
        info->total_sectors = read32(&sector[32]);
    }

    info->fat_size = read16(&sector[22]);

    if (info->bytes_per_sector != FAT12_SECTOR_SIZE || !info->sectors_per_cluster || info->sectors_per_cluster > 128 || (info->sectors_per_cluster & (info->sectors_per_cluster - 1)) || !info->reserved_sectors || !info->fat_count || !info->root_entry_count || !info->fat_size || !info->total_sectors || info->total_sectors > block->sector_count) {
        log_error("Invalid FAT12 BPB!\n");
        kfree(state);
        return false;
    }

    uint64_t fat_area = (uint64_t)info->fat_count * info->fat_size;
    uint64_t overhead = (uint64_t)info->reserved_sectors + fat_area;

    info->fat_start = info->reserved_sectors;
    info->root_start = overhead;
    info->root_sectors = ((uint32_t)info->root_entry_count * 32 + FAT12_SECTOR_SIZE - 1) / FAT12_SECTOR_SIZE;
    info->data_start = info->root_start + info->root_sectors;

    if (info->data_start >= info->total_sectors) {
        kfree(state);
        return false;
    }

    uint32_t data_sectors = info->total_sectors - info->data_start;

    info->cluster_count =
        data_sectors / info->sectors_per_cluster;

    if (info->cluster_count == 0 || info->cluster_count >= 4085) {
        log_error("Invalid FAT12 cluster layout!\n");
        kfree(state);
        return false;
    }

    vfs_node_t *mount_node;

    if (!strcmp(mount_path, "/")) {
        mount_node = kmalloc(sizeof(vfs_node_t));

        if (!mount_node) {
            kfree(state);
            return false;
        }

        memset(mount_node, 0, sizeof(vfs_node_t));

        mount_node->name = strdup("/");

        if (!mount_node->name) {
            kfree(mount_node);
            kfree(state);
            return false;
        }

        mount_node->is_dir = true;
        mount_node->fs = &fat12_fs;

        vfs_replace_root(mount_node);
    } else {
        mount_node = vfs_resolve(mount_path);

        if (!mount_node || !mount_node->is_dir) {
            log_error("Invalid mountpoint!\n");
            kfree(state);
            return false;
        }

        mount_node->fs = &fat12_fs;
    }

    mount_node->cluster = 0;
    mount_node->block = block;
    mount_node->internal = state;
    mount_node->fs = &fat12_fs;

    fat12_populate_root(mount_node);

    mount_node->children_loaded = true;

    log_kernel("FAT12 mounted successfully!\n");
    log_kernel("Root entries: %u\n", info->root_entry_count);
    log_kernel("Cluster count: %u\n", info->cluster_count);

    return true;
}

filesystem_t fat12_fs = {
    .name = "fat12",

    .mount = fat12_fs_mount,
    .umount = fat12_umount,
    .load_children = fat12_load_children,

    .create_file = fat12_create_file,
    .create_dir = fat12_create_dir,

    .read = fat12_read,
    .write = fat12_write,

    .delete = fat12_delete
};