#include <nvme.h>
#include <pci.h>
#include <block.h>
#include <paging.h>
#include <pmm.h>
#include <hhdm.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <kprint.h>

static volatile uint8_t *nvme_regs;

static nvme_queue_t admin_queue;
static nvme_queue_t io_queue;

static nvme_disk_t nvme_disk;

static block_device_t nvme_block;

static uint64_t identify_phys;
static uint64_t bounce_phys;

static uint8_t *identify_buffer;
static uint8_t *bounce_buffer;

static uint64_t nvme_mmio_read64(uint32_t offset) {
    return *(volatile uint64_t*)(nvme_regs + offset);
}

static uint32_t nvme_mmio_read32(uint32_t offset) {
    return *(volatile uint32_t*)(nvme_regs + offset);
}

static void nvme_mmio_write32(uint32_t offset, uint32_t value) {
    *(volatile uint32_t*)(nvme_regs + offset) = value;
}

static int nvme_wait_ready(int ready) {
    for (uint32_t i = 0; i < NVME_TIMEOUT; i++) {
        uint32_t csts = nvme_mmio_read32(NVME_REG_CSTS);

        if (csts & 2) {
            return -1;
        }

        if (!!(csts & 1) == ready) {
            return 0;
        }
    }

    return -1;
}

static int nvme_queue_alloc(nvme_queue_t *queue, uint16_t qid) {
    queue->sq_phys = pmm_alloc_pages(1);
    queue->cq_phys = pmm_alloc_pages(1);

    if (!queue->sq_phys || !queue->cq_phys) {
        return -1;
    }

    queue->sq = phys_to_virt(queue->sq_phys);
    queue->cq = phys_to_virt(queue->cq_phys);

    memset(queue->sq, 0, NVME_PAGE_SIZE);
    memset(queue->cq, 0, NVME_PAGE_SIZE);

    queue->sq_tail = 0;
    queue->cq_head = 0;
    queue->phase = 1;
    queue->cid = 1;
    queue->qid = qid;

    uint32_t stride = 4U << ((nvme_mmio_read64(NVME_REG_CAP) >> 32) & 0xF);

    queue->sq_db = (volatile uint32_t*)(nvme_regs + NVME_REG_DBS + (2U * qid) * stride);
    queue->cq_db = (volatile uint32_t*)(nvme_regs + NVME_REG_DBS + (2U * qid + 1U) * stride);

    return 0;
}

static int nvme_submit(nvme_queue_t *queue, nvme_command_t *command) {
    command->cid = queue->cid++;

    queue->sq[queue->sq_tail] = *command;

    asm volatile("mfence" ::: "memory");

    queue->sq_tail = (queue->sq_tail + 1) % NVME_QUEUE_DEPTH;

    *queue->sq_db = queue->sq_tail;

    for (uint32_t i = 0; i < NVME_TIMEOUT; i++) {
        nvme_completion_t *completion = &queue->cq[queue->cq_head];

        asm volatile("" ::: "memory");

        if ((completion->status & 1) == queue->phase) {
            uint16_t status = completion->status >> 1;

            queue->cq_head++;

            if (queue->cq_head == NVME_QUEUE_DEPTH) {
                queue->cq_head = 0;
                queue->phase ^= 1;
            }

            *queue->cq_db = queue->cq_head;

            if (status != 0) {
                return -1;
            }

            return 0;
        }
    }

    return -1;
}

static int nvme_identify(uint32_t nsid, uint32_t cns) {
    nvme_command_t command;

    memset(&command, 0, sizeof(command));

    command.opcode = NVME_ADMIN_IDENTIFY;
    command.nsid = nsid;
    command.prp1 = identify_phys;
    command.cdw10 = cns;

    return nvme_submit(&admin_queue, &command);
}

static int nvme_create_io_queues(void) {
    nvme_command_t command;

    memset(&command, 0, sizeof(command));

    command.opcode = NVME_ADMIN_CREATE_CQ;
    command.prp1 = io_queue.cq_phys;
    command.cdw10 = 1 | ((NVME_QUEUE_DEPTH - 1) << 16);
    command.cdw11 = 1;

    if (nvme_submit(&admin_queue, &command) != 0) {
        return -1;
    }

    memset(&command, 0, sizeof(command));

    command.opcode = NVME_ADMIN_CREATE_SQ;
    command.prp1 = io_queue.sq_phys;
    command.cdw10 = 1 | ((NVME_QUEUE_DEPTH - 1) << 16);
    command.cdw11 = (1 << 16) | 1;

    return nvme_submit(&admin_queue, &command);
}

static int nvme_read_sectors(uint64_t lba, uint32_t count, void *buffer) {
    if (!buffer || count == 0 || count * nvme_disk.sector_size > NVME_PAGE_SIZE) {
        return -1;
    }

    nvme_command_t command;
    memset(&command, 0, sizeof(command));

    command.opcode = NVME_IO_READ;
    command.nsid = nvme_disk.namespace_id;
    command.prp1 = bounce_phys;

    command.cdw10 = (uint32_t)lba;
    command.cdw11 = (uint32_t)(lba >> 32);
    command.cdw12 = count - 1;

    if (nvme_submit(&io_queue, &command) != 0) {
        return -1;
    }

    memcpy(buffer, bounce_buffer, (size_t)count * nvme_disk.sector_size);

    return 0;
}

