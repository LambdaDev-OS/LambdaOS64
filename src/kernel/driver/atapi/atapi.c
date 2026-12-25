#include <ata.h>
#include <stdint.h>
#include <string.h>
#include <heap.h>
#include <stddef.h>
#include <ports.h>
#include <atapi.h>
#include <kprint.h>
#include <tsc.h>
#include <atomic.h>

atapi_device_t atapi_cdrom = {0};

atapi_device_t *atapi_devices = NULL;
size_t atapi_device_count = 0;

atapi_device_t *atapi_get_device(size_t index) {
    if (index >= atapi_device_count) {
        return NULL;
    }

    return &atapi_devices[index];
}

static bool atapi_lock_channel(ata_channel_t *channel) {
    if (!channel) {
        return false;
    }

    uint64_t start = rdtsc();

    while (__atomic_test_and_set(&channel->busy, __ATOMIC_ACQUIRE)) {
        if (tsc_timeout(10000, start)) {
            return false;
        }

        asm volatile("pause");
    }

    return true;;
}

static void atapi_unlock_channel(ata_channel_t *channel) {
    __atomic_clear(&channel->busy, __ATOMIC_RELEASE);
}

static void atapi_end_command(ata_channel_t *channel) {
    if (!channel) {
        return;
    }

    uint64_t flags;
    asm volatile("pushfq; popq %0" : "=r"(flags));
    asm volatile("cli" ::: "memory");

    __atomic_store_n(&channel->irq_expected, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&channel->irq_fired, 0, __ATOMIC_RELEASE);

    if (flags & (1ULL << 9)) {
        asm volatile("sti" ::: "memory");
    }
}

static bool atapi_register_device(ata_channel_t *channel, uint8_t drive) {
    if (!channel) {
        log_error("ATAPI: Channel is NULL!\n");
        return false;
    }

    if (!atapi_devices) {
        log_error("ATAPI: Device list is NULL!\n");
        return false;
    }

    if (atapi_device_count >= ata_channel_count * 2) {
        log_error("ATAPI: Device list full! Count: %u Capacity: %u\n", (unsigned)atapi_device_count, (unsigned)(ata_channel_count * 2));
        return false;
    }

    atapi_device_t *device = &atapi_devices[atapi_device_count];

    memset(device, 0, sizeof(*device));

    device->channel = channel;
    device->drive = drive;
    device->present = 1;

    atapi_device_count++;

    return true;
}


bool atapi_detect_device(ata_channel_t *channel, uint8_t drive) {
    if (!channel || !atapi_lock_channel(channel)) {
        return false;
    }

    bool detected = false;
    uint16_t io = channel->io_base;

    outb(io + ATA_REG_DRIVE, drive ? 0xB0 : 0xA0);

    for (int i = 0; i < 4; i++) {
        inb(channel->control);
    }

    uint8_t status = inb(io + ATA_REG_STATUS);

    if (status == 0x00 || status == 0xFF) {
        goto cleanup;
    }

    outb(io + ATA_REG_SECCOUNT, 0);
    outb(io + ATA_REG_LBA_LOW, 0);
    outb(io + ATA_REG_LBA_MID, 0);
    outb(io + ATA_REG_LBA_HIGH, 0);

    outb(io + ATA_REG_COMMAND, ATA_CMD_IDENTIFY);


    uint64_t start = rdtsc();

    while (!tsc_timeout(10000, start)) {
        status = inb(io + ATA_REG_STATUS);

        if (status == 0x00 || status == 0xFF) {
            goto cleanup;
        }

        if (!(status & ATA_SR_BSY)) {
            break;
        }

        asm volatile("pause");
    }

    if (status & ATA_SR_BSY) {
        goto cleanup;
    }

    uint8_t mid = inb(io + ATA_REG_LBA_MID);
    uint8_t high = inb(io + ATA_REG_LBA_HIGH);

    status = inb(io + ATA_REG_STATUS);

    if (status == 0x00 || status == 0xFF) {
        goto cleanup;
    }

    detected = (mid == 0x14 && high == 0xEB) || (mid == 0x69 && high == 0x96);

cleanup:
    atapi_unlock_channel(channel);
    return detected;
}


