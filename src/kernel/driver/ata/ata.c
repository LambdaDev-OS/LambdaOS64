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
#include <pci.h>
#include <isr.h>
#include <pmm.h>
#include <hhdm.h>
#include <heap.h>

uint32_t g_part_lba_start = 0;

static ata_channel_t *ata_channels = NULL;
size_t ata_channel_count = 0;

ata_device_t boot_ata_device;

ata_channel_t *ata_get_channel(size_t index) {
    return index < ata_channel_count ? &ata_channels[index] : NULL;
}

void ata_channel_irq(ata_channel_t *ch) {
    if (!ch) {
        return;
    }

    if (__atomic_load_n(&ch->irq_expected, __ATOMIC_ACQUIRE)) {
        uint8_t status = inb(ch->io_base + 7);

        if (status != 0x00 && status != 0xFF) {
            ch->status = status;
            __atomic_store_n(&ch->irq_fired, 1, __ATOMIC_RELEASE);
        }

        return;
    }

    if (ch->bus_master) {
        uint8_t st = inb(ch->bus_master + 2);

        if (!(st & 0x04)) {
            return;
        }

        ch->bm_status = st;
        outb(ch->bus_master + 2, st);
    }

    ch->status = inb(ch->io_base + 7);
    ch->irq_fired = 1;
}

static void pic_unmask(uint8_t irq) {
    uint16_t pic = irq < 8 ? 0x21 : 0xA1;
    outb(pic, inb(pic) & ~(1 << (irq & 7)));
}

void ata_probe_channels(void) {
    ata_channel_count = 0;

    if (pci_ide_controller_count == 0) {
        return;
    }

    ata_channels = kcalloc(pci_ide_controller_count * 2, sizeof(*ata_channels));

    if (!ata_channels) {
        return;
    }

    for (pci_ide_controller_t *c = pci_ide_controllers; c; c = c->next) {
        uint16_t cmd = pci_read_word(c->bus, c->slot, c->func, 0x04);
        pci_write_word(c->bus, c->slot, c->func, 0x04, cmd | 0x05);

        uint32_t bar4 = pci_read_dword(c->bus, c->slot, c->func, 0x20);
        uint16_t bm = (bar4 & 1) ? (bar4 & 0xFFFC) : 0;

        for (int i = 0; i < 2; i++) {
            ata_channel_t *ch = &ata_channels[ata_channel_count];

            if (c->prog_if & (i ? 0x04 : 0x01)) {
                ch->io_base = pci_read_dword(c->bus, c->slot, c->func, 0x10 + i * 8) & 0xFFFC;
                ch->control = (pci_read_dword(c->bus, c->slot, c->func, 0x14 + i * 8) & 0xFFFC) + 2;
                ch->irq = pci_read_byte(c->bus, c->slot, c->func, 0x3C);
            } else {
                ch->io_base = i ? 0x170 : 0x1F0;
                ch->control = i ? 0x376 : 0x3F6;
                ch->irq = i ? 15 : 14;
            }

            bool irq_valid = ch->irq >= 3 && ch->irq <= 15;

            if (!irq_valid) {
                log_error("ATA: Invalid PIC IRQ %u. Using polling fallback.\n", ch->irq);
            }

            ch->bus_master = bm ? bm + i * 8 : 0;
            ch->prdt_phys = pmm_alloc_page();
            ch->dma_phys = pmm_alloc_page();

            irq_shared_handler_t handler = ch->irq == 15 ? ata_secondary_irq_handler : ata_primary_irq_handler;

            if (!ch->prdt_phys || !ch->dma_phys) {
                log_error("ATA: Channel resource allocation failed.\n");

                if (ch->prdt_phys) {
                    pmm_free_page(ch->prdt_phys);
                    ch->prdt_phys = 0;
                }

                if (ch->dma_phys) {
                    pmm_free_page(ch->dma_phys);
                    ch->dma_phys = 0;
                }

                continue;
            }

            ch->irq_enabled = 0;

            if (irq_valid) {
                if (register_irq_shared_handler(ch->irq, handler, ch) == 0) {
                    ch->irq_enabled = 1;
                    pic_unmask(ch->irq);
                    log_kernel("ATA: IRQ handler registered!\n");
                } else {
                    log_error("ATA: IRQ registration failed! Using polling fallback.\n");
                }
            }

            ata_channel_count++;
            outb(ch->control, 0x00);
        }
    }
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
    return ata_read_device(&boot_ata_device, lba, count, buffer);
}

