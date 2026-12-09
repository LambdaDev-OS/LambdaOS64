#ifndef GDT_H
#define GDT_H

#include <stdint.h>

#define KERNEL_STACK_DEFAULT_SIZE (16 * 1024)
#define KERNEL_STACK_MAX_SIZE     (1024 * 1024)

struct __attribute__((packed)) gdt_entry {
    uint16_t limit_low;
    uint16_t base_low;
    uint8_t  base_mid;
    uint8_t  access;
    uint8_t  granularity;  
    uint8_t  base_high;
};

struct __attribute__((packed)) gdt_tss_entry {
    uint16_t limit_low;
    uint16_t base_low;
    uint8_t base_mid;
    uint8_t access;
    uint8_t granularity;
    uint8_t base_high;
    uint32_t base_upper;
    uint32_t reserved;
};

struct __attribute__((packed)) gdt_ptr {
    uint16_t limit;
    uint64_t base;
};

_Static_assert(sizeof(struct gdt_tss_entry) == 16, "Invalid TSS descriptor size");

void gdt_init(void);
void tss_set_kernel_stack(uint64_t stack_top);

extern void gdt_load_and_jump(void *desc);
extern void tss_load(void);

#endif
