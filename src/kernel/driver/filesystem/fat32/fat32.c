#include <block.h>
#include <fat32.h>
#include <devfs.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <vfs.h>
#include <heap.h>
#include <stdlib.h>
#include <string.h>
#include <kprint.h>

#define FAT32_EOC       0x0FFFFFF8
#define FAT32_BAD       0x0FFFFFF7
#define FAT32_MASK      0x0FFFFFFF
#define FAT32_LFN_MAX 255

static uint32_t fat32_cluster_sector(fat32_state_t *state, uint32_t cluster);

static uint8_t fat32_lfn_checksum_value;
static uint8_t fat32_lfn_expected_sequence;

static char fat32_lfn_name[FAT32_LFN_MAX + 1];

static bool fat32_lfn_valid;

static void fat32_lfn_reset(void) {
    memset(fat32_lfn_name, 0, sizeof(fat32_lfn_name));

    fat32_lfn_checksum_value = 0;
    fat32_lfn_expected_sequence = 0;
    fat32_lfn_valid = false;
}

static uint8_t fat32_lfn_checksum(const uint8_t *name) {
    uint8_t sum = 0;

    for (int i = 0; i < 11; i++) {
        sum = ((sum & 1) << 7) + (sum >> 1) + name[i];
    }

    return sum;
}

static uint16_t read16(const uint8_t *p) {
    return p[0] | ((uint16_t)p[1] << 8);
}

static void fat32_lfn_read_entry(uint8_t *entry) {
    static const uint8_t offsets[] = {
        1, 3, 5, 7, 9,
        14, 16, 18, 20, 22, 24,
        28, 30
    };

    uint8_t sequence = entry[0] & 0x1F;
    bool is_last = (entry[0] & 0x40) != 0;

    if (sequence == 0 || sequence > 20) {
        fat32_lfn_reset();
        return;
    }

    if (is_last) {
        fat32_lfn_reset();

        fat32_lfn_valid = true;
        fat32_lfn_expected_sequence = sequence;
        fat32_lfn_checksum_value = entry[13];
    }

    if (!fat32_lfn_valid || sequence != fat32_lfn_expected_sequence || entry[13] != fat32_lfn_checksum_value || entry[11] != 0x0F || entry[12] != 0 || read16(&entry[26]) != 0) {

        fat32_lfn_reset();
        return;
    }

    size_t base = (sequence - 1) * 13;

    for (size_t i = 0; i < 13; i++) {
        uint16_t c = read16(&entry[offsets[i]]);

        if (base + i >= FAT32_LFN_MAX) {
            break;
        }

        if (c == 0x0000) {
            fat32_lfn_name[base + i] = '\0';
            continue;
        }

        if (c == 0xFFFF) {
            continue;
        }

        fat32_lfn_name[base + i] =
            (c < 0x80) ? (char)c : '?';
    }

    fat32_lfn_expected_sequence--;

    if (fat32_lfn_expected_sequence == 0) {
        fat32_lfn_name[FAT32_LFN_MAX] = '\0';
    }
}

static void fat32_write_lfn_entry(uint8_t *entry, const char *name, size_t name_length, uint8_t sequence, uint8_t checksum) {
    static const uint8_t offsets[] = {
        1, 3, 5, 7, 9,
        14, 16, 18, 20, 22, 24,
        28, 30
    };

    memset(entry, 0xFF, 32);

    entry[0] = sequence;
    entry[11] = 0x0F;
    entry[12] = 0;
    entry[13] = checksum;
    entry[26] = 0;
    entry[27] = 0;

    size_t base = ((sequence & 0x1F) - 1) * 13;

    for (size_t i = 0; i < 13; i++) {
        uint16_t c;

        if (base + i < name_length) {
            c = (uint8_t)name[base + i];
        } else if (base + i == name_length) {
            c = 0x0000;
        } else {
            c = 0xFFFF;
        }

        entry[offsets[i]] = c & 0xFF;
        entry[offsets[i] + 1] = c >> 8;
    }
}

static uint32_t read32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool fat32_read_sector(block_device_t *block, uint32_t lba, void *buffer) {
    if (!block || !block->read || !buffer) {
        return false;
    }

    if (lba >= block->sector_count) {
        return false;
    }

    return block->read(block->ctx, lba, 1, buffer) == 0;
}

static bool fat32_write_sector(block_device_t *block, uint32_t lba, const void *buffer) {
    if (!block || !block->write || !buffer) {
        return false;
    }

    if (lba >= block->sector_count) {
        return false;
    }

    return block->write(block->ctx, lba, 1, buffer) == 0;
}

