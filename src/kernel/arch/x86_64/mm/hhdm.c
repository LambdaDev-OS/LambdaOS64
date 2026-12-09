#include <hhdm.h>
#include <paging.h>
#include <stdint.h>
#include <stdbool.h>

static uint64_t hhdm_size = 0;
static bool hhdm_initialized = false;

extern uint64_t *pml4;

bool hhdm_init(uint64_t max_phys_addr) {
    if (hhdm_initialized || !pml4 || max_phys_addr == 0) {
        return false;
    }

    if (max_phys_addr > UINT64_MAX - (HHDM_HUGE_SIZE - 1)) {
        return false;
    }

    uint64_t aligned_size = (max_phys_addr + HHDM_HUGE_SIZE - 1) & ~(HHDM_HUGE_SIZE - 1);

    for (uint64_t phys = 0; phys < aligned_size;
        phys += HHDM_HUGE_SIZE) {

        if (!map_huge_2m(HHDM_BASE + phys, phys, PAGE_RW)) {
            return false;
        }
    }

    hhdm_size = aligned_size;
    hhdm_initialized = true;

    return true;
}

void *hhdm_phys_to_virt(uint64_t phys) {
    if (!hhdm_initialized || phys >= hhdm_size) {
        return 0;
    }

    return (void *)(HHDM_BASE + phys);
}

uint64_t hhdm_virt_to_phys(const void *virt) {
    uint64_t address = (uint64_t)virt;

    if (address < HHDM_BASE || address - HHDM_BASE >= hhdm_size) {
        return 0;
    }

    return address - HHDM_BASE;
}

bool hhdm_contains(uint64_t phys) {
    return hhdm_initialized && phys < hhdm_size;
}

uint64_t hhdm_get_size(void) {
    return hhdm_size;
}
