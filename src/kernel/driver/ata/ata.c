#include <vfs.h>
#include <stddef.h>
#include <stdint.h>
#include <ports.h>
#include <vga.h>
#include <ata.h>
#include <string.h>
#include <kprint.h>
#include <colors.h>
#include <tsc.h>
#include <storage.h>

uint32_t g_part_lba_start = 0;

static uint32_t bmide_base = 0;

static PRDEntry prdt __attribute__((aligned(4)));
static uint8_t dma_buf[128 * 512] __attribute__((aligned(4)));

static ata_channel_t ata_channels[2] = {{.io_base = 0x1F0, .control = 0x3F6, .bus_master = 0}, {.io_base = 0x170, .control = 0x376, .bus_master = 0}};

static ata_irq_state_t ata_irq_states[2];

ata_device_t boot_ata_device;

ata_channel_t *ata_get_channel(uint8_t index) {
    if (index >= 2) {
        return NULL;
    }

    return &ata_channels[index];
}

static void ata_init_channels(void) {
    // Primary IDE
    outb(0x3F6, 0x00);

    // Secondary IDE
    outb(0x376, 0x00);
}

static uint16_t pci_read16(uint8_t bus, uint8_t dev, uint8_t func, uint8_t offset) {
    uint32_t addr = 0x80000000 | ((uint32_t)bus << 16) | ((uint32_t)dev << 11) | ((uint32_t)func << 8) | (offset & 0xFC);

    outl(0xCF8, addr);
    return inw(0xCFC + (offset & 2));
}

static void pci_write16(uint8_t bus, uint8_t dev, uint8_t func, uint8_t offset, uint16_t value) {
    uint32_t addr = 0x80000000 | ((uint32_t)bus << 16) | ((uint32_t)dev << 11) | ((uint32_t)func << 8) | (offset & 0xFC);

    outl(0xCF8, addr);
    outw(0xCFC + (offset & 2), value);
}

static uint32_t pci_read32(uint8_t bus, uint8_t dev, uint8_t func, uint8_t offset) {
    uint32_t addr = 0x80000000 | ((uint32_t)bus  << 16) | ((uint32_t)dev  << 11) | ((uint32_t)func << 8) | (offset & 0xFC);

    outl(0xCF8, addr);
    return inl(0xCFC);
}

void ata_dma_init(void) {
    ata_init_channels();

    uint32_t id = pci_read32(0, 1, 1, 0x00);

    uint16_t vendor = id & 0xFFFF;
    uint16_t device = id >> 16;

    if (vendor != 0x8086 || device != 0x7010) {
        return;
    }

    uint32_t bar4 = pci_read32(0, 1, 1, 0x20);

    if (!(bar4 & 1)) {
        return;
    }

    bmide_base = bar4 & 0xFFFC;

    if (bmide_base == 0) {
        return;
    }

    uint16_t command = pci_read16(0, 1, 1, 0x04);

    pci_write16(0, 1, 1, 0x04, command | (1 << 2));

    command = pci_read16(0, 1, 1, 0x04);

    if (!(command & (1 << 2))) {
        return;
    }
}

static inline uint32_t virt_to_phys(void* v) {
    return (uint64_t)v;
}

static inline void ata_wait_ready(void) {
    while (inb(ATA_CMD) & 0x80) { }
}

static inline int ata_wait_ready_timeout(uint16_t status_port, uint32_t timeout_ms) {
    uint64_t start = rdtsc();

    while (inb(status_port) & 0x80) {
        if (tsc_timeout(timeout_ms, start)) {
            return -1;
        }
    }

    return 0;
}

static inline int ata_wait_drq_timeout(uint16_t status_port, uint32_t timeout_ms) {
    uint64_t start = rdtsc();

    while (1) {
        uint8_t st = inb(status_port);

        if (st & 0x08) {
            return 0;
        }

        if (st & 0x01) {
            return -2;
        }

        if (tsc_timeout(timeout_ms, start)) {
            return -1;
        }
    }
}