static bool fat32_set_fat_entry(fat32_state_t *state, uint32_t cluster, uint32_t value) {
    if (!state || cluster >= state->info.cluster_count + 2) {
        return false;
    }

    uint64_t offset = (uint64_t)cluster * 4;
    uint32_t sector_offset = offset / FAT32_SECTOR_SIZE;
    uint32_t byte_offset = offset % FAT32_SECTOR_SIZE;

    uint8_t sector[512];

    for (uint32_t i = 0; i < state->info.fat_count; i++) {

        uint64_t lba = state->info.fat_start + i * state->info.fat_size + sector_offset;

        if (!fat32_read_sector(state->block, lba, sector)) {
            return false;
        }

        uint32_t old = read32(&sector[byte_offset]);
        uint32_t updated = (old & 0xF0000000) | (value & FAT32_MASK);

        memcpy(&sector[byte_offset], &updated, 4);

        if (!fat32_write_sector(state->block, lba, sector)) {
            return false;
        }
    }

    return true;
}

static uint32_t fat32_alloc_hint = 2;

static uint32_t fat32_alloc_cluster_ex(fat32_state_t *state, bool zero) {
    uint8_t sector[FAT32_SECTOR_SIZE];
    uint32_t total = state->info.cluster_count + 2;
    uint32_t cluster = fat32_alloc_hint;
    uint32_t loaded_lba = 0xFFFFFFFF;

    if (cluster < 2 || cluster >= total) {
        cluster = 2;
    }

    for (uint32_t n = 0; n < total - 2; n++) {
        uint64_t offset = (uint64_t)cluster * 4;
        uint64_t lba = state->info.fat_start + offset / FAT32_SECTOR_SIZE;
        uint32_t byte_offset = offset % FAT32_SECTOR_SIZE;

        if (lba != loaded_lba) {
            if (!fat32_read_sector(state->block, lba, sector)) {
                return 0;
            }

            loaded_lba = lba;
        }

        if ((read32(&sector[byte_offset]) & FAT32_MASK) == 0) {
            if (!fat32_set_fat_entry(state, cluster, 0x0FFFFFFF)) {
                return 0;
            }

            if (zero) {
                uint8_t zeros[FAT32_SECTOR_SIZE] = {0};
                uint32_t first = fat32_cluster_sector(state, cluster);

                for (uint32_t i = 0; i < state->info.sectors_per_cluster; i++) {
                    if (!fat32_write_sector(state->block, first + i, zeros)) {
                        fat32_set_fat_entry(state, cluster, 0);
                        return 0;
                    }
                }
            }

            fat32_alloc_hint = cluster + 1;

            return cluster;
        }

        cluster++;

        if (cluster >= total) {
            cluster = 2;
        }
    }

    return 0;
}

static uint32_t fat32_alloc_cluster(fat32_state_t *state) {
    return fat32_alloc_cluster_ex(state, true);
}

static fat32_state_t *fat32_get_state(vfs_node_t *node) {
    while (node) {
        if (node->fs == &fat32_fs && node->internal) {
            return (fat32_state_t *)node->internal;
        }

        node = node->parent;
    }

    return NULL;
}

static uint32_t fat32_next_cluster(fat32_state_t *state, uint32_t cluster) {
    uint8_t sector[FAT32_SECTOR_SIZE];
    uint64_t fat_offset = (uint64_t)cluster * 4;
    uint32_t fat_sector = state->info.fat_start + fat_offset / FAT32_SECTOR_SIZE;
    uint32_t offset = fat_offset % FAT32_SECTOR_SIZE;

    if (!fat32_read_sector(state->block, fat_sector, sector)) {
        return 0;
    }

    uint32_t next = read32(&sector[offset]) & FAT32_MASK;

    if (next >= FAT32_EOC || next == FAT32_BAD) {
        return 0;
    }

    if (next < 2 || next >= state->info.cluster_count + 2) {
        return 0;
    }

    return next;
}

static uint32_t fat32_get_or_alloc_cluster(fat32_state_t *state, vfs_node_t *node, uint32_t index) {
    if (node->cluster < 2) {
        node->cluster = fat32_alloc_cluster(state);

        if (!node->cluster) {
            return 0;
        }
    }

    uint32_t cluster = node->cluster;

    for (uint32_t i = 0; i < index; i++) {
        uint32_t next = fat32_next_cluster(state, cluster);

        if (!next) {
            next = fat32_alloc_cluster(state);

            if (!next) {
                return 0;
            }

            if (!fat32_set_fat_entry(state, cluster, next)) {
                return 0;
            }
        }

        cluster = next;
    }

    return cluster;
}

