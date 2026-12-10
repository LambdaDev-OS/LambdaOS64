#include <ata.h>
#include <stdint.h>
#include <string.h>
#include <heap.h>
#include <stddef.h>
#include <ports.h>
#include <atapi.h>
#include <kprint.h>

bool atapi_detect_device(ata_channel_t *channel, uint8_t drive) {
    uint16_t io = channel->io_base;

    outb(io + ATA_REG_DRIVE, drive ? 0xB0 : 0xA0);

    for (int i = 0; i < 4; i++) {
        inb(channel->control);
    }

    uint8_t status = inb(io + ATA_REG_STATUS);

    if (status == 0x00 || status == 0xFF) {
        return false;
    }

    outb(io + ATA_REG_SECCOUNT, 0);
    outb(io + ATA_REG_LBA_LOW, 0);
    outb(io + ATA_REG_LBA_MID, 0);
    outb(io + ATA_REG_LBA_HIGH, 0);

    outb(io + ATA_REG_COMMAND, ATA_CMD_IDENTIFY);

    uint32_t timeout = 1000000;

    while (timeout--) {
        status = inb(io + ATA_REG_STATUS);

        if (status == 0x00 || status == 0xFF) {
            return false;
        }

        if (!(status & ATA_SR_BSY)) {
            break;
        }
    }

    if (timeout == 0) {
        return false;
    }

    uint8_t mid = inb(io + ATA_REG_LBA_MID);
    uint8_t high = inb(io + ATA_REG_LBA_HIGH);

    status = inb(io + ATA_REG_STATUS);

    if (status == 0x00 || status == 0xFF) {
        return false;
    }

    // log_kernel("ATAPI probe: IO: %x MID: %x HIGH: %x STATUS: %x\n", (unsigned)io, (unsigned)mid, (unsigned)high, (unsigned)status);

    if (mid == 0x14 && high == 0xEB) {
        // log_kernel("ATAPI signature 14/EB: IO: %x Drive: %u\n", (unsigned)channel->io_base, (unsigned)drive);
        return true;
    }

    if (mid == 0x69 && high == 0x96) {
        // log_kernel("ATAPI signature 69/96: IO: %x Drive: %u\n", (unsigned)channel->io_base, (unsigned)drive);
        return true;
    }

    return false;
}

bool atapi_identify_device(ata_channel_t *channel, uint8_t drive, uint16_t identify[256]) {
    uint16_t io = channel->io_base;

    outb(io + ATA_REG_DRIVE, drive ? 0xB0 : 0xA0);

    for (int i = 0; i < 4; i++) {
        inb(channel->control);
    }

    uint8_t status = inb(io + ATA_REG_STATUS);

    if (status == 0x00 || status == 0xFF) {
        return false;
    }

    outb(io + ATA_REG_COMMAND, 0xA1);

    uint32_t timeout = 1000000;

    while (timeout--) {
        status = inb(io + ATA_REG_STATUS);

        if (status == 0x00 || status == 0xFF) {
            return false;
        }

        if (!(status & ATA_SR_BSY)) {
            break;
        }
    }

    if (timeout == 0) {
        return false;
    }

    if (status & 0x01) {
        return false;
    }

    if (!(status & 0x08)) {
        return false;
    }

    for (int i = 0; i < 256; i++) {
        identify[i] = inw(io);
    }

    return true;
}

bool atapi_test_unit_ready(ata_channel_t *channel, uint8_t drive) {
    uint16_t io = channel->io_base;

    outb(io + ATA_REG_DRIVE, drive ? 0xB0 : 0xA0);

    for (int i = 0; i < 4; i++) {
        inb(channel->control);
    }

    uint8_t status = inb(io + ATA_REG_STATUS);

    if (status == 0x00 || status == 0xFF) {
        return false;
    }

    outb(io + ATA_REG_FEATURES, 0);
    outb(io + ATA_REG_SECCOUNT, 0);
    outb(io + ATA_REG_LBA_LOW, 0);
    outb(io + ATA_REG_LBA_MID, 0x00);
    outb(io + ATA_REG_LBA_HIGH, 0x08);

    outb(io + ATA_REG_COMMAND, 0xA0);

    uint32_t timeout = 1000000;

    while (timeout--) {
        status = inb(io + ATA_REG_STATUS);

        if (status == 0 || status == 0xFF) {
            return false;
        }

        if (!(status & ATA_SR_BSY) && (status & 0x08)) {
            break;
        }
    }

    if (timeout == 0) {
        return false;
    }

    uint16_t packet[6] = {0};

    outw(io + ATA_REG_DATA, packet[0]);
    outw(io + ATA_REG_DATA, packet[1]);
    outw(io + ATA_REG_DATA, packet[2]);
    outw(io + ATA_REG_DATA, packet[3]);
    outw(io + ATA_REG_DATA, packet[4]);
    outw(io + ATA_REG_DATA, packet[5]);

    timeout = 1000000;

    while (timeout--) {
        status = inb(io + ATA_REG_STATUS);

        if (status == 0 || status == 0xFF) {
            return false;
        }

        if (!(status & ATA_SR_BSY)) {
            break;
        }
    }

    if (timeout == 0) {
        return false;
    }

    return !(status & 0x01);
}

void atapi_init(void) {
    log_kernel("Scanning for ATAPI devices...\n");

    for (uint8_t channel = 0; channel < 2; channel++) {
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

                        if (atapi_test_unit_ready(ch, drive)) {
                            log_kernel("CD-ROM: Medium ready!\n");
                        }
                    }
                }
            }
        }
    }
}