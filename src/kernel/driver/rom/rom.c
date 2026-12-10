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

}