static uint32_t fat32_cluster_sector(fat32_state_t *state, uint32_t cluster) {
    return state->info.data_start + (cluster - 2) * state->info.sectors_per_cluster;
}

static bool fat32_read_cluster(fat32_state_t *state, uint32_t cluster, void *buffer) {
    uint8_t *out = buffer;

    if (cluster < 2 || cluster >= state->info.cluster_count + 2) {
        return false;
    }

    uint32_t first_sector = fat32_cluster_sector(state, cluster);

    for (uint32_t i = 0; i < state->info.sectors_per_cluster; i++) {

        if (!fat32_read_sector(state->block, first_sector + i, out + i * FAT32_SECTOR_SIZE)) {
            return false;
        }
    }

    return true;
}

static void fat32_add_entry(vfs_node_t *dir, const uint8_t *entry, const char *long_name, uint32_t lba, uint16_t offset) {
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

    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) {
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
    new_node->fs = &fat32_fs;

    new_node->dirent_lba = lba;
    new_node->dirent_offset = offset;
    new_node->has_dirent = true;

    new_node->next = dir->children;
    dir->children = new_node;
}

static size_t fat32_read(vfs_node_t *node, void *buffer, size_t length) {
    if (!node || !buffer || node->is_dir) {
        return 0;
    }

    fat32_state_t *state = fat32_get_state(node);

    if (!state) {
        return 0;
    }

    if (node->read_offset >= node->size) {
        return 0;
    }

    if (length > node->size - node->read_offset) {
        length = node->size - node->read_offset;
    }

    uint32_t cluster_size = state->info.sectors_per_cluster * FAT32_SECTOR_SIZE;
    uint8_t sector[FAT32_SECTOR_SIZE];
    size_t total_read = 0;

    while (total_read < length) {
        uint64_t file_offset = node->read_offset;
        uint32_t cluster_index = file_offset / cluster_size;
        uint32_t cluster = node->cluster;

        if (cluster < 2) {
            break;
        }

        for (uint32_t i = 0; i < cluster_index; i++) {
            cluster = fat32_next_cluster(state, cluster);

            if (!cluster) {
                return total_read;
            }
        }

        uint32_t offset_in_cluster = file_offset % cluster_size;
        uint32_t sector_index = offset_in_cluster / FAT32_SECTOR_SIZE;
        uint32_t sector_offset = offset_in_cluster % FAT32_SECTOR_SIZE;
        uint64_t lba = fat32_cluster_sector(state, cluster) + sector_index;

        if (!fat32_read_sector(state->block, lba, sector)) {
            break;
        }

        size_t available = FAT32_SECTOR_SIZE - sector_offset;
        size_t remaining = length - total_read;
        size_t amount = available < remaining ? available : remaining;

        memcpy((uint8_t *)buffer + total_read, sector + sector_offset, amount);

        total_read += amount;
        node->read_offset += amount;
    }

    return total_read;
}

static void *fat32_fs_mount(void) {
    return NULL;
}

static void fat32_umount(void *internal) {
    if (internal) {
        kfree(internal);
    }
}

static void fat32_load_children(vfs_node_t *node) {
    if (!node || !node->is_dir) {
        return;
    }

    if (node->children_loaded) {
        return;
    }

    fat32_populate_directory(node, node->cluster);

    node->children_loaded = true;
}

static char fat32_upper(char c) {
    if (c >= 'a' && c <= 'z')
        return c - 'a' + 'A';

    return c;
}

static bool fat32_valid_char(char c) {
    c = fat32_upper(c);

    if (c >= 'A' && c <= 'Z') {
        return true;
    }

    if (c >= '0' && c <= '9') {
        return true;
    }

    return strchr("$%'-_@~`!(){}^#&", c) != NULL;
}

static bool fat32_make_short_name(const char *name, uint8_t out[11], char display[13]) {
    if (!name || !*name) {
        return false;
    }

    memset(out, ' ', 11);

    const char *dot = strchr(name, '.');

    size_t base_len = dot ? (size_t)(dot - name) : strlen(name);
    size_t ext_len = dot ? strlen(dot + 1) : 0;

    if (base_len == 0 || base_len > 8 || ext_len > 3) {
        return false;
    }

    if (dot && (ext_len == 0 || strchr(dot + 1, '.') != NULL)) {
        return false;
    }

    for (size_t i = 0; i < base_len; i++) {
        if (!fat32_valid_char(name[i])) {
            return false;
        }

        out[i] = fat32_upper(name[i]);
    }

    for (size_t i = 0; i < ext_len; i++) {
        if (!fat32_valid_char(dot[1 + i])) {
            return false;
        }

        out[8 + i] = fat32_upper(dot[1 + i]);
    }

    size_t pos = 0;

    for (size_t i = 0; i < base_len; i++) {
        display[pos++] = out[i];
    }

    if (ext_len) {
        display[pos++] = '.';

        for (size_t i = 0; i < ext_len; i++) {
            display[pos++] = out[8 + i];
        }
    }

    display[pos] = '\0';

    return true;
}

