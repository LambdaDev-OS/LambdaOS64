#ifndef PMM_H
#define PMM_H

#include <stdint.h>
#include <stddef.h>

#define MAX_PAGES (1024 * 1024)   

#define USER_RESERVE_START 0x400000ULL
#define USER_RESERVE_END   0x600000ULL
#define PMM_MAX_PHYS HHDM_SIZE

#define USER_CODE_ADDR  0x400000ULL
#define USER_STACK_ADDR 0x800000ULL

#define PAGE_POOL_PAGES 256
#define PAGE_POOL_BASE 0x01000000

void pmm_init(uint64_t mem_size);
void pmm_free_page(uint64_t phys);
void pmm_free(void* ptr);

void *pmm_alloc(size_t size);

uint64_t pmm_alloc_page(void);
uint64_t pmm_alloc_contiguous(uint32_t pages);
uint64_t pmm_alloc_pages(uint64_t count);

extern char __kernel_phys_start[];
extern char __kernel_phys_end[];

#endif
