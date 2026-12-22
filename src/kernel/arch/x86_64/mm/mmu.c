#include <paging.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <pmm.h>
#include <string.h>
#include <panic.h>
#include <task.h>
#include <kprint.h>
#include <bootinfo.h>
#include <hhdm.h>

extern char __user_start[];
extern char __user_text_end[];

uint64_t *pml4;

static bool paging_live = false;

static inline uint64_t kvirt_to_phys(void *p) {
    return (uint64_t)p - KERNEL_OFFSET;
}

static inline uint64_t *table_virt(uint64_t phys) {
    if (paging_live) {
        return (uint64_t*)(phys + HHDM_BASE);
    }
    return (uint64_t*)(phys + KERNEL_OFFSET);
}

void *phys_to_virt(uint64_t phys) {
    return (void*)(phys + HHDM_BASE);
}

static uint64_t *new_table(uint64_t *phys_out) {
    uint64_t *t;

    if (paging_live) {
        uint64_t phys = pmm_alloc_page();
        
        if (!phys) {
            return 0;
        }
        t = phys_to_virt(phys);

        *phys_out = phys;
    } else {
        t = alloc_page();
        if (!t) {
            return 0;
        }
        *phys_out = kvirt_to_phys(t);
    }

    memset(t, 0, PAGE_SIZE);

    return t;
}

static uint64_t *clone_table_tree(uint64_t *src, unsigned level, uint64_t *phys_out) {
    uint64_t *dst = new_table(phys_out);

    if (!dst) {
        return NULL;
    }

    memcpy(dst, src, PAGE_SIZE);

    if (level <= 1) {
        return dst;
    }

    for (size_t i = 0; i < 512; i++) {
        uint64_t entry = src[i];

        if (!(entry & PAGE_PRESENT)) {
            continue;
        }

        if (entry & PAGE_HUGE) {
            continue;
        }

        uint64_t child_phys;
        uint64_t *child_src = table_virt(entry & ADDR_MASK);
        uint64_t *child_dst = clone_table_tree(child_src, level - 1, &child_phys);

        if (!child_dst) {
            return NULL;
        }

        dst[i] = (entry & ~ADDR_MASK) | (child_phys & ADDR_MASK);
    }

    return dst;
}

uint64_t address_space_create(void) {
    if (!pml4) {
        return 0;
    }

    uint64_t root_phys;
    uint64_t *root = new_table(&root_phys);

    if (!root) {
        return 0;
    }

    for (size_t i = 256; i < 512; i++) {
        root[i] = pml4[i];
    }

    for (size_t i = 0; i < 256; i++) {
        if (!(pml4[i] & PAGE_PRESENT)) {
            continue;
        }

        uint64_t low_phys;
        uint64_t *low = clone_table_tree(table_virt(pml4[i] & ADDR_MASK), 3, &low_phys);

        if (!low) {
            return 0;
        }

        root[i] = (pml4[i] & ~ADDR_MASK) | (low_phys & ADDR_MASK);
    }

    return root_phys;
}

static uint64_t *next_level(uint64_t *table, uint64_t idx, uint64_t flags) {
    uint64_t e = table[idx];

    if (!(e & PAGE_PRESENT)) {
        uint64_t phys;

        if (!new_table(&phys)) {
            return 0;
        }

        e = phys | PAGE_PRESENT | PAGE_RW | (flags & PAGE_USER);
        table[idx] = e;
    } else {
        if (e & PAGE_HUGE) {
            return 0;
        }

        if ((flags & PAGE_USER) && !(e & PAGE_USER)) {
            table[idx] = e | PAGE_USER;
        }
    }

    return table_virt(table[idx] & ADDR_MASK);
}

bool map_huge_2m(uint64_t virt, uint64_t phys, uint64_t flags) {
    const uint64_t HUGE_SIZE = 0x200000ULL;

    if (!pml4) {
        return false;
    }

    if ((virt & (HUGE_SIZE - 1)) || (phys & (HUGE_SIZE - 1))) {
        return false;
    }

    if (phys & ~ADDR_MASK & ~(HUGE_SIZE - 1)) {
        return false;
    }

    uint64_t *pdpt = next_level(pml4, (virt >> 39) & 0x1FF, flags);

    if (!pdpt) {
        return false;
    }

    uint64_t *pd = next_level(pdpt, (virt >> 30) & 0x1FF, flags);

    if (!pd) {
        return false;
    }

    uint64_t index = (virt >> 21) & 0x1FF;

    if (pd[index] & PAGE_PRESENT) {
        return false;
    }

    pd[index] = (phys & ADDR_MASK) | flags | PAGE_PRESENT | PAGE_HUGE;

    if (paging_live) {
        asm volatile("invlpg (%0)" :: "r"(virt) : "memory");
    }

    return true;
}


