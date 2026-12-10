#ifndef LAMBDAISO_MBR_H
#define LAMBDAISO_MBR_H

#include "partition.h"

int mbr_write_bootcode(const char *iso_path, const char *bootcode_path);
int mbr_write_partitions(const char *iso_path, const PartitionTable *table);

#endif
