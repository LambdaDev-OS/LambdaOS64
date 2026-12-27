#include <rom.h>
#include <atapi.h>
#include <devfs.h>
#include <stdint.h>
#include <string.h>
#include <kprint.h>
#include <heap.h>
#include <block.h>

static int rom_block_read(void *ctx, uint64_t lba, uint32_t count, void *buffer) {
    atapi_device_t *device = (atapi_device_t *)ctx;

    if (!device || !device->present || !buffer || count == 0) {
        return -1;
    }

    uint64_t start_byte = lba * 512ULL;
    uint64_t total_bytes = (uint64_t)count * 512ULL;

    if (lba > UINT64_MAX / 512ULL || total_bytes / 512ULL != count) {
        return -1;
    }

    uint64_t first_atapi_lba = start_byte / 2048ULL;
    uint64_t last_atapi_lba = (start_byte + total_bytes - 1) / 2048ULL;
    uint64_t atapi_count = last_atapi_lba - first_atapi_lba + 1;

    if (first_atapi_lba > UINT32_MAX || atapi_count > UINT32_MAX) {
        return -1;
    }

    uint64_t temp_size = atapi_count * 2048ULL;

    if (temp_size > SIZE_MAX) {
        return -1;
    }

    uint8_t *temp = kmalloc((size_t)temp_size);

    if (!temp) {
        return -1;
    }

    if (!atapi_read_blocks(device, (uint32_t)first_atapi_lba, (uint32_t)atapi_count, temp)) {
        kfree(temp);
        return -1;
    }

    uint64_t offset = start_byte % 2048ULL;

    memcpy(buffer, temp + offset, (size_t)total_bytes);

    kfree(temp);
    return 0;
}

void rom_init(void) {
    for (size_t i = 0; i < atapi_device_count; i++) {
        atapi_device_t *device = atapi_get_device(i);
        uint32_t sector_size = 0;
        uint32_t sector_count = 0;
        bool ok = false;

        for (int attempt = 0; attempt < 3 && !ok; attempt++) {
            ok = atapi_read_capacity(device, &sector_size, &sector_count);
        }

        if (!ok) {
            log_kernel("ROM: No medium in drive %u.\n", (unsigned)i);
            continue;
        }

        block_device_t *disk = kcalloc(1, sizeof(*disk));
        char *name = kmalloc(16);

        if (!disk || !name) {
            kfree(disk);
            kfree(name);
            return;
        }

        snprintf(name, 16, "sr%u", (unsigned)i);

        disk->name = name;
        disk->sector_size = 512;
        disk->sector_count = (uint64_t)sector_count * 4;
        disk->read = rom_block_read;
        disk->write = NULL;
        disk->ctx = device;

        if (block_device_register(disk) != 0) {
            log_error("ROM: Could not register %s\n", name);
            kfree(name);
            kfree(disk);
        }
    }
}