static bool map_page_internal(uint64_t *root, uint64_t virt, uint64_t phys, uint64_t flags) {
    if (!root || (virt & 0xFFF) || (phys & 0xFFF)) {
        return false;
    }

    uint64_t pml4_i = (virt >> 39) & 0x1FF;
    uint64_t pdpt_i = (virt >> 30) & 0x1FF;
    uint64_t pd_i   = (virt >> 21) & 0x1FF;
    uint64_t pt_i   = (virt >> 12) & 0x1FF;

    uint64_t *pdpt = next_level(root, pml4_i, flags);

    if (!pdpt) {
        return false;
    }

    uint64_t *pd = next_level(pdpt, pdpt_i, flags);

    if (!pd) {
        return false;
    }

    uint64_t *pt = next_level(pd, pd_i, flags);
    if (!pt) return false;

    if (pt[pt_i] & PAGE_PRESENT) {
        return false;
    }

    pt[pt_i] = (phys & ADDR_MASK) | flags | PAGE_PRESENT;

    if (root == pml4) {
        asm volatile("invlpg (%0)" :: "r"(virt) : "memory");
    }

    return true;
}

uint64_t get_max_ram_address(void) {
    if (!boot_info) {
        return 0;
    }

    uint16_t entries = boot_info->mem_entires;

    if (entries > MAX_MEMORY_ENTRIES) {
        entries = MAX_MEMORY_ENTRIES;
    }

    uint64_t max_addr = 0;
    
    const uint8_t *ptr = boot_info->mem;

    for (uint16_t i = 0; i < entries; i++) {
        uint64_t base;
        uint64_t lenght;
        uint32_t type;

        memcpy(&base, ptr, 8);
        memcpy(&lenght, ptr + 8, 8);
        memcpy(&type, ptr + 16, 4);

        if (type == 1 && lenght != 0 && base <= UINT16_MAX - lenght) {
            uint64_t end = base + lenght;

            if (end > max_addr) {
                max_addr = end;
            }
        }

        ptr += 24;
    }

    return max_addr;
}

bool map_page_in(uint64_t *root, uint64_t virt, uint64_t phys, uint64_t flags) {
    return map_page_internal(root, virt, phys, flags);
}

bool unmap_page_in(uint64_t *root, uint64_t virt) {
    if (!root || (virt & 0xFFF)) {
        return false;
    }

    uint64_t e = root[(virt >> 39) & 0x1FF];

    if (!(e & PAGE_PRESENT)) {
        return false;
    }

    uint64_t *pdpt = table_virt(e & ADDR_MASK);

    e = pdpt[(virt >> 30) & 0x1FF];
    if (!(e & PAGE_PRESENT)) {
        return false;
    }

    uint64_t *pd = table_virt(e & ADDR_MASK);

    e = pd[(virt >> 21) & 0x1FF];
    if (!(e & PAGE_PRESENT) || (e & PAGE_HUGE)) {
        return false;
    }

    uint64_t *pt = table_virt(e & ADDR_MASK);

    if (!(pt[(virt >> 12) & 0x1FF] & PAGE_PRESENT)) {
        return false;
    }

    pt[(virt >> 12) & 0x1FF] = 0;

    if (root == pml4) {
        asm volatile("invlpg (%0)" :: "r"(virt) : "memory");
    }

    return true;
}

uint64_t get_pte_in(uint64_t *root, uint64_t virt) {
    if (!root) {
        return 0;
    }

    uint64_t e = root[(virt >> 39) & 0x1FF];
    if (!(e & PAGE_PRESENT)) {
        return 0;
    }

    uint64_t *pdpt = table_virt(e & ADDR_MASK);

    e = pdpt[(virt >> 30) & 0x1FF];
    if (!(e & PAGE_PRESENT)) {
        return 0;
    }

    uint64_t *pd = table_virt(e & ADDR_MASK);

    e = pd[(virt >> 21) & 0x1FF];

    if (!(e & PAGE_PRESENT)) {
        return 0;
    }

    if (e & PAGE_HUGE) {
        return e;
    }

    uint64_t *pt = table_virt(e & ADDR_MASK);

    return pt[(virt >> 12) & 0x1FF];
}

uint64_t virt_to_phys_in(uint64_t *root, uint64_t virt) {
    uint64_t e = get_pte_in(root, virt);

    if (!(e & PAGE_PRESENT)) {
        return 0;
    }

    if (e & PAGE_HUGE) {
        return (e & ADDR_MASK & ~0x1FFFFFULL) + (virt & 0x1FFFFFULL);
    }

    return (e & ADDR_MASK) + (virt & 0xFFF);
}