static int nvme_block_read(void *ctx, uint64_t lba, uint32_t count, void *buffer) {
    nvme_disk_t *disk = ctx;

    if (!disk || !buffer || count == 0 || lba >= disk->sector_count || count > disk->sector_count - lba) {
        return -1;
    }

    while (count > 0) {
        uint32_t max_sectors = NVME_PAGE_SIZE / disk->sector_size;
        uint32_t n = count > max_sectors ? max_sectors : count;

        if (nvme_read_sectors(lba, n, buffer) != 0) {
            return -1;
        }

        lba += n;
        count -= n;

        buffer = (uint8_t *)buffer + (size_t)n * disk->sector_size;
    }

    return 0;
}

int nvme_init(void) {
    if (!pci_nvme_found) {
        return -1;
    }

    pci_enable_mmio_busmaster(pci_nvme_bus, pci_nvme_slot, pci_nvme_func);

    uint64_t bar = pci_get_bar0(pci_nvme_bus, pci_nvme_slot, pci_nvme_func);

    if (!bar || (bar & 0xFFF)) {
        return -1;
    }

    for (uint64_t offset = 0; offset < 0x2000; offset += 4096) {
        uint64_t virt = HHDM_BASE + bar + offset;

        if (!virt_to_phys(virt)) {
            if (!map_page(virt, bar + offset, PAGE_RW | PAGE_PCD | PAGE_PWT)) {
                return -1;
            }
        }
    }

    nvme_regs = (volatile uint8_t *)(HHDM_BASE + bar);

    uint64_t cap = nvme_mmio_read64(NVME_REG_CAP);

    uint32_t mqes = (uint32_t)(cap & 0xFFFF);
    uint32_t mpsmin = (uint32_t)((cap >> 48) & 0xF);

    if (mqes < NVME_QUEUE_DEPTH - 1 || mpsmin != 0) {
        return -1;
    }

    uint32_t cc = nvme_mmio_read32(NVME_REG_CC);

    if (cc & 1) {
        nvme_mmio_write32(NVME_REG_CC, cc & ~1U);

        if (nvme_wait_ready(0) != 0) {
            return -1;
        }
    }

    if (nvme_queue_alloc(&admin_queue, 0) != 0) {
        return -1;
    }

    nvme_mmio_write32(NVME_REG_AQA, (NVME_QUEUE_DEPTH - 1) | ((NVME_QUEUE_DEPTH - 1) << 16));

    *(volatile uint64_t *)(nvme_regs + NVME_REG_ASQ) = admin_queue.sq_phys;
    *(volatile uint64_t *)(nvme_regs + NVME_REG_ACQ) = admin_queue.cq_phys;

    nvme_mmio_write32(NVME_REG_CC,
        1U | (6U << 16) | (4U << 20));

    if (nvme_wait_ready(1) != 0) {
        return -1;
    }

    identify_phys = pmm_alloc_pages(1);

    if (!identify_phys) {
        return -1;
    }

    identify_buffer = phys_to_virt(identify_phys);

    if (nvme_identify(0, 1) != 0) {
        return -1;
    }

    memset(identify_buffer, 0, NVME_PAGE_SIZE);

    if (nvme_identify(1, 0) != 0) {
        return -1;
    }

    uint64_t *ns = (uint64_t *)identify_buffer;

    nvme_disk.sector_count = ns[0];
    nvme_disk.namespace_id = 1;

    uint8_t *bytes = identify_buffer;

    uint8_t flbas = bytes[26] & 0x0F;
    uint8_t lbads = bytes[128 + flbas * 4 + 2];

    if (lbads < 9 || lbads > 12) {
        return -1;
    }

    nvme_disk.sector_size = 1U << lbads;

    if (!nvme_disk.sector_count || nvme_disk.sector_size > NVME_PAGE_SIZE) {
        return -1;
    }

    if (nvme_queue_alloc(&io_queue, 1) != 0) {
        return -1;
    }

    if (nvme_create_io_queues() != 0) {
        return -1;
    }

    bounce_phys = pmm_alloc_pages(1);

    if (!bounce_phys) {
        return -1;
    }

    bounce_buffer = phys_to_virt(bounce_phys);

    memset(bounce_buffer, 0, NVME_PAGE_SIZE);

    memset(&nvme_block, 0, sizeof(nvme_block));

    nvme_block.name = "nvme0";
    nvme_block.sector_size = nvme_disk.sector_size;
    nvme_block.sector_count = nvme_disk.sector_count;
    nvme_block.type = BLOCK_DEVICE_NVME;
    nvme_block.read = nvme_block_read;
    nvme_block.ctx = &nvme_disk;

    if (block_device_register(&nvme_block) != 0) {
        return -1;
    }

    log_kernel("NVMe: Registered nvme0 (%llu sectors, %u bytes/sector)\n", (unsigned long long)nvme_disk.sector_count, nvme_disk.sector_size);

    return 0;
}