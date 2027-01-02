#ifndef EFIBOOT_H
#define EFIBOOT_H

#include <bootinfo.h>
#include <efi.h>
#include <colorsefi.h>
#include <gopefi.h>
#include <stdint.h>
#include <stddef.h>

#define PAGE_SIZE       0x1000ULL
#define HUGE_SIZE       0x200000ULL
#define ONE_GB          0x40000000ULL

#define BOOT_INFO_ADDR  0x3000ULL

#define KERNEL_LMA      0x00100000ULL
#define KERNEL_OFFSET   0xFFFFFFFF7FF00000ULL

#define HHDM_BASE       0xFFFF800000000000ULL
#define FB_VIRT_BASE    0xFFFFFFFF40000000ULL

#define PAGE_PRESENT    0x001ULL
#define PAGE_RW         0x002ULL
#define PAGE_HUGE       0x080ULL
#define ADDR_MASK       0x000FFFFFFFFFF000ULL

#define BL_ERR(st, msg) \
    efi_print(st, EFI_COLOR_WHITE "<" EFI_COLOR_RED " ERROR " EFI_COLOR_WHITE "> " msg "\r\n")

#define BL_INFO(st, msg) \
    efi_print(st, EFI_COLOR_WHITE "<" EFI_COLOR_LIGHTBLUE " BOOTLOADER " EFI_COLOR_WHITE "> " msg "\r\n")

typedef struct {
    UINT64 phys_start;
    UINT64 phys_end;
    UINT64 entry;
} kernel_image_t;

static inline UINT64 *table_ptr(UINT64 phys) {
    return (UINT64 *)(UINTN)phys;
}

// memory.c
void efi_zero_memory(void *ptr, UINT64 size);
UINT64 align_down(UINT64 value, UINT64 alignment);
UINT64 align_up(UINT64 value, UINT64 alignment);

// elf.c
EFI_STATUS load_kernel(EFI_SYSTEM_TABLE *SystemTable, EFI_FILE_PROTOCOL *KernelFile, kernel_image_t *kernel);

// paging.c
UINT64 allocate_table_page(EFI_SYSTEM_TABLE *SystemTable);
UINT64 setup_paging(EFI_SYSTEM_TABLE *SystemTable, UINT64 max_phys, const kernel_image_t *kernel);

// bootinfo.c
extern BootInfo *boot_info;
EFI_STATUS bootinfo_init(EFI_SYSTEM_TABLE *SystemTable, EFI_GRAPHICS_OUTPUT_PROTOCOL *gop);
BOOLEAN setup_framebuffer(EFI_SYSTEM_TABLE *SystemTable, EFI_GRAPHICS_OUTPUT_PROTOCOL *gop);
UINT64 find_max_phys(EFI_MEMORY_DESCRIPTOR *map, UINTN map_size, UINTN descriptor_size);
void fill_memory_map(EFI_MEMORY_DESCRIPTOR *map, UINTN map_size, UINTN descriptor_size);

#endif