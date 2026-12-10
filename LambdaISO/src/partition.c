#include "partition.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <limits.h>
#include <strings.h>

#define MBR_SECTOR_SIZE 512
#define ALIGN_SECTORS 2048

void partition_init(PartitionTable *table) {
    memset(table, 0, sizeof(*table));
}

static int filesystem_type(const char *name, uint8_t *type) {
    if (strcasecmp(name, "FAT12") == 0) {
        *type = 0x01;
    } else if (strcasecmp(name, "FAT16") == 0) {
        *type = 0x06;
    } else if (strcasecmp(name, "FAT32") == 0) {
        *type = 0x0C;
    } else if (strcasecmp(name, "exFAT") == 0) {
        *type = 0x07;
    } else {
        return 1;
    }

    return 0;
}

static int parse_size(const char *text, uint32_t *sectors) {
    char *end;
    unsigned long long value = strtoull(text, &end, 10);

    if (end == text || value == 0) {
        return 1;
    }

    unsigned long long multiplier;

    if (*end == '\0') {
        return 1;
    } else if (strcasecmp(end, "K") == 0) {
        multiplier = 1024ULL;
    } else if (strcasecmp(end, "M") == 0) {
        multiplier = 1024ULL * 1024;
    } else if (strcasecmp(end, "G") == 0) {
        multiplier = 1024ULL * 1024 * 1024;
    } else {
        return 1;
    }

    if (value > UINT64_MAX / multiplier) {
        return 1;
    }

    unsigned long long bytes = value * multiplier;

    if (bytes % MBR_SECTOR_SIZE != 0) {
        return 1;
    }

    unsigned long long count = bytes / MBR_SECTOR_SIZE;

    if (count > UINT32_MAX) {
        return 1;
    }

    *sectors = (uint32_t)count;
    return 0;
}

int partition_add(PartitionTable *table, const char *filesystem, const char *size, const char *label) {
    if (table->count >= MAX_PARTITIONS) {
        fprintf(stderr, "Maximum of 4 partitions reached.\n");
        return 1;
    }

    if (!label || strlen(label) == 0 ||
        strlen(label) >= sizeof(table->partitions[0].label)) {
        fprintf(stderr, "Invalid partition label.\n");
        return 1;
    }

    IsoPartition *p = &table->partitions[table->count];

    if (filesystem_type(filesystem, &p->partition_type) != 0) {
        fprintf(stderr, "Unsupported filesystem: %s\n", filesystem);
        return 1;
    }

    if (strlen(filesystem) >= sizeof(p->filesystem)) {
        return 1;
    }

    if (parse_size(size, &p->sector_count) != 0) {
        fprintf(stderr, "Invalid partition size: %s\n", size);
        return 1;
    }

    strcpy(p->filesystem, filesystem);
    strcpy(p->label, label);

    table->count++;
    return 0;
}

static uint64_t align_up(uint64_t value, uint64_t alignment) {
    return ((value + alignment - 1) / alignment) * alignment;
}

int partition_calculate(PartitionTable *table, uint64_t iso_size) {
    uint64_t current_lba = align_up((iso_size + MBR_SECTOR_SIZE - 1) / MBR_SECTOR_SIZE, ALIGN_SECTORS);

    for (int i = 0; i < table->count; i++) {
        IsoPartition *p = &table->partitions[i];

        if (current_lba > UINT32_MAX || p->sector_count > UINT32_MAX - current_lba) {
            fprintf(stderr, "Partition exceeds MBR address limits.\n");
            return 1;
        }

        p->start_lba = (uint32_t)current_lba;

        current_lba = align_up(current_lba + p->sector_count, ALIGN_SECTORS);
    }

    return 0;
}