static int ata_identify_device(ata_channel_t *channel, uint8_t drive, uint16_t *identify) {
    uint16_t io = channel->io_base;

    outb(io + 6, drive ? 0xB0 : 0xA0);

    inb(channel->control);
    inb(channel->control);
    inb(channel->control);
    inb(channel->control);

    outb(io + 2, 0);
    outb(io + 3, 0);
    outb(io + 4, 0);
    outb(io + 5, 0);
    outb(io + 7, 0xEC);

    uint8_t status = inb(io + 7);

    if (status == 0) {
        return -1;
    }

    uint64_t start = rdtsc();

    while (status & 0x80) {
        if (tsc_timeout(10000, start)) {
            return -2;
        }

        status = inb(io + 7);
    }

    uint8_t lba_mid  = inb(io + 4);
    uint8_t lba_high = inb(io + 5);

    if (lba_mid == 0x14 && lba_high == 0xEB) {
        return -5;
    }

    if (status & 0x01) {
        return -3;
    }

    start = rdtsc();

    while (!(status & 0x08)) {
        if (tsc_timeout(10000, start)) {
            return -4;
        }

        status = inb(io + 7);

        if (status & 0x01) {
            return -3;
        }
    }

    for (int i = 0; i < 256; i++) {
        identify[i] = inw(io);
    }

    return 0;
}

int ata_dma_read(uint32_t lba, uint8_t *buffer, uint8_t count) {
    if (ata_wait_ready_timeout(0x1F7, 10000) < 0) {
        log_error("ATA BSY timeout before read!\n");
        return -1;
    }

    outb(ATA_SECCOUNT, count);
    outb(ATA_LBA_LOW,  (uint8_t)(lba));
    outb(ATA_LBA_MID,  (uint8_t)(lba >> 8));
    outb(ATA_LBA_HIGH, (uint8_t)(lba >> 16));
    outb(ATA_DRIVE,    0xE0 | ((lba >> 24) & 0x0F));
    outb(ATA_CMD, ATA_CMD_READ);

    for (uint8_t s = 0; s < count; s++) {
        if (ata_wait_ready_timeout(0x1F7, 150000)< 0) {
            log_error("ATA BSY timeout during read!\n");
            return -1;
        }

        if (ata_wait_drq_timeout(0x1F7, 15000) < 0) {
            log_error("ATA DRQ timeout during read!\n");
            return -1;
        }

        for (int i = 0; i < 256; i++) {
            uint16_t data = inw(ATA_DATA);

            buffer[s * 512 + i * 2] = data & 0xFF;
            buffer[s * 512 + i * 2 + 1] = data >> 8;
        }
    }

    return 0;
}

int ata_dma_write(uint32_t lba, uint16_t count, const void* in) {
    if (count == 0 || count > 128 || bmide_base == 0) {
        return -1;
    }

    memcpy(dma_buf, in, count * 512);

    prdt.base  = virt_to_phys(dma_buf);
    prdt.count = (count * 512) - 1;
    prdt.flags = 0x8000;

    outl(BM_PRDT, virt_to_phys(&prdt));

    uint8_t st = inb(BM_STATUS);
    outb(BM_STATUS, st | 0x06);

    ata_wait_ready();

    outb(ATA_SECCOUNT, (uint8_t)count);
    outb(ATA_LBA_LOW,  (uint8_t)(lba));
    outb(ATA_LBA_MID,  (uint8_t)(lba >> 8));
    outb(ATA_LBA_HIGH, (uint8_t)(lba >> 16));
    outb(ATA_DRIVE,    0xE0 | ((lba >> 24) & 0x0F));

    outb(BM_CMD, 0x00);
    outb(BM_CMD, 0x01);

    outb(ATA_CMD, ATA_CMD_WRITE_DMA);

    uint32_t timeout = 0;
    while (1) {
        st = inb(BM_STATUS);
        if (st & 0x04) {
            break;
        }
        if (++timeout > 20000000) {
            log_error("DMA timeout!\n");
            outb(BM_CMD, 0x00);
            return -1;
        }
    }

    outb(BM_CMD, 0x00);

    if (st & 0x02) {
        return -1;
    }

    return 0;
}

size_t devhda_read(vfs_node_t *node, void *buf, size_t len) {
    (void)node;

    if (!buf || len == 0) {
        return 0;
    }

    if (len % 512 != 0) {
        return 0;
    }

    uint32_t sectors = len / 512;
    size_t done = 0;

    while (sectors > 0) {
        uint16_t count = sectors > 128 ? 128 : sectors;

        if (ata_dma_read(done / 512, (uint8_t*)buf + done, count) != 0) {
            break;
        }

        done += (size_t)count * 512;
        sectors -= count;
    }

    return done;
}

