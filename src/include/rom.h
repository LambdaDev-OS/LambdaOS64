#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <block.h>

void rom_init(void);
bool rom_read_blocks(void *ctx, uint64_t lba, uint32_t count, void *buffer);