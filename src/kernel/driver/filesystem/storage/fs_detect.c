#include <block.h>
#include <partition.h>
#include <stdint.h>
#include <fs_detect.h>
#include <string.h>
#include <kprint.h>

#define FS_SECTOR_SIZE 512

static uint32_t read_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static filesystem_type_t detect_fat(block_device_t *device) {
    uint8_t sector[FS_SECTOR_SIZE];

    if (!device || !device->read) {
        return FS_UNKNOWN;
    }

    if (device->sector_size != 512) {
        return FS_UNKNOWN;
    }

    if (device->read(device->ctx, 0, 1, sector) != 0) {
        return FS_UNKNOWN;
    }

    uint16_t bytes_per_sector = sector[11] | ((uint16_t)sector[12] << 8);
    uint8_t sectors_per_cluster = sector[13];
    uint16_t reserved_sectors = sector[14] | ((uint16_t)sector[15] << 8);
    uint8_t fat_count = sector[16];
    uint16_t root_entries = sector[17] | ((uint16_t)sector[18] << 8);
    uint16_t total_sectors_16 = sector[19] | ((uint16_t)sector[20] << 8);
    uint16_t fat_size_16 = sector[22] | ((uint16_t)sector[23] << 8);
    uint32_t total_sectors = total_sectors_16;

    if (total_sectors == 0) {
        total_sectors = read_le32(&sector[32]);
    }
    
    uint32_t fat_size = fat_size_16;

    if (fat_size == 0) {
        fat_size = read_le32(&sector[36]);
    }
    
    if (bytes_per_sector != 512 || sectors_per_cluster == 0 || sectors_per_cluster > 128 || (sectors_per_cluster & (sectors_per_cluster - 1)) != 0 || reserved_sectors == 0 || fat_count == 0 || fat_count > 4 || fat_size == 0 || total_sectors == 0) {
        return FS_UNKNOWN;
    }

    if (total_sectors > device->sector_count) {
        return FS_UNKNOWN;
    }

    uint64_t root_dir_sectors = ((uint64_t)root_entries * 32 + 511) / 512;
    uint64_t overhead = (uint64_t)reserved_sectors + (uint64_t)fat_count * fat_size + root_dir_sectors;

    if (overhead >= total_sectors) {
        return FS_UNKNOWN;
    }

    uint64_t data_sectors = total_sectors - overhead;
    uint64_t cluster_count = data_sectors / sectors_per_cluster;

    // FAT12
    if (cluster_count < 4085) {
        if (root_entries == 0 || fat_size_16 == 0) {
            return FS_UNKNOWN;
        }

        return FS_FAT12;
    }

    // FAT16
    if (cluster_count < 65525) {
        if (root_entries == 0 || fat_size_16 == 0) {
            return FS_UNKNOWN;
        }

        return FS_FAT16;
    }

    // FAT32
    if (root_entries != 0 || fat_size_16 != 0 || read_le32(&sector[36]) == 0 || sector[42] != 0 || sector[43] != 0) {
        return FS_UNKNOWN;
    }

    uint32_t root_cluster = read_le32(&sector[44]);

    if (root_cluster < 2 || root_cluster >= cluster_count + 2) {
        return FS_UNKNOWN;
    }

    return FS_FAT32;
}

static filesystem_type_t detect_ext2(block_device_t *device) {
    uint8_t sector[FS_SECTOR_SIZE];

    if (!device || !device->read) {
        return FS_UNKNOWN;
    }

    if (device->sector_size != FS_SECTOR_SIZE) {
        return FS_UNKNOWN;
    }

    if (device->read(device->ctx, 2, 1, sector) != 0) {
        return FS_UNKNOWN;
    }

    uint16_t magic = sector[56] | ((uint16_t)sector[57] << 8);

    if (magic == 0xEF53) {
        return FS_EXT2;
    }

    return FS_UNKNOWN;
}

filesystem_type_t filesystem_detect(partition_device_t *part) {
    if (!part) {
        return FS_UNKNOWN;
    }

    block_device_t *device = &part->block;

    filesystem_type_t type;

    type = detect_fat(device);

    if (type != FS_UNKNOWN) {
        return type;
    }

    type = detect_ext2(device);

    if (type != FS_UNKNOWN) {
        return type;
    }

    return FS_UNKNOWN;
}

const char *filesystem_get_name(filesystem_type_t type) {
    switch (type) {
        case FS_FAT12: return "FAT12";
        case FS_FAT16: return "FAT16";
        case FS_FAT32: return "FAT32";
        case FS_EXT2:  return "EXT2";
        case FS_EXT3:  return "EXT3";
        case FS_EXT4:  return "EXT4";
        case FS_EXFAT: return "exFAT";
        default:       return "UNKNOWN";
    }
}

void filesystem_detect_all(void) {
    for (partition_device_t *part = partition_get_list(); part; part = part->next) {
        part->filesystem = filesystem_detect(part);

        log_kernel("Filesystem detected: %s -> %s\n", part->block.name, filesystem_get_name(part->filesystem));
    }
}