bool map_page(uint64_t virt, uint64_t phys, uint64_t flags) {
    return map_page_in(pml4, virt, phys, flags & ~PAGE_USER);
}

bool user_map_page(uint64_t virt, uint64_t phys, uint64_t flags) {
    return map_page_in(pml4, virt, phys, flags | PAGE_USER);
}

bool alloc_map_page(uint64_t virt, uint64_t flags) {
    uint64_t phys = pmm_alloc_pages(1);

    if (!phys) {
        return false;
    }

    bool success;

    if (flags & PAGE_USER) {
        success = user_map_page(virt, phys, flags);
    } else {
        success = map_page(virt, phys, flags);
    }

    if (!success) {
        pmm_free_page(phys);
        return false;
    }

    return true;
}

bool unmap_page(uint64_t virt) {
    return unmap_page_in(pml4, virt);
}

bool alloc_map_pages(uint64_t virt, size_t count, uint64_t flags) {
    if (count == 0 || (virt & 0xFFF)) {
        return false;
    }

    if (count > (UINT64_MAX - virt) / PAGE_SIZE) {
        return false;
    }

    size_t mapped = 0;

    for (; mapped < count; mapped++) {
        if (!alloc_map_page(virt + mapped * PAGE_SIZE, flags)) {
            break;
        }
    }

    if (mapped != count) {
        for (size_t i = 0; i < mapped; i++) {
            uint64_t address = virt + i * PAGE_SIZE;
            uint64_t phys = virt_to_phys(address);

            if (unmap_page(address) && phys) {
                pmm_free_page(phys & ~0xFFFULL);
            }
        }

        return false;
    }

    return true;
}

uint64_t get_pte(uint64_t virt) {
    return get_pte_in(pml4, virt);
}

uint64_t virt_to_phys(uint64_t virt) {
    return virt_to_phys_in(pml4, virt);
}

bool user_memory_init(void) {
    if (!user_map_page(USER_CODE_ADDR, USER_CODE_ADDR, PAGE_PRESENT)) {
        return false;
    }

    uint64_t stack_phys = pmm_alloc_page();

    if (!stack_phys) {
        return false;
    }

    memset((void*)(HHDM_BASE + stack_phys), 0, PAGE_SIZE);

    if (!user_map_page(USER_STACK_ADDR, stack_phys, PAGE_PRESENT | PAGE_RW)) {
        return false;
    }

    return true;
}

bool user_map_range(uint64_t virt, uint64_t phys, size_t size, uint64_t flags) {
    if (size == 0) {
        return true;
    }

    if ((virt & 0xFFF) != (phys & 0xFFF)) {
        return false;
    }

    uint64_t page_virt = virt & ~0xFFFULL;
    uint64_t page_phys = phys & ~0xFFFULL;

    if (size > UINT64_MAX - virt) {
        return false;
    }

    uint64_t end = virt + size;
    uint64_t last_page = (end - 1) & ~0xFFFULL;

    for (;;) {
        if (!map_page_in(pml4, page_virt, page_phys, flags | PAGE_USER)) {
            return false;
        }

        if (page_virt == last_page) {
            break;
        }

        page_virt += PAGE_SIZE;
        page_phys += PAGE_SIZE;
    }

    return true;
}

bool paging_set_user_page(uint64_t *root, uint64_t virt) {
    if (!root || (virt & 0xFFF)) {
        return false;
    }

    uint64_t e = root[(virt >> 39) & 0x1FF];

    if (!(e & PAGE_PRESENT)) {
        return false;
    }

    root[(virt >> 39) & 0x1FF] |= PAGE_USER;

    uint64_t *pdpt = table_virt(e & ADDR_MASK);

    e = pdpt[(virt >> 30) & 0x1FF];

    if (!(e & PAGE_PRESENT) || (e & PAGE_HUGE)) {
        return false;
    }

    pdpt[(virt >> 30) & 0x1FF] |= PAGE_USER;

    uint64_t *pd = table_virt(e & ADDR_MASK);

    e = pd[(virt >> 21) & 0x1FF];

    if (!(e & PAGE_PRESENT) || (e & PAGE_HUGE)) {
        return false;
    }

    pd[(virt >> 21) & 0x1FF] |= PAGE_USER;

    uint64_t *pt = table_virt(e & ADDR_MASK);

    uint64_t index = (virt >> 12) & 0x1FF;

    if (!(pt[index] & PAGE_PRESENT)) {
        return false;
    }

    pt[index] |= PAGE_USER;

    if (root == pml4) {
        asm volatile("invlpg (%0)" :: "r"(virt) : "memory");
    }

    return true;
}