size_t devhda_write(vfs_node_t *node, const void *buf, size_t len) {
    (void)node;

    if (!buf || len == 0) {
        return 0;
    }

    if (len % 512 != 0) {
        return 0;
    }

    uint32_t sectors = len / 512;
    size_t done = 0;

    while (sectors > 0) {
        uint16_t count = sectors > 128 ? 128 : sectors;

        if (ata_dma_write(done / 512, count, (const uint8_t*)buf + done) != 0) {
            break;
        }

        done += (size_t)count * 512;
        sectors -= count;
    }

    return done;
}

int ata_identify(uint16_t *identify) {
    if (!identify) {
        return -1;
    }

    outb(ATA_DRIVE, 0xA0);

    outb(ATA_SECCOUNT, 0);
    outb(ATA_LBA_LOW, 0);
    outb(ATA_LBA_MID, 0);
    outb(ATA_LBA_HIGH, 0);

    outb(ATA_CMD, 0xEC);

    uint8_t status = inb(ATA_STATUS);

    if (status == 0) {
        return -2;
    }

    uint32_t timeout = 1000000;

    while (timeout--) {
        status = inb(ATA_STATUS);

        if (status & 0x01) {
            return -3;
        }

        if (!(status & 0x80) && (status & 0x08)) {
            break;
        }
    }

    if (timeout == 0) {
        return -4;
    }

    for (int i = 0; i < 256; i++) {
        identify[i] = inw(ATA_DATA);
    }

    return 0;
}

int ata_get_device_info(ata_device_info_t *info) {
    if (!info) {
        return -1;
    }

    uint16_t identify[256] __attribute__((aligned(16)));

    if (ata_identify(identify) != 0) {
        log_error("ATA IDENTIFY failed!\n");
        return -2;
    }

    memset(info, 0, sizeof(*info));

    info->lba48_supported = (identify[83] & (1 << 10)) != 0;

    if (info->lba48_supported) {
        info->sector_count = ((uint64_t)identify[103] << 48) | ((uint64_t)identify[102] << 32) | ((uint64_t)identify[101] << 16) | identify[100];
    } else {
        info->sector_count = ((uint64_t)identify[61] << 16) | identify[60];
    }

    info->sector_size = 512;

    uint16_t word106 = identify[106];

    if ((word106 & 0xC000) == 0x4000 && (word106 & (1 << 12))) {
        uint32_t logical_words = ((uint32_t)identify[118] << 16) | identify[117];

        if (logical_words != 0 &&
            logical_words <= UINT32_MAX / 2) {
            info->sector_size = logical_words * 2;
        }
    }

    if (info->sector_count == 0 || info->sector_size == 0) {
        return -3;
    }

    if (info->sector_count > UINT64_MAX / info->sector_size) {
        return -4;
    }

    info->capacity_bytes = info->sector_count * info->sector_size;

    return 0;
}

int ata_get_device_info_for(ata_device_t *device, ata_device_info_t *info) {
    if (!device || !device->channel || !info || device->drive > 1) {
        return -1;
    }

    uint16_t identify[256] __attribute__((aligned(16)));

    if (ata_identify_device(device->channel, device->drive, identify) != 0) {
        return -2;
    }

    memset(info, 0, sizeof(*info));

    info->lba48_supported = (identify[83] & (1 << 10)) != 0;

    if (info->lba48_supported) {
        info->sector_count = ((uint64_t)identify[103] << 48) | ((uint64_t)identify[102] << 32) | ((uint64_t)identify[101] << 16) | identify[100];
    } else {
        info->sector_count = ((uint64_t)identify[61] << 16 | identify[60]);
    }

    info->sector_size = 512;

    uint16_t word106 = identify[106];

    if ((word106 & 0xC000) == 0x4000 && (word106 & (1 << 12))) {
        uint32_t logical_words = ((uint32_t)identify[118] << 16) | identify[117];

        if (logical_words != 0 && logical_words <= UINT32_MAX / 2) {
            info->sector_size = logical_words * 2;
        }
    }

    if (info->sector_count == 0 || info->sector_size == 0) {
        return -3;
    }

    if (info->sector_count > UINT64_MAX / info->sector_size) {
        return -4;
    }

    info->capacity_bytes = info->sector_count * info->sector_size;

    device->sector_size = info->sector_size;
    device->sector_count = info->sector_count;

    device->lba48_supported = info->lba48_supported;

    return 0;
}


