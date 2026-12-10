#include <rom.h>
#include <atapi.h>
#include <devfs.h>
#include <stdint.h>
#include <string.h>
#include <kprint.h>

extern block_device_t rom_disk;

static int rom_block_read(void *ctx, uint64_t lba, uint32_t count, void *buffer) {
    atapi_device_t *device = (atapi_device_t*)ctx;

    if (lba > UINT32_MAX) {
        return -1;
    }

    if (!atapi_read_blocks(device, (uint32_t)lba, count, buffer)) {
        return -1;
    }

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
    rom_disk.sector_size = sector_size;
    rom_disk.sector_count = sector_count;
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