bool atapi_identify_device(ata_channel_t *channel, uint8_t drive, uint16_t identify[256]) {
    if (!channel || !identify || !atapi_lock_channel(channel)) {
        return false;
    }

    bool success = false;
    uint16_t io = channel->io_base;
    uint8_t status;

    outb(io + ATA_REG_DRIVE, drive ? 0xB0 : 0xA0);

    for (int i = 0; i < 4; i++) {
        inb(channel->control);
    }

    status = inb(io + ATA_REG_STATUS);

    if (status == 0x00 || status == 0xFF) {
        goto cleanup;
    }

    outb(io + ATA_REG_COMMAND, ATA_CMD_IDENTIFY_PACKET);

    uint64_t start = rdtsc();

    while (!tsc_timeout(10000, start)) {
        status = inb(io + ATA_REG_STATUS);

        if (status == 0x00 || status == 0xFF) {
            goto cleanup;
        }

        if (!(status & ATA_SR_BSY)) {
            break;
        }

        asm volatile("pause");
    }

    if (status & ATA_SR_BSY) {
        goto cleanup;
    }

    if (status & ATA_SR_ERR) {
        goto cleanup;
    }

    if (!(status & ATA_SR_DRQ)) {
        goto cleanup;
    }

    for (int i = 0; i < 256; i++) {
        identify[i] = inw(io + ATA_REG_DATA);
    }

    success = true;

cleanup:
    atapi_unlock_channel(channel);
    return success;
}

bool atapi_test_unit_ready(ata_channel_t *channel, uint8_t drive) {
    if (!channel || !atapi_lock_channel(channel)) {
        return false;
    }

    bool success = false;
    uint16_t io = channel->io_base;
    uint8_t status;

    outb(io + ATA_REG_DRIVE, drive ? 0xB0 : 0xA0);

    for (int i = 0; i < 4; i++) {
        inb(channel->control);
    }

    status = inb(io + ATA_REG_STATUS);

    if (status == 0x00 || status == 0xFF) {
        goto cleanup;
    }

    outb(io + ATA_REG_FEATURES, 0);
    outb(io + ATA_REG_SECCOUNT, 0);
    outb(io + ATA_REG_LBA_LOW, 0);
    outb(io + ATA_REG_LBA_MID, 0);
    outb(io + ATA_REG_LBA_HIGH, 0x08);
    
    __atomic_store_n(&channel->irq_fired, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&channel->irq_expected, channel->irq_enabled, __ATOMIC_RELEASE);

    outb(io + ATA_REG_COMMAND, 0xA0);

    uint64_t start = rdtsc();

    while (!tsc_timeout(10000, start)) {
        status = inb(io + ATA_REG_STATUS);

        if (status == 0x00 || status == 0xFF || (status & ATA_SR_ERR)) {
            goto cleanup;
        }

        if (!(status & ATA_SR_BSY) && (status & ATA_SR_DRQ)) {
            break;
        }

        asm volatile("pause");
    }

    if ((status & (ATA_SR_BSY | ATA_SR_DRQ)) != ATA_SR_DRQ) {
        goto cleanup;
    }

    uint16_t packet[6] = {0};

    for (int i = 0; i < 6; i++) {
        outw(io + ATA_REG_DATA, packet[i]);
    }

    start = rdtsc();

    while (!tsc_timeout(10000, start)) {
        status = inb(io + ATA_REG_STATUS);

        if (status == 0x00 || status == 0xFF) {
            goto cleanup;
        }

        if (!(status & ATA_SR_BSY)) {
            success = !(status & ATA_SR_ERR);
            goto cleanup;
        }

        asm volatile("pause");
    }

cleanup:
    atapi_unlock_channel(channel);
    return success;
}

static bool atapi_wait(ata_channel_t *channel, uint8_t *status_out) {
    if (!channel) {
        return false;
    }

    uint16_t io = channel->io_base;
    uint64_t start = rdtsc();

    bool use_irq = channel->irq_enabled != 0 && __atomic_load_n(&channel->irq_expected, __ATOMIC_ACQUIRE) != 0;

    while (!tsc_timeout(10000, start)) {
        uint8_t status;

        if (use_irq) {
            if (__atomic_exchange_n(&channel->irq_fired, 0, __ATOMIC_ACQUIRE)) {
                status = channel->status;
            } else {
                uint64_t irq_start = rdtsc();

                while (!tsc_timeout(2, irq_start)) {
                    if (__atomic_exchange_n(&channel->irq_fired, 0, __ATOMIC_ACQUIRE)) {
                        status = channel->status;
                        goto check_status;
                    }

                    asm volatile("pause");
                }

                use_irq = false;
                continue;
            }
        } else {
            status = inb(io + ATA_REG_STATUS);
        }

check_status:
        if (status == 0x00 || status == 0xFF) {
            return false;
        }

        if (!(status & ATA_SR_BSY)) {
            if (status_out) {
                *status_out = status;
            }

            return true;
        }

        asm volatile("pause");
    }

    return false;
}