static int ata_transfer_device(ata_device_t *device, uint64_t lba, uint8_t count, uint8_t *buffer, bool write) {
    if (!device || !device->channel || !buffer || count == 0) {
        return -1;
    }

    if (device->sector_size != 512) {
        return -2;
    }

    if (lba >= device->sector_count || (uint64_t)count > device->sector_count - lba) {
        return -3;
    }

    uint16_t io = device->channel->io_base;
    bool ext = device->lba48_supported;

    if (!ext && (lba > 0x0FFFFFFF || (uint64_t)count > 0x10000000ULL - lba))
        return -4;

    if (ext && lba > 0x0000FFFFFFFFFFFFULL)
        return -4;

    if (ata_wait_ready_timeout(io + 7, 10000) != 0)
        return -5;

    if (ext) {
        outb(io + 2, 0);
        outb(io + 3, (uint8_t)(lba >> 24));
        outb(io + 4, (uint8_t)(lba >> 32));
        outb(io + 5, (uint8_t)(lba >> 40));

        outb(io + 2, count);
        outb(io + 3, (uint8_t)lba);
        outb(io + 4, (uint8_t)(lba >> 8));
        outb(io + 5, (uint8_t)(lba >> 16));

        outb(io + 6, 0x40 | (device->drive << 4));
        outb(io + 7, write ? 0x34 : 0x24);
    } else {
        outb(io + 6, 0xE0 | (device->drive << 4) | ((lba >> 24) & 0x0F));
        outb(io + 2, count);
        outb(io + 3, (uint8_t)lba);
        outb(io + 4, (uint8_t)(lba >> 8));
        outb(io + 5, (uint8_t)(lba >> 16));
        outb(io + 7, write ? 0x30 : 0x20);
    }

    for (uint32_t s = 0; s < count; s++) {
        if (ata_wait_ready_timeout(io + 7, 150000) != 0) {
            return -6;
        }

        if (ata_wait_drq_timeout(io + 7, 15000) != 0) {
            return -7;
        }

        uint8_t *sector = buffer + (size_t)s * 512;

        for (int i = 0; i < 256; i++) {
            if (write) {
                uint16_t value = (uint16_t)sector[i * 2] | ((uint16_t)sector[i * 2 + 1] << 8);

                outw(io, value);
            } else {
                uint16_t value = inw(io);
                sector[i * 2] = (uint8_t)value;
                sector[i * 2 + 1] = (uint8_t)(value >> 8);
            }
        }
    }

    if (ata_wait_ready_timeout(io + 7, 150000) != 0) {
        return -8;
    }

    if (write) {
        outb(io + 7, ext ? 0xEA : 0xE7);
        if (ata_wait_ready_timeout(io + 7, 150000) != 0) {
            return -9;
        }
    }

    return 0;
}

int ata_read_device(ata_device_t *device, uint64_t lba, uint8_t count, uint8_t *buffer) {
    return ata_transfer_device(device, lba, count, buffer, false);
}

int ata_write_device(ata_device_t *device, uint64_t lba, uint8_t count, const uint8_t *buffer) {
    return ata_transfer_device(device, lba, count, (uint8_t *)buffer, true);
}

int ata_find_boot_disk(ata_device_t *device) {
    if (!device) {
        return -1;
    }

    uint16_t identify[256] __attribute__((aligned(16)));
    uint8_t mbr[512];

    for (int channel = 0; channel < 2; channel++) {
        for (int drive = 0; drive < 2; drive++) {

            if (ata_identify_device(&ata_channels[channel], drive, identify) != 0) {
                continue;
            }

            device->channel = &ata_channels[channel];
            device->drive = drive;

            ata_device_info_t info;

            if (ata_get_device_info_for(device, &info) != 0) {
                continue;
            }

            if (ata_read_device(device, 0, 1, mbr) != 0) {
                log_error("ATA: MBR read failed!\n");
                continue;
            }

            if (mbr_matches_boot_disk(mbr)) {
                return 0;
            }
        }
    }

    return -1;
}