static bool fat32_name_exists(vfs_node_t *dir, const char *name) {
    for (vfs_node_t *child = dir->children; child; child = child->next) {
        const char *a = child->name;
        const char *b = name;

        while (*a && *b && fat32_upper(*a) == fat32_upper(*b)) {
            a++;
            b++;
        }

        if (*a == '\0' && *b == '\0') {
            return true;
        }
    }

    return false;
}

static bool fat32_valid_long_name(const char *name, size_t length) {
    if (length == 0 || length > FAT32_LFN_MAX) {
        return false;
    }

    if (name[0] == ' ' || name[length - 1] == ' ' || name[length - 1] == '.') {
        return false;
    }

    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) {
        return false;
    }

    for (size_t i = 0; i < length; i++) {
        unsigned char c = (unsigned char)name[i];

        if (c < 0x20 || c >= 0x7F || strchr("\\/:*?\"<>|", c) != NULL) {
            return false;
        }
    }

    return true;
}

static bool fat32_name11_equal(const uint8_t *a, const uint8_t *b) {
    for (int i = 0; i < 11; i++) {
        if (a[i] != b[i]) {
            return false;
        }
    }

    return true;
}

static bool fat32_short_name_exists(fat32_state_t *state, uint32_t cluster, const uint8_t name11[11]) {
    uint8_t sector[FAT32_SECTOR_SIZE];

    for (uint32_t guard = 0; cluster >= 2 && guard < state->info.cluster_count; guard++) {
        uint32_t first = fat32_cluster_sector(state, cluster);

        for (uint32_t s = 0; s < state->info.sectors_per_cluster; s++) {
            if (!fat32_read_sector(state->block, first + s, sector)) {
                return true;
            }

            for (size_t off = 0; off < FAT32_SECTOR_SIZE; off += 32) {
                uint8_t first_byte = sector[off];

                if (first_byte == 0x00) {
                    return false;
                }

                if (first_byte == 0xE5 || sector[off + 11] == 0x0F) {
                    continue;
                }

                if (fat32_name11_equal(&sector[off], name11)) {
                    return true;
                }
            }
        }

        cluster = fat32_next_cluster(state, cluster);
    }

    return false;
}

static bool fat32_generate_short_name(fat32_state_t *state, uint32_t dir_cluster, const char *name, uint8_t out[11]) {
    const char *last_dot = NULL;

    for (const char *p = name; *p; p++) {
        if (*p == '.') {
            last_dot = p;
        }
    }

    const char *ext = (last_dot && last_dot != name) ? last_dot + 1 : NULL;
    const char *base_end = ext ? last_dot : name + strlen(name);

    char base[6];
    size_t base_len = 0;

    for (const char *p = name; p < base_end && base_len < 6; p++) {
        if (*p == ' ' || *p == '.') {
            continue;
        }

        char c = fat32_upper(*p);
        base[base_len++] = fat32_valid_char(c) ? c : '_';
    }

    if (base_len == 0) {
        base[base_len++] = '_';
    }

    char ext_buf[3];
    size_t ext_len = 0;

    if (ext) {
        for (const char *p = ext; *p && ext_len < 3; p++) {
            if (*p == ' ' || *p == '.') {
                continue;
            }

            char c = fat32_upper(*p);
            ext_buf[ext_len++] = fat32_valid_char(c) ? c : '_';
        }
    }

    for (uint32_t n = 1; n <= 9999; n++) {
        char digits[8];
        char tmp[8];
        size_t t = 0;
        size_t d = 0;

        for (uint32_t v = n; v > 0; v /= 10) {
            tmp[t++] = '0' + (v % 10);
        }

        while (t > 0) {
            digits[d++] = tmp[--t];
        }

        size_t keep = 8 - 1 - d;

        if (keep > base_len) {
            keep = base_len;
        }

        memset(out, ' ', 11);

        for (size_t i = 0; i < keep; i++) {
            out[i] = (uint8_t)base[i];
        }

        out[keep] = '~';

        for (size_t i = 0; i < d; i++) {
            out[keep + 1 + i] = (uint8_t)digits[i];
        }

        for (size_t i = 0; i < ext_len; i++) {
            out[8 + i] = (uint8_t)ext_buf[i];
        }

        if (!fat32_short_name_exists(state, dir_cluster, out)) {
            return true;
        }
    }

    return false;
}

