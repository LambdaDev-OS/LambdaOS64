#include <rom.h>
#include <atapi.h>
#include <devfs.h>
#include <stdint.h>
#include <string.h>
#include <kprint.h>
#include <heap.h>

extern block_device_t rom_disk;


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
    if (!atapi_cdrom.present) {
        return;
    }

    uint32_t sector_size = 0;
    uint32_t sector_count = 0;

    if (!atapi_read_capacity(&atapi_cdrom, &sector_size, &sector_count)) {
        log_kernel("ROM: Could not read CD-ROM capacity.\n");
        return;
    }

    memset(&rom_disk, 0, sizeof(rom_disk));

    rom_disk.name = "sr0";
    rom_disk.sector_size = 512;
    rom_disk.sector_count = (uint64_t)sector_count * 4;
    rom_disk.read = rom_block_read;
    rom_disk.write = NULL;
    rom_disk.ctx = &atapi_cdrom;

    if (!devfs_register_block_device("sr0", &rom_disk)) {
        log_kernel("ROM: Device registration failed.\n");
        return;
    }

    log_kernel("ROM: Registered /dev/sr0\n");
    log_kernel("ROM: Sector size: 2048 bytes\n");
}