static void atapi_build_read12(uint16_t packet[6], uint32_t lba, uint32_t count) {
    uint8_t cdb[12] = {0};

    cdb[0] = 0xA8;

    cdb[2] = (uint8_t)(lba >> 24);
    cdb[3] = (uint8_t)(lba >> 16);
    cdb[4] = (uint8_t)(lba >> 8);
    cdb[5] = (uint8_t)lba;

    cdb[6] = (uint8_t)(count >> 24);
    cdb[7] = (uint8_t)(count >> 16);
    cdb[8] = (uint8_t)(count >> 8);
    cdb[9] = (uint8_t)count;

    for (int i = 0; i < 6; i++) {
        packet[i] = (uint16_t)cdb[i * 2] | ((uint16_t)cdb[i * 2 + 1] << 8);
    }
}

static bool atapi_get_data_phase(ata_channel_t *channel, uint8_t *reason, uint16_t *byte_count) {
    uint16_t io = channel->io_base;
    uint8_t status;

    if (!atapi_wait(channel, &status)) {
        return false;
    }

    if (status & ATA_SR_ERR) {
        return false;
    }

    if (!(status & ATA_SR_DRQ)) {
        return false;
    }

    *reason = inb(io + ATA_REG_SECCOUNT);

    *byte_count = (uint16_t)inb(io + ATA_REG_LBA_MID);
    *byte_count |= (uint16_t)inb(io + ATA_REG_LBA_HIGH) << 8;

    return true;
}

static bool atapi_read_data_phase(ata_channel_t *channel, uint8_t *buffer, uint32_t capacity, uint32_t *bytes_read) {
    uint8_t reason;
    uint16_t byte_count;

    if (!atapi_get_data_phase(channel, &reason, &byte_count)) {
        return false;
    }

    if ((reason & 0x03) != 0x02) {
        return false;
    }

    if (byte_count == 0 || byte_count > capacity) {
        return false;
    }

    uint16_t io = channel->io_base;

    for (uint32_t i = 0; i < byte_count; i += 2) {
        uint16_t word = inw(io + ATA_REG_DATA);

        buffer[i] = (uint8_t)word;

        if (i + 1 < byte_count) {
            buffer[i + 1] = (uint8_t)(word >> 8);
        }
    }

    *bytes_read = byte_count;
    return true;
}

static void atapi_delay(ata_channel_t *channel) {
    for (int i = 0; i < 4; i++) {
        inb(channel->control);
    }
}

static bool atapi_send_packet(ata_channel_t *channel, uint8_t drive, const uint16_t packet[6]) {
    uint16_t io = channel->io_base;
    uint8_t status;

    outb(io + ATA_REG_DRIVE, drive ? 0xB0 : 0xA0);
    atapi_delay(channel);

    if (!atapi_wait(channel, &status)) {
        return false;
    }

    outb(io + ATA_REG_FEATURES, 0);
    outb(io + ATA_REG_LBA_MID, 0x00);
    outb(io + ATA_REG_LBA_HIGH, 0x08);

    __atomic_store_n(&channel->irq_fired, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&channel->irq_expected, channel->irq_enabled, __ATOMIC_RELEASE);

    outb(io + ATA_REG_COMMAND, 0xA0);
    atapi_delay(channel);


    if (!atapi_wait(channel, &status)) {
        return false;
    }

    if (status & ATA_SR_ERR) {
        return false;
    }

    if (!(status & ATA_SR_DRQ)) {
        return false;
    }

    for (int i = 0; i < 6; i++) {
        outw(io + ATA_REG_DATA, packet[i]);
    }

    atapi_delay(channel);
    return true;
}

