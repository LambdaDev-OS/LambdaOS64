// paging.h
#pragma once

#include <stdint.h>
#include <stdbool.h>

#define PAGE_WRITE    (1ULL << 1)
#define PAGE_PRESENT  (1ULL << 0)
#define PAGE_RW       (1ULL << 1)
#define PAGE_USER     (1ULL << 2)
#define PAGE_NX       (1ULL << 63)
#define PAGE_PWT (1ULL << 3)  // Page-level Write-Through
#define PAGE_PCD (1ULL << 4)  // Page-level Cache Disable

#define USER_STACK_TOP  (USER_STACK_ADDR + PAGE_SIZE)

#define PAGE_POOL_BASE 0x01000000

#define KERNEL_LMA    0x00100000ULL
#define KERNEL_OFFSET 0xFFFFFFFF7FF00000ULL
#define PAGE_HUGE   (1ULL << 7)
#define ADDR_MASK   0x000FFFFFFFFFF000ULL

#define HHDM_SIZE 0x40000000ULL

#define PAGE_SIZE 4096
#define USER_STACK_SIZE (16 * 1024)

struct task;

extern uint64_t* pml4;
extern uint8_t page_pool[];
extern char __kernel_end[];

void *alloc_page();
void *phys_to_virt(uint64_t phys);

bool user_map_page(uint64_t virt, uint64_t phys, uint64_t flags);
bool map_page(uint64_t virt, uint64_t phys, uint64_t flags);
bool unmap_page_in(uint64_t *root, uint64_t virt);
bool map_page_in(uint64_t *root, uint64_t virt, uint64_t phys, uint64_t flags);
bool map_huge_2m(uint64_t virt, uint64_t phys, uint64_t flags);
bool task_user_code_prepare(struct task *task);

void paging_init(void);
void paging_switch_address_space(uint64_t root_phys);

uint64_t get_max_ram_address(void);
uint64_t address_space_create(void);
uint64_t virt_to_phys(uint64_t virt);
uint64_t get_pte(uint64_t virt);
uint64_t virt_to_phys_in(uint64_t *root, uint64_t virt);