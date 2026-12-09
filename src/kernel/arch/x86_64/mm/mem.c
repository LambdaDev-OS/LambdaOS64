#include <stdint.h>
#include <mem.h>
#include <stdbool.h>
#include <bootinfo.h>
#include <string.h>

uint64_t get_ram_size(void) {
    if (!boot_info) {
        return 0;
    }

    uint64_t total = 0;
    uint16_t entries = boot_info->mem_entires;

    if (entries > MAX_MEMORY_ENTRIES) {
        entries = MAX_MEMORY_ENTRIES;
    }

    const uint8_t *ptr = boot_info->mem;

    for (uint16_t i = 0; i < entries; i++) {
        uint64_t base;
        uint64_t length;
        uint32_t type;

        memcpy(&base, ptr, sizeof(base));
        memcpy(&length, ptr + 8, sizeof(length));
        memcpy(&type, ptr + 16, sizeof(type));

        if (type == 1 && length != 0) {
            if (base > UINT64_MAX - length) {
                return 0;
            }

            if (total > UINT64_MAX - length) {
                return 0;
            }
            
            total += length;
        }

        ptr += 24;
    }

    return total;
}

uint64_t get_memory_mb(void) {
    return get_ram_size() / (1024 * 1024);
}

uint64_t get_memory_gb(void) {
    return get_ram_size() / (1024ULL * 1024 * 1024);
}