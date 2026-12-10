#ifndef LAMBDAISO_STAGE2_H
#define LAMBDAISO_STAGE2_H

#include <stdint.h>

int stage2_write(const char *iso_path, const char *stage2_path, uint32_t start_lba);

#endif