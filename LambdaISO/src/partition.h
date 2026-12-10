#ifndef LAMBDAISO_PARTITION_H
#define LAMBDAISO_PARTITION_H

#include <stdint.h>

#define MAX_PARTITIONS 4

typedef struct {
    char filesystem[16];
    char label[32];
    uint8_t partition_type;
    uint32_t start_lba;
    uint32_t sector_count;
} IsoPartition;

typedef struct {
    IsoPartition partitions[MAX_PARTITIONS];
    int count;
} PartitionTable;

void partition_init(PartitionTable *table);

int partition_add(PartitionTable *table, const char *filesystem, const char *size, const char *label);
int partition_calculate(PartitionTable *table, uint64_t iso_size);

#endif