bool atapi_read_blocks(atapi_device_t *device, uint32_t lba, uint32_t count, void *buffer) {
    if (!device || !device->present || !device->channel || !buffer || count == 0) {
        return false;
    }

    if (count > UINT32_MAX / 2048) {
        return false;
    }

    if (!atapi_lock_channel(device->channel)) {
        return false;
    }

    bool success = false;
    uint8_t status = 0;
    uint16_t packet[6];

    atapi_build_read12(packet, lba, count);

    if (!atapi_send_packet(device->channel, device->drive, packet)) {
        goto cleanup;
    }

    uint32_t total = count * 2048;
    uint32_t offset = 0;

    while (offset < total) {
        uint32_t bytes_read = 0;

        if (!atapi_read_data_phase(device->channel, (uint8_t*)buffer + offset, total - offset, &bytes_read)) {
            goto cleanup;
        }

        offset += bytes_read;
    }

    if (!atapi_wait(device->channel, &status)) {
        goto cleanup;
    }

    success = !(status & ATA_SR_ERR) && !(status & ATA_SR_DRQ);

cleanup:
    atapi_end_command(device->channel);
    atapi_unlock_channel(device->channel);
    return success;
}


bool atapi_read_capacity(atapi_device_t *device, uint32_t *sector_size, uint32_t *sector_count) {
    if (!device || !device->present || !device->channel || !sector_size || !sector_count) {
        return false;
    }

    if (!atapi_lock_channel(device->channel)) {
        return false;
    }

    bool success = false;
    uint16_t packet[6] = {0};
    uint8_t response[8] = {0};
    uint32_t bytes_read = 0;
    uint8_t status = 0;

    packet[0] = 0x0025;

    if (!atapi_send_packet(device->channel, device->drive, packet)) {
        goto cleanup;
    }

    if (!atapi_read_data_phase(device->channel, response, sizeof(response), &bytes_read)) {
        goto cleanup;
    }

    if (bytes_read != sizeof(response)) {
        goto cleanup;
    }

    if (!atapi_wait(device->channel, &status)) {
        goto cleanup;
    }

    if ((status & (ATA_SR_ERR | ATA_SR_DRQ)) != 0) {
        goto cleanup;
    }

    uint32_t last_lba = ((uint32_t)response[0] << 24) | ((uint32_t)response[1] << 16) | ((uint32_t)response[2] << 8) | (uint32_t)response[3];
    uint32_t block_size = ((uint32_t)response[4] << 24) | ((uint32_t)response[5] << 16) | ((uint32_t)response[6] << 8) | (uint32_t)response[7];

    if (last_lba == UINT32_MAX || block_size != 2048) {
        goto cleanup;
    }

    *sector_size = block_size;
    *sector_count = last_lba + 1;
    success = true;

cleanup:
    atapi_end_command(device->channel);
    atapi_unlock_channel(device->channel);
    return success;
}

void atapi_init(void) {
    log_kernel("Scanning for ATAPI devices...\n");

    if (ata_channel_count == 0) {
        log_error("ATAPI: No ATA channels available.\n");
        return;
    }

    atapi_devices = kcalloc(ata_channel_count * 2, sizeof(*atapi_devices));

    if (!atapi_devices) {
        log_error("ATAPI: Device list allocation failed!\n");
        return;
    }

    for (size_t channel = 0; channel < ata_channel_count; channel++) {
        ata_channel_t *ch = ata_get_channel(channel);

        if (!ch) {
            continue;
        }

        for (uint8_t drive = 0; drive < 2; drive++) {
            if (atapi_detect_device(ch, drive)) {
                uint16_t identify[256] = {0};

                if (atapi_identify_device(ch, drive, identify)) {
                    uint8_t device_type = (identify[0] >> 8) & 0x1F;

                    log_kernel("ATAPI Device Type: %u\n", (unsigned)device_type);

                    if (device_type == 5) {
                        log_kernel("CD-ROM drive detected!\n");

                        if (!atapi_register_device(ch, drive)) {
                            log_error("ATAPI: Could not register device on channel %zu drive %u.\n", channel, (unsigned)drive);
                            continue;
                        }

                        if (atapi_device_count == 1) {
                            atapi_cdrom = *atapi_get_device(0);
                        }

                        if (atapi_test_unit_ready(ch, drive)) {
                            log_kernel("CD-ROM: Medium ready!\n");
                        }
                    }
                }
            }
        }
    }
}