bool paging_set_user_page_permissions(uint64_t *root, uint64_t virt, bool writable) {
    if (!root || (virt & 0xFFF)) {
        return false; false;
    }

    uint64_t i4 = (virt >> 39) & 0x1FF;
    uint64_t i3 = (virt >> 30) & 0x1FF;
    uint64_t i2 = (virt >> 21) & 0x1FF;
    uint64_t i1 = (virt >> 12) & 0x1FF;
    
    uint64_t e = root[i4];

    if (!(e & PAGE_PRESENT)) {
        return false;
    }

    root[i4] |= PAGE_USER | PAGE_RW;

    uint64_t *pdpt = table_virt(e & ADDR_MASK);

    e = pdpt[i3];

    if (!(e & PAGE_PRESENT) || (e & PAGE_HUGE)) {
        return false;
    }

    pdpt[i3] |= PAGE_USER | PAGE_RW;

    uint64_t *pd = table_virt(e & ADDR_MASK);

    e = pd[i2];

    if (!(e & PAGE_PRESENT) || (e & PAGE_HUGE)) {
        return false;
    }

    pd[i2] |= PAGE_USER | PAGE_RW;

    uint64_t *pt = table_virt(e & ADDR_MASK);

    if (!(pt[i1] & PAGE_PRESENT)) {
        return false;
    }

    pt[i1] |= PAGE_USER;

    if (writable) {
        pt[i1] |= PAGE_RW;
    } else {
        pt[i1] &= ~PAGE_RW;
    }

    if (root == pml4) {
        asm volatile("invlpg (%0)" :: "r"(virt) : "memory");
    }

    return true;
}

bool task_user_code_prepare(struct task *task) {
    if (!task || !task->cr3) {
        return false;
    }

    uint64_t start = (uint64_t)__user_start;
    uint64_t end = (uint64_t)__user_text_end;

    if (start >= end) {
        return false;
    }

    uint64_t *root = (uint64_t *)phys_to_virt(task->cr3);
    uint64_t page_start = start & ~(PAGE_SIZE - 1);

    if (end > UINT64_MAX - (PAGE_SIZE - 1)) {
        return false;
    }

    uint64_t page_end = (end + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);

    for (uint64_t virt = page_start; virt < page_end; virt += PAGE_SIZE) {

        if (!virt_to_phys_in(root, virt)) {
            return false;
        }

        if (!paging_set_user_page_permissions(root, virt, false)) {
            return false;
        }
    }

    return true;
}

void paging_switch_address_space(uint64_t root_phys) {
    if (!root_phys) {
        root_phys = kvirt_to_phys(pml4);
    }

    if (root_phys & 0xFFF) {
        panic("Paging: Invalid CR3 address");
        return;
    }

    asm volatile("mov %0, %%cr3" :: "r"(root_phys) : "memory");
}

void paging_init(void) {
    uint64_t pml4_phys;
    pml4 = new_table(&pml4_phys);

    if (!pml4) {
        panic("Failed to allocate PML4!\n");
    }

    if (!map_huge_2m(0, 0, PAGE_RW)) {
        panic("Failed to create identity mapping!\n");
    }

    uint64_t max_phys = get_max_ram_address();

    if (max_phys == 0) {
        panic("Could not detect physical memory!\n");
    }

    if (!hhdm_init(max_phys)) {
        panic("Failed to initialize HHDM!\n");
    }

    uint64_t kernel_end_phys = (uint64_t)__kernel_end - KERNEL_OFFSET;

    for (uint64_t p = KERNEL_LMA; p < kernel_end_phys; p += PAGE_SIZE) {
        if (!map_page(p + KERNEL_OFFSET, p, PAGE_RW)) {
            panic("Failed to map kernel!\n");
        }
    }

    if (!(pml4[511] & PAGE_PRESENT)) {
        panic("Higher half PDPT missing!\n");
    }

    if (boot_info->fb_pdpt_entry & PAGE_PRESENT) {
        uint64_t *high_pdpt = table_virt(pml4[511] & ADDR_MASK);
        high_pdpt[509] = boot_info->fb_pdpt_entry;
    }

    asm volatile("mov %0, %%cr3" :: "r"(pml4_phys) : "memory");

    paging_live = true;

    if (!user_map_range(USER_CODE_ADDR, USER_CODE_ADDR, 4, PAGE_PRESENT)) {
        panic("Failed to map user code!\n");
    }

    return;
}