static bool fat32_find_free_slots(fat32_state_t *state, uint32_t dir_cluster, fat32_slot_t *slots, size_t needed) {
    uint8_t sector[FAT32_SECTOR_SIZE];

    if (dir_cluster < 2 || needed == 0 || needed > FAT32_MAX_SLOTS) {
        return false;
    }

    uint32_t cluster = dir_cluster;
    uint32_t last_cluster = dir_cluster;
    size_t run = 0;

    for (uint32_t guard = 0; guard < state->info.cluster_count; guard++) {
        last_cluster = cluster;

        uint32_t first = fat32_cluster_sector(state, cluster);

        for (uint32_t s = 0; s < state->info.sectors_per_cluster; s++) {
            if (!fat32_read_sector(state->block, first + s, sector)) {
                return false;
            }

            for (size_t off = 0; off < FAT32_SECTOR_SIZE; off += 32) {
                if (sector[off] == 0x00 || sector[off] == 0xE5) {
                    slots[run].lba = first + s;
                    slots[run].offset = (uint16_t)off;
                    run++;

                    if (run == needed) {
                        return true;
                    }
                } else {
                    run = 0;
                }
            }
        }

        uint32_t next = fat32_next_cluster(state, cluster);

        if (!next) {
            break;
        }

        cluster = next;
    }

    while (run < needed) {
        uint32_t new_cluster = fat32_alloc_cluster(state);

        if (!new_cluster) {
            return false;
        }

        if (!fat32_set_fat_entry(state, last_cluster, new_cluster)) {
            fat32_set_fat_entry(state, new_cluster, 0);
            return false;
        }

        last_cluster = new_cluster;

        uint32_t first = fat32_cluster_sector(state, new_cluster);

        for (uint32_t s = 0; s < state->info.sectors_per_cluster && run < needed; s++) {
            for (size_t off = 0; off < FAT32_SECTOR_SIZE && run < needed; off += 32) {
                slots[run].lba = first + s;
                slots[run].offset = (uint16_t)off;
                run++;
            }
        }
    }

    return true;
}

static bool fat32_write_dirent(fat32_state_t *state, const fat32_slot_t *slot, const uint8_t *entry) {
    uint8_t sector[FAT32_SECTOR_SIZE];

    if (!fat32_read_sector(state->block, slot->lba, sector)) {
        return false;
    }

    memcpy(&sector[slot->offset], entry, 32);

    return fat32_write_sector(state->block, slot->lba, sector);
}

