#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <vfs.h>

#define ATA_DATA     0x1F0
#define ATA_SECCOUNT 0x1F2
#define ATA_LBA_LOW  0x1F3
#define ATA_LBA_MID  0x1F4
#define ATA_LBA_HIGH 0x1F5
#define ATA_DRIVE    0x1F6
#define ATA_CMD      0x1F7
#define ATA_CMD_WRITE_DMA 0xCA
#define ATA_CMD_READ  0x20
#define ATA_CMD_WRITE 0x30
#define ATA_CMD_READ_DMA 0xC8

#define BM_CMD      (bmide_base + 0x00)
#define BM_STATUS   (bmide_base + 0x02)
#define BM_PRDT     (bmide_base + 0x04)

#define ATA_ERROR       0x1F1
#define ATA_STATUS      0x1F7

typedef struct {
    uint32_t base;
    uint16_t count;
    uint16_t flags;
} __attribute__((packed)) PRDEntry;

typedef struct {
    uint32_t sector_size;
    uint64_t sector_count;
    uint64_t capacity_bytes;
    bool lba48_supported;
} ata_device_info_t;

typedef struct {
    uint16_t io_base;
    uint16_t control;
    uint16_t bus_master;
    uint8_t irq;
    uint8_t irq_enabled;

    volatile uint8_t irq_fired;
    volatile uint8_t irq_expected;
    volatile uint8_t status;
    volatile uint8_t bm_status;
    volatile uint8_t busy;

    uint64_t prdt_phys;
    uint64_t dma_phys;
} ata_channel_t;

typedef struct {
    ata_channel_t *channel;
    uint8_t drive;
    uint32_t sector_size;
    uint64_t sector_count;
    bool lba48_supported;
} ata_device_t;

typedef struct {
    volatile uint8_t active;
    volatile uint8_t completed;
    volatile uint8_t error;
    volatile uint8_t write;

    volatile uint16_t sectors_total;
    volatile uint16_t sectors_done;

    uint8_t *buffer;
} ata_irq_state_t;

typedef enum {
    ATA_DEVICE_NONE = 0,
    ATA_DEVICE_ATA,
    ATA_DEVICE_ATAPI
} ata_device_type_t;

extern ata_device_t boot_ata_device;
extern size_t ata_channel_count;

ata_channel_t *ata_get_channel(size_t index);

extern int port;
extern int g_use_ahci;
extern int g_use_ata;

void ata_dma_init(void);
void ata_probe_channels(void);
void ata_channel_irq(ata_channel_t *ch);

int ata_dma_read(uint32_t lba, uint8_t *buffer, uint8_t count);
int ata_dma_write(uint32_t lba, uint16_t count, const void* in);
int ata_identify(uint16_t *identify);
int ata_get_device_info(ata_device_info_t *info);
int ata_find_boot_disk(ata_device_t *device);
int ata_get_device_info_for(ata_device_t *device, ata_device_info_t *info);
int ata_read_device(ata_device_t *device, uint64_t lba, uint8_t count, uint8_t *buffer);
int ata_write_device(ata_device_t *device, uint64_t lba, uint8_t count, const uint8_t *buffer);

size_t devhda_write(vfs_node_t *node, const void *buf, size_t len);
size_t devhda_read(vfs_node_t *node, void *buf, size_t len);