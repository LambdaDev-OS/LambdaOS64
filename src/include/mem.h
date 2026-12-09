#ifndef MEM_H
#define MEM_H

#include <stdint.h>
#include <stdbool.h>

#define MAGIC 0x4B545959

extern uint64_t mb;

uint64_t get_ram_size(void);
uint64_t get_memory_mb(void);

#endif