static vfs_node_t *fat32_create_file(vfs_node_t *dir, const char *name) {
    if (!dir || !dir->is_dir || !name) {
        return NULL;
    }

    fat32_state_t *state = fat32_get_state(dir);

    if (!state) {
        return NULL;
    }

    size_t name_length = strlen(name);

    if (!fat32_valid_long_name(name, name_length)) {
        return NULL;
    }

    if (!dir->children_loaded) {
        fat32_load_children(dir);
    }

    if (fat32_name_exists(dir, name)) {
        return NULL;
    }

    uint8_t short_name[11];
    char display_name[13];
    bool need_lfn;

    if (fat32_make_short_name(name, short_name, display_name)) {
        need_lfn = strcmp(name, display_name) != 0;

        if (fat32_short_name_exists(state, dir->cluster, short_name)) {
            return NULL;
        }
    } else {
        need_lfn = true;

        if (!fat32_generate_short_name(state, dir->cluster, name, short_name)) {
            log_error("FAT32: Could not generate short name!\n");
            return NULL;
        }
    }

    size_t lfn_count = need_lfn ? (name_length + 12) / 13 : 0;
    size_t total = lfn_count + 1;

    fat32_slot_t slots[FAT32_MAX_SLOTS];

    if (!fat32_find_free_slots(state, dir->cluster, slots, total)) {
        log_error("FAT32: No free directory entries available!\n");
        return NULL;
    }

    uint8_t entry[32];

    uint8_t checksum = fat32_lfn_checksum(short_name);

    for (size_t i = 0; i < lfn_count; i++) {
        uint8_t sequence = (uint8_t)(lfn_count - i);

        if (i == 0) {
            sequence |= 0x40;
        }

        fat32_write_lfn_entry(entry, name, name_length, sequence, checksum);

        if (!fat32_write_dirent(state, &slots[i], entry)) {
            return NULL;
        }
    }

    memset(entry, 0, 32);
    memcpy(entry, short_name, 11);
    entry[11] = 0x20;

    fat32_slot_t *short_slot = &slots[lfn_count];

    if (!fat32_write_dirent(state, short_slot, entry)) {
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
    node->cluster = 0;
    node->size = 0;
    node->write_offset = 0;

    node->parent = dir;
    node->fs = &fat32_fs;

    node->dirent_lba = short_slot->lba;
    node->dirent_offset = short_slot->offset;
    node->has_dirent = true;

    node->next = dir->children;
    dir->children = node;

    return node;
}

static vfs_node_t *fat32_create_dir(vfs_node_t *dir, const char *name) {
    (void)dir;
    (void)name;

    return NULL;
}

static bool fat32_update_dirent(fat32_state_t *state, vfs_node_t *node) {
    if (!state || !node || !node->has_dirent) {
        return false;
    }

    if (node->size > UINT32_MAX) {
        return false;
    }

    if (node->dirent_offset > 480 || node->dirent_offset % 32 != 0) {
        return false;
    }

    uint8_t sector[FAT32_SECTOR_SIZE];

    if (!fat32_read_sector(state->block, node->dirent_lba, sector)) {
        return false;
    }

    uint8_t *entry = &sector[node->dirent_offset];

    entry[20] = (node->cluster >> 16) & 0xFF;
    entry[21] = (node->cluster >> 24) & 0xFF;
    entry[26] = node->cluster & 0xFF;
    entry[27] = (node->cluster >> 8) & 0xFF;

    uint32_t size = (uint32_t)node->size;

    entry[28] = size & 0xFF;
    entry[29] = (size >> 8) & 0xFF;
    entry[30] = (size >> 16) & 0xFF;
    entry[31] = (size >> 24) & 0xFF;

    return fat32_write_sector(state->block, node->dirent_lba, sector);
}

static size_t fat32_write(vfs_node_t *node, const void *buffer, size_t length) {
    if (!node || !buffer || node->is_dir) {
        return 0;
    }

    fat32_state_t *state = fat32_get_state(node);

    if (!state || !state->block->write) {
        return 0;
    }

    uint32_t cluster_size = state->info.sectors_per_cluster * FAT32_SECTOR_SIZE;

    uint8_t sector[512];

    size_t total_written = 0;

    while (total_written < length) {
        uint32_t cluster_index = node->write_offset / cluster_size;
        uint32_t cluster = fat32_get_or_alloc_cluster(state, node, cluster_index);

        if (!cluster) {
            break;
        }

        uint32_t offset_in_cluster = node->write_offset % cluster_size;
        uint32_t sector_index = offset_in_cluster / 512;
        uint32_t sector_offset = offset_in_cluster % 512;
        uint64_t lba = fat32_cluster_sector(state, cluster) + sector_index;

        if (sector_offset == 0 && length - total_written >= 512) {
            size_t amount = length - total_written;

            if (amount > 512) {
                amount = 512;
            }

            if (!fat32_write_sector(state->block, lba, (const uint8_t *)buffer + total_written)) {
                break;
            }

            total_written += amount;
            node->write_offset += amount;

        } else {
            if (!fat32_read_sector(state->block, lba, sector)) {
                break;
            }

            size_t amount = 512 - sector_offset;

            if (amount > length - total_written) {
                amount = length - total_written;
            }

            memcpy(sector + sector_offset, (const uint8_t *)buffer + total_written, amount);

            if (!fat32_write_sector(state->block, lba, sector)) {
                break;
            }

            total_written += amount;
            node->write_offset += amount;
        }
    }

    if (node->write_offset > node->size) {
        node->size = node->write_offset;
    }

    if (total_written > 0 && node->has_dirent) {
        if (!fat32_update_dirent(state, node)) {
            log_error("FAT32: Failed to update directory entry!\n");
        }
    }

    return total_written;
}

static bool fat32_remove_dirent(fat32_state_t *state, uint32_t dir_cluster, vfs_node_t *node) {
    uint8_t sector[FAT32_SECTOR_SIZE];
    fat32_slot_t lfn[FAT32_MAX_SLOTS];
    uint8_t lfn_sum[FAT32_MAX_SLOTS];
    size_t lfn_count = 0;

    uint32_t cluster = dir_cluster;

    for (uint32_t guard = 0; cluster >= 2 && guard < state->info.cluster_count; guard++) {
        uint32_t first = fat32_cluster_sector(state, cluster);

        for (uint32_t s = 0; s < state->info.sectors_per_cluster; s++) {
            uint64_t lba = first + s;

            if (!fat32_read_sector(state->block, lba, sector)) {
                return false;
            }

            for (size_t off = 0; off < FAT32_SECTOR_SIZE; off += 32) {
                uint8_t first_byte = sector[off];

                if (first_byte == 0x00) {
                    return false;
                }

                if (first_byte == 0xE5) {
                    lfn_count = 0;
                    continue;
                }

                if (sector[off + 11] == 0x0F) {
                    if (lfn_count == FAT32_MAX_SLOTS) {
                        lfn_count = 0;
                    }

                    lfn[lfn_count].lba = lba;
                    lfn[lfn_count].offset = (uint16_t)off;
                    lfn_sum[lfn_count] = sector[off + 13];
                    lfn_count++;
                    continue;
                }

                if (lba == node->dirent_lba && off == node->dirent_offset) {
                    uint8_t checksum = fat32_lfn_checksum(&sector[off]);

                    sector[off] = 0xE5;

                    if (!fat32_write_sector(state->block, lba, sector)) {
                        return false;
                    }

                    size_t i = lfn_count;

                    while (i > 0 && lfn_sum[i - 1] == checksum) {
                        i--;
                    }

                    for (; i < lfn_count; i++) {
                        uint8_t tmp[FAT32_SECTOR_SIZE];

                        if (!fat32_read_sector(state->block, lfn[i].lba, tmp)) {
                            return false;
                        }

                        tmp[lfn[i].offset] = 0xE5;

                        if (!fat32_write_sector(state->block, lfn[i].lba, tmp)) {
                            return false;
                        }
                    }

                    return true;
                }

                lfn_count = 0;
            }
        }

        cluster = fat32_next_cluster(state, cluster);
    }

    return false;
}

static void fat32_free_chain(fat32_state_t *state, uint32_t cluster) {
    for (uint32_t guard = 0; cluster >= 2 && guard < state->info.cluster_count; guard++) {
        uint32_t next = fat32_next_cluster(state, cluster);

        if (!fat32_set_fat_entry(state, cluster, 0)) {
            return;
        }

        cluster = next;
    }
}

static bool fat32_delete(vfs_node_t *node) {
    if (!node || node->is_dir || !node->has_dirent || !node->parent) {
        return false;
    }

    fat32_state_t *state = fat32_get_state(node);

    if (!state || !state->block->write) {
        return false;
    }

    if (!fat32_remove_dirent(state, node->parent->cluster, node)) {
        log_error("FAT32: Failed to remove directory entry!\n");
        return false;
    }

    fat32_free_chain(state, node->cluster);

    return true;
}

void fat32_populate_directory(vfs_node_t *node, uint32_t cluster) {
    if (!node || !node->is_dir) {
        return;
    }

    fat32_state_t *state = fat32_get_state(node);

    if (!state) {
        return;
    }

    if (cluster < 2 || cluster >= state->info.cluster_count + 2) {
        log_error("Invalid directory cluster: %u\n", cluster);
        return;
    }

    uint32_t current_cluster = cluster;
    uint8_t *buffer = kmalloc(state->info.sectors_per_cluster * FAT32_SECTOR_SIZE);

    if (!buffer) {
        return;
    }

    fat32_lfn_reset();

    for (uint32_t count = 0; count < state->info.cluster_count; count++) {

        if (!fat32_read_cluster(state, current_cluster, buffer)) {
            log_error("Directory read failed: Cluster: %u, Data Start: %u, Total: %u\n", current_cluster, state->info.data_start, state->info.total_sectors);
            break;
        }

        size_t cluster_size = state->info.sectors_per_cluster * FAT32_SECTOR_SIZE;

        bool finished = false;

        for (size_t offset = 0; offset + 32 <= cluster_size; offset += 32) {

            uint8_t *entry = &buffer[offset];

            if (entry[0] == 0x00) {
                finished = true;
                break;
            }

            if (entry[0] == 0xE5) {
                fat32_lfn_reset();
                continue;
            }

            if (entry[11] == 0x0F) {
                fat32_lfn_read_entry(entry);
                continue;
            }

            if (entry[11] & 0x08) {
                fat32_lfn_reset();
                continue;
            }

            uint32_t entry_lba = fat32_cluster_sector(state, current_cluster) + offset / FAT32_SECTOR_SIZE;
            uint16_t entry_offset = offset % FAT32_SECTOR_SIZE;

            const char *long_name = NULL;

            if (fat32_lfn_valid && fat32_lfn_expected_sequence == 0 && fat32_lfn_checksum(entry) == fat32_lfn_checksum_value && fat32_lfn_name[0] != '\0') {
                long_name = fat32_lfn_name;
            }

            fat32_add_entry(node, entry, long_name, entry_lba, entry_offset);
            fat32_lfn_reset();
        }

        if (finished) {
            break;
        }

        uint32_t next = fat32_next_cluster(state, current_cluster);

        log_kernel("FAT32 chain: %u -> %u\n", current_cluster, next);

        if (next == 0) {
            break;;
        }

        current_cluster = next;
    }

    kfree(buffer);
}

bool fat32_mount(const char *device_path, const char *mount_path) {
    if (!device_path || !mount_path) {
        return false;
    }

    log_kernel("Mounting %s on %s\n", device_path, mount_path);

    vfs_node_t *device_node = vfs_resolve(device_path);

    if (!device_node) {
        log_error("Device not found!\n");
        return false;
    }

    block_device_t *block = devfs_get_block_device(device_node);

    if (!block || !block->read || !block->write || block->sector_size != FAT32_SECTOR_SIZE) {
        log_error("Invalid block device!\n");
        return false;
    }

    uint8_t sector[FAT32_SECTOR_SIZE];

    if (!fat32_read_sector(block, 0, sector)) {
        log_error("Boot sector read failed!\n");
        return false;
    }

    fat32_state_t *state = kmalloc(sizeof(fat32_state_t));

    if (!state) {
        return false;
    }

    memset(state, 0, sizeof(fat32_state_t));

    state->block = block;

    fat32_info_t *info = &state->info;

    info->bytes_per_sector = read16(&sector[11]);
    info->sectors_per_cluster = sector[13];
    info->reserved_sectors = read16(&sector[14]);
    info->fat_count = sector[16];
    info->total_sectors = read16(&sector[19]);

    if (!info->total_sectors) {
        info->total_sectors = read32(&sector[32]);
    }

    info->fat_size = read16(&sector[22]);

    if (!info->fat_size) {
        info->fat_size = read32(&sector[36]);
    }

    info->root_cluster = read32(&sector[44]);

    log_kernel("FAT32 Root cluster: %u\n", (unsigned int)info->root_cluster);

    if (info->bytes_per_sector != 512 || info->sectors_per_cluster == 0 || info->sectors_per_cluster > 128 || (info->sectors_per_cluster & (info->sectors_per_cluster - 1)) != 0 || info->reserved_sectors == 0 || info->fat_count == 0 || info->fat_count > 4 || info->fat_size == 0 || info->total_sectors == 0 || info->total_sectors > block->sector_count || read16(&sector[22]) != 0 || read16(&sector[17]) != 0 || read16(&sector[19]) != 0) {
        log_error("Invalid FAT32 BPB!\n");
        kfree(state);
        return false;
    }

    uint64_t fat_area = (uint64_t)info->fat_count * info->fat_size;
    uint64_t overhead = (uint64_t)info->reserved_sectors + fat_area;

    if (overhead >= info->total_sectors) {
        kfree(state);
        return false;
    }

    info->fat_start = info->reserved_sectors;
    info->data_start = overhead;

    uint32_t data_sectors = info->total_sectors - info->data_start;

    info->cluster_count = data_sectors / info->sectors_per_cluster;

    if (info->cluster_count < 65525 || info->root_cluster < 2 || info->root_cluster >= info->cluster_count + 2) {
        log_error("Invalid cluster layout!\n");
        kfree(state);
        return false;
    }

    vfs_node_t *mount_node;

    if (strcmp(mount_path, "/") == 0) {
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
        mount_node->fs = &fat32_fs;

        vfs_replace_root(mount_node);
    } else {
        mount_node = vfs_resolve(mount_path);

        if (!mount_node || !mount_node->is_dir) {
            log_error("Invalid mountpoint!\n");
            kfree(state);
            return false;
        }

        mount_node->fs = &fat32_fs;
    }

    mount_node->cluster = info->root_cluster;
    mount_node->block = block;
    mount_node->internal = state;
    mount_node->fs = &fat32_fs;

    fat32_populate_directory(mount_node, info->root_cluster);

    mount_node->children_loaded = true;

    log_kernel("Mounted successfully!\n");

    log_kernel("Root cluster: %u\n", (unsigned int)info->root_cluster);

    log_kernel("Cluster count: %u\n", (unsigned int)info->cluster_count);

    return true;
}

filesystem_t fat32_fs = {
    .name = "fat32",

    .mount = fat32_fs_mount,
    .umount = fat32_umount,
    .load_children = fat32_load_children,

    .create_file = fat32_create_file,
    .create_dir = fat32_create_dir,

    .read = fat32_read,
    .write = fat32_write,

    .delete = fat32_delete
};