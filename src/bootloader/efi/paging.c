#include <efiboot.h>

static UINT64 pml4_phys = 0;
static UINT64 max_phys_addr = 0;

UINT64 allocate_table_page(EFI_SYSTEM_TABLE *SystemTable) {
    EFI_PHYSICAL_ADDRESS address = max_phys_addr - PAGE_SIZE;
    EFI_STATUS status = SystemTable->BootServices->AllocatePages(AllocateMaxAddress, EfiLoaderData, 1, &address);

    if (status != EFI_SUCCESS) {
        return 0;
    }

    efi_zero_memory((void *)(UINTN)address, PAGE_SIZE);

    return address;
}

static UINT64 *get_or_create_table(EFI_SYSTEM_TABLE *SystemTable, UINT64 *parent, UINT64 index) {
    UINT64 entry = parent[index];

    if (entry & PAGE_PRESENT) {
        if (entry & PAGE_HUGE) {
            return 0;
        }

        return table_ptr(entry & ADDR_MASK);
    }

    UINT64 phys = allocate_table_page(SystemTable);

    if (!phys) {
        return 0;
    }

    parent[index] = phys | PAGE_PRESENT | PAGE_RW;

    return table_ptr(phys);
}

static BOOLEAN map_2m(EFI_SYSTEM_TABLE *SystemTable, UINT64 virt, UINT64 phys) {
    if ((virt & (HUGE_SIZE - 1)) || (phys & (HUGE_SIZE - 1))) {
        return 0;
    }

    UINT64 *pml4 = table_ptr(pml4_phys);
    UINT64 *pdpt = get_or_create_table(SystemTable, pml4, (virt >> 39) & 0x1FF);

    if (!pdpt) {
        return 0;
    }

    UINT64 *pd = get_or_create_table(SystemTable, pdpt, (virt >> 30) & 0x1FF);

    if (!pd) {
        return 0;
    }

    UINT64 index = (virt >> 21) & 0x1FF;

    if (pd[index] & PAGE_PRESENT) {
        return 0;
    }

    pd[index] = (phys & ADDR_MASK) | PAGE_PRESENT | PAGE_RW | PAGE_HUGE;

    return 1;
}

static BOOLEAN map_4k(EFI_SYSTEM_TABLE *SystemTable, UINT64 virt, UINT64 phys) {
    if ((virt & (PAGE_SIZE - 1)) || (phys & (PAGE_SIZE - 1))) {
        return 0;
    }

    UINT64 *pml4 = table_ptr(pml4_phys);
    UINT64 *pdpt = get_or_create_table(SystemTable, pml4, (virt >> 39) & 0x1FF);

    if (!pdpt) {
        return 0;
    }

    UINT64 *pd = get_or_create_table(SystemTable, pdpt, (virt >> 30) & 0x1FF);

    if (!pd) {
        return 0;
    }

    UINT64 *pt = get_or_create_table(SystemTable, pd, (virt >> 21) & 0x1FF);

    if (!pt) {
        return 0;
    }

    UINT64 index = (virt >> 12) & 0x1FF;

    if (pt[index] & PAGE_PRESENT) {
        return 0;
    }

    pt[index] = (phys & ADDR_MASK) | PAGE_PRESENT | PAGE_RW;

    return 1;
}

UINT64 setup_paging(EFI_SYSTEM_TABLE *SystemTable, UINT64 max_phys, const kernel_image_t *kernel) {
    max_phys_addr = max_phys;
    pml4_phys = allocate_table_page(SystemTable);

    if (!pml4_phys) {
        return 0;
    }

    UINT64 limit = align_up(max_phys_addr, HUGE_SIZE);

    for (UINT64 phys = 0; phys < limit; phys += HUGE_SIZE) {
        if (!map_2m(SystemTable, phys, phys)) {
            return 0;
        }
    }

    for (UINT64 phys = 0; phys < limit; phys += HUGE_SIZE) {
        if (!map_2m(SystemTable, HHDM_BASE + phys, phys)) {
            return 0;
        }
    }

    UINT64 start = align_down(kernel->phys_start, PAGE_SIZE);
    UINT64 end = align_up(kernel->phys_end, PAGE_SIZE);

    for (UINT64 phys = start; phys < end; phys += PAGE_SIZE) {
        if (!map_4k(SystemTable, KERNEL_OFFSET + phys, phys)) {
            return 0;
        }
    }

    return pml4_phys;
}