#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <ata.h>
#include <stddef.h>

#define ATA_REG_SECCOUNT  2
#define ATA_REG_LBA_LOW   3
#define ATA_REG_LBA_MID   4
#define ATA_REG_LBA_HIGH  5
#define ATA_REG_DRIVE     6
#define ATA_REG_STATUS    7
#define ATA_REG_COMMAND   7
#define ATA_REG_DATA 0x00
#define ATA_REG_FEATURES 0x01
#define ATA_CMD_IDENTIFY       0xEC
#define ATA_CMD_IDENTIFY_PACKET 0xA1
#define ATA_SR_DRQ 0x08
#define ATA_SR_BSY 0x80
#define ATA_SR_ERR 0x01

typedef struct {
    ata_channel_t *channel;
    uint8_t drive;
    uint8_t present;
} atapi_device_t;

extern atapi_device_t atapi_cdrom;
extern atapi_device_t *atapi_devices;
extern size_t atapi_device_count;

atapi_device_t *atapi_get_device(size_t index);

void atapi_init(void);

bool atapi_detect_device(ata_channel_t *channel, uint8_t drive);
bool atapi_identify_device(ata_channel_t *channel, uint8_t drive, uint16_t identify[256]);
bool atapi_test_unit_ready(ata_channel_t *channel, uint8_t drive);
bool atapi_read_blocks(atapi_device_t *device, uint32_t lba, uint32_t count, void *buffer);
bool atapi_read_capacity(atapi_device_t *device, uint32_t *sector_size, uint32_t *sector_count);