int ata_dma_write(uint32_t lba, uint16_t count, const void* in) {
    if (count == 0 || count > 128) {
        return -1;
    }

    return ata_write_device(&boot_ata_device, lba, count, in);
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

static int ata_wait_irq(ata_channel_t *ch) {
    if (!ch || !ch->bus_master) {
        return -1;
    }

    uint64_t flags;
    asm volatile("pushfq; popq %0" : "=r"(flags));
    bool irqs_on = flags & (1ULL << 9);

    uint64_t start = rdtsc();

    for (;;) {
        asm volatile("cli" ::: "memory");

        uint8_t bm_status = inb(ch->bus_master + 2);

        if (bm_status & 0x04) {
            ch->bm_status = bm_status;
            outb(ch->bus_master + 2, bm_status);
            ch->status = inb(ch->io_base + 7);
            ch->irq_fired = 1;
        }

        if (ch->irq_fired || tsc_timeout(10000, start)) {
            break;
        }

        if (irqs_on && ch->irq_enabled) {
            asm volatile("sti; hlt" ::: "memory");
        } else {
            if (irqs_on) {
                asm volatile("sti" ::: "memory");
            }
            asm volatile("pause");
        }
    }

    if (irqs_on) {
        asm volatile("sti" ::: "memory");
    }

    if (!ch->irq_fired || (ch->status & 0x21) ||
        (ch->bm_status & 0x02)) {
        return -1;
    }

    return 0;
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

static int ata_dma_command(ata_device_t *device, uint64_t lba, uint8_t count, bool write) {
    ata_channel_t *ch = device->channel;
    uint16_t io = ch->io_base, bm = ch->bus_master;
    bool ext = device->lba48_supported;
    uint8_t dir = write ? 0x00 : 0x08;

    PRDEntry *prd = (PRDEntry *)(HHDM_BASE + ch->prdt_phys);
    prd->base = (uint32_t)ch->dma_phys;
    prd->count = count * 512;
    prd->flags = 0x8000;

    outb(bm, 0);
    outl(bm + 4, (uint32_t)ch->prdt_phys);
    outb(bm + 2, inb(bm + 2) | 0x06);
    outb(bm, dir);

    outb(io + 6, ext ? (0x40 | (device->drive << 4)) : (0xE0 | (device->drive << 4) | ((lba >> 24) & 0x0F)));

    if (ata_wait_ready_timeout(io + 7, 10000) != 0) {
        return -5;
    }

    ch->irq_fired = 0;
    ch->bm_status = 0;

    if (ext) {
        outb(io + 2, 0);
        outb(io + 3, (uint8_t)(lba >> 24));
        outb(io + 4, (uint8_t)(lba >> 32));
        outb(io + 5, (uint8_t)(lba >> 40));
    }

    outb(io + 2, count);
    outb(io + 3, (uint8_t)lba);
    outb(io + 4, (uint8_t)(lba >> 8));
    outb(io + 5, (uint8_t)(lba >> 16));
    outb(io + 7, write ? (ext ? 0x35 : 0xCA) : (ext ? 0x25 : 0xC8));
    outb(bm, dir | 0x01);

    int result = ata_wait_irq(ch);
    outb(bm, 0);

    return result ? -6 : 0;
}

static int ata_transfer_device(ata_device_t *device, uint64_t lba, uint8_t count, uint8_t *buffer, bool write) {
    if (!device || !device->channel || !device->channel->bus_master || !buffer || count == 0) {
        return -1;
    }

    if (device->sector_size != 512) {
        return -2;
    }

    if (lba >= device->sector_count || (uint64_t)count > device->sector_count - lba) {
        return -3;
    }

    if (!device->lba48_supported && lba + count > 0x10000000ULL) {
        return -4;
    }

    ata_channel_t *ch = device->channel;
    uint8_t *dma = (uint8_t *)(HHDM_BASE + ch->dma_phys);
    int result = 0;

    while (__atomic_test_and_set(&ch->busy, __ATOMIC_ACQUIRE)) {
        asm volatile("pause");
    }

    while (count > 0 && result == 0) {
        uint8_t n = count > 8 ? 8 : count;

        if (write) {
            memcpy(dma, buffer, n * 512);
        }

        result = ata_dma_command(device, lba, n, write);

        if (result == 0 && !write) {
            memcpy(buffer, dma, n * 512);
        }

        lba += n;
        buffer += n * 512;
        count -= n;
    }

    if (result == 0 && write) {
        ch->irq_fired = 0;
        ch->bm_status = 0;
        outb(ch->io_base + 7, device->lba48_supported ? 0xEA : 0xE7);
        result = ata_wait_irq(ch) ? -9 : 0;
    }

    __atomic_clear(&ch->busy, __ATOMIC_RELEASE);

    return result;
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

    for (size_t channel = 0; channel < ata_channel_count; channel++) {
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