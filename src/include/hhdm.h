#ifndef HHDM_H
#define HHDM_H

#include <stdint.h>
#include <stdbool.h>

#define HHDM_BASE 0xFFFF800000000000ULL
#define HHDM_HUGE_SIZE 0x200000ULL

bool hhdm_init(uint64_t max_phys_addr);
bool hhdm_contains(uint64_t phys);

void *hhdm_phys_to_virt(uint64_t phys);

uint64_t hhdm_virt_to_phys(const void *virt);
uint64_t hhdm_get_size(void);

#endif