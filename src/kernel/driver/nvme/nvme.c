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

static nvme_controller_t nvme_controller;

static uint64_t nvme_mmio_read64(nvme_controller_t *ctrl, uint32_t offset) {
    return *(volatile uint64_t *)(ctrl->regs + offset);
}

static uint32_t nvme_mmio_read32(nvme_controller_t *ctrl, uint32_t offset) {
    return *(volatile uint32_t *)(ctrl->regs + offset);
}

static void nvme_mmio_write32(nvme_controller_t *ctrl, uint32_t offset, uint32_t value) {
    *(volatile uint32_t*)(ctrl->regs + offset) = value;
}

static int nvme_wait_ready(nvme_controller_t *ctrl, int ready) {
    for (uint32_t i = 0; i < NVME_TIMEOUT; i++) {
        uint32_t csts = nvme_mmio_read32(ctrl, NVME_REG_CSTS);

        if (csts & 2) {
            return -1;
        }

        if (!!(csts & 1) == ready) {
            return 0;
        }
    }

    return -1;
}

static int nvme_queue_alloc(nvme_controller_t *ctrl, nvme_queue_t *queue, uint16_t qid) {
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

    uint32_t stride = 4U << ((nvme_mmio_read64(ctrl, NVME_REG_CAP) >> 32) & 0xF);

    queue->sq_db = (volatile uint32_t*)(ctrl->regs + NVME_REG_DBS + (2U * qid) * stride);

    queue->cq_db = (volatile uint32_t*)(ctrl->regs + NVME_REG_DBS + (2U * qid + 1U) * stride);

    return 0;
}

static int nvme_submit(nvme_controller_t *ctrl, nvme_queue_t *queue, nvme_command_t *command) {
    uint16_t expected_cid = queue->cid++;

    command->cid = expected_cid;

    queue->sq[queue->sq_tail] = *command;

    asm volatile("mfence" ::: "memory");

    queue->sq_tail =
        (queue->sq_tail + 1) % NVME_QUEUE_DEPTH;

    *queue->sq_db = queue->sq_tail;

    for (uint32_t i = 0; i < NVME_TIMEOUT; i++) {
        volatile nvme_completion_t *completion =
            &queue->cq[queue->cq_head];

        asm volatile("lfence" ::: "memory");

        uint16_t completion_status = completion->status;

        if ((completion_status & 1) == queue->phase) {
            uint16_t cid = completion->cid;
            uint16_t sq_id = completion->sq_id;
            uint16_t status = completion_status >> 1;

            queue->cq_head++;

            if (queue->cq_head == NVME_QUEUE_DEPTH) {
                queue->cq_head = 0;
                queue->phase ^= 1;
            }

            *queue->cq_db = queue->cq_head;

            if (cid != expected_cid || sq_id != queue->qid) {
                return -1;
            }

            if (status != 0) {
                return -1;
            }

            return 0;
        }
    }

    return -1;
}

static int nvme_identify(nvme_controller_t *ctrl, uint32_t nsid, uint32_t cns) {
    memset(ctrl->identify_buffer, 0, NVME_PAGE_SIZE);

    nvme_command_t command;
    memset(&command, 0, sizeof(command));

    command.opcode = NVME_ADMIN_IDENTIFY;
    command.nsid = nsid;
    command.prp1 = ctrl->identify_phys;
    command.cdw10 = cns;

    return nvme_submit(ctrl, &ctrl->admin_queue, &command);
}

static int nvme_create_io_queues(nvme_controller_t *ctrl) {
    nvme_command_t command;

    memset(&command, 0, sizeof(command));

    command.opcode = NVME_ADMIN_CREATE_CQ;
    command.prp1 = ctrl->io_queue.cq_phys;

    command.cdw10 = 1U | ((NVME_QUEUE_DEPTH - 1U) << 16);

    command.cdw11 = 1;

    if (nvme_submit(ctrl, &ctrl->admin_queue, &command) != 0) {
        return -1;
    }

    memset(&command, 0, sizeof(command));

    command.opcode = NVME_ADMIN_CREATE_SQ;
    command.prp1 = ctrl->io_queue.sq_phys;

    command.cdw10 = 1U | ((NVME_QUEUE_DEPTH - 1U) << 16);

    command.cdw11 = (1U << 16) | 1U;

    return nvme_submit(ctrl, &ctrl->admin_queue, &command);
}

static int nvme_read_sectors(nvme_namespace_t *ns, uint64_t lba, uint32_t count, void *buffer) {
    if (!ns || !ns->controller || !buffer || count == 0) {
        return -1;
    }

    nvme_controller_t *ctrl = ns->controller;

    uint64_t bytes = (uint64_t)count * ns->sector_size;

    if (bytes > NVME_PAGE_SIZE) {
        return -1;
    }

    nvme_command_t command;
    memset(&command, 0, sizeof(command));

    command.opcode = NVME_IO_READ;
    command.nsid = ns->namespace_id;
    command.prp1 = ctrl->bounce_phys;

    command.cdw10 = (uint32_t)lba;
    command.cdw11 = (uint32_t)(lba >> 32);
    command.cdw12 = count - 1;

    if (nvme_submit(ctrl, &ctrl->io_queue, &command) != 0) {
        return -1;
    }

    memcpy(buffer, ctrl->bounce_buffer, (size_t)bytes);

    return 0;
}

static int nvme_block_read(void *ctx, uint64_t lba, uint32_t count, void *buffer) {
    nvme_namespace_t *ns = ctx;

    if (!ns || !buffer || count == 0 || ns->sector_size == 0) {
        return -1;
    }

    if (lba >= ns->sector_count ||
        count > ns->sector_count - lba) {
        return -1;
    }

    uint32_t max_sectors = NVME_PAGE_SIZE / ns->sector_size;

    if (max_sectors == 0) {
        return -1;
    }

    while (count > 0) {
        uint32_t n = count > max_sectors ? max_sectors : count;

        if (nvme_read_sectors(ns, lba, n, buffer) != 0) {
            return -1;
        }

        lba += n;
        count -= n;

        buffer = (uint8_t *)buffer + (size_t)n * ns->sector_size;
    }

    return 0;
}

static void nvme_make_name(char *name, uint32_t index) {
    const char prefix[] = "nvme0n";

    memcpy(name, prefix, sizeof(prefix) - 1);

    uint32_t number = index + 1;

    if (number < 10) {
        name[6] = '0' + number;
        name[7] = '\0';
    } else {
        name[6] = '0' + (number / 10);
        name[7] = '0' + (number % 10);
        name[8] = '\0';
    }
}

static int nvme_identify_namespace(nvme_controller_t *ctrl, uint32_t nsid, nvme_namespace_t *ns) {
    if (nvme_identify(ctrl, nsid, NVME_IDENTIFY_NAMESPACE) != 0) {
        return -1;
    }

    uint8_t *data = ctrl->identify_buffer;

    uint64_t nsze = *(uint64_t *)(data + 0);

    uint8_t nlbaf = data[25];
    uint8_t flbas = data[26] & 0x0F;

    if (flbas > nlbaf) {
        return -1;
    }

    uint32_t lbaf_offset = 128 + (uint32_t)flbas * 4;

    uint16_t metadata_size =
        *(uint16_t *)(data + lbaf_offset);

    uint8_t lbads = data[lbaf_offset + 2];

    if (metadata_size != 0) {
        return -1;
    }

    if (lbads < 9 || lbads > 12) {
        return -1;
    }

    uint32_t sector_size = 1U << lbads;

    if (nsze == 0 || sector_size > NVME_PAGE_SIZE) {
        return -1;
    }

    ns->controller = ctrl;
    ns->namespace_id = nsid;
    ns->sector_count = nsze;
    ns->sector_size = sector_size;

    return 0;
}

static int nvme_register_namespace(nvme_controller_t *ctrl, uint32_t nsid) {
    if (ctrl->namespace_count >= NVME_MAX_NAMESPACES) {
        return -1;
    }

    uint32_t index = ctrl->namespace_count;

    nvme_namespace_t *ns = &ctrl->namespaces[index];

    if (nvme_identify_namespace(ctrl, nsid, ns) != 0) {
        log_kernel("NVMe: Cannot identify namespace %u\n", nsid);
        return -1;
    }

    block_device_t *block = &ctrl->block_devices[index];

    nvme_make_name(ctrl->namespace_names[index], index);

    memset(block, 0, sizeof(*block));

    block->name = ctrl->namespace_names[index];
    block->sector_size = ns->sector_size;
    block->sector_count = ns->sector_count;
    block->type = BLOCK_DEVICE_NVME;
    block->read = nvme_block_read;
    block->write = NULL;
    block->ctx = ns;

    if (block_device_register(block) != 0) {
        log_kernel("NVMe: Failed to register %s\n", block->name);
        return -1;
    }

    ctrl->namespace_count++;

    log_kernel("NVMe: Registered %s (NSID %u, %llu sectors, %u bytes/sector)\n", block->name, nsid, (unsigned long long)ns->sector_count, ns->sector_size);

    return 0;
}

static int nvme_enumerate_namespaces(nvme_controller_t *ctrl) {
    if (nvme_identify(ctrl, 0, NVME_IDENTIFY_ACTIVE_NS) != 0) {
        log_kernel("NVMe: Active namespace list failed\n");
        return -1;
    }

    uint32_t namespace_ids[NVME_MAX_NAMESPACES];
    uint32_t found = 0;

    uint32_t *list = (uint32_t *)ctrl->identify_buffer;

    for (uint32_t i = 0; i < NVME_PAGE_SIZE / sizeof(uint32_t); i++) {
        uint32_t nsid = list[i];

        if (nsid == 0) {
            break;
        }

        if (found < NVME_MAX_NAMESPACES) {
            namespace_ids[found++] = nsid;
        } else {
            log_kernel("NVMe: Namespace limit reached (%u)\n", NVME_MAX_NAMESPACES);
            break;
        }
    }

    if (found == 0) {
        log_kernel("NVMe: No active namespaces found\n");
        return -1;
    }

    for (uint32_t i = 0; i < found; i++) {
        nvme_register_namespace(ctrl, namespace_ids[i]);
    }

    return ctrl->namespace_count ? 0 : -1;
}

int nvme_init(void) {
    if (!pci_nvme_found) {
        return -1;
    }

    nvme_controller_t *ctrl = &nvme_controller;

    memset(ctrl, 0, sizeof(*ctrl));

    pci_enable_mmio_busmaster(pci_nvme_bus, pci_nvme_slot, pci_nvme_func);

    uint64_t bar = pci_get_bar0(pci_nvme_bus, pci_nvme_slot, pci_nvme_func);

    if (!bar || (bar & 0xFFF)) {
        log_kernel("NVMe: Invalid BAR0\n");
        return -1;
    }

    for (uint64_t offset = 0; offset < 0x2000; offset += NVME_PAGE_SIZE) {
        uint64_t virt = HHDM_BASE + bar + offset;

        if (!virt_to_phys(virt)) {
            if (!map_page(virt, bar + offset, PAGE_RW | PAGE_PCD | PAGE_PWT)) {
                log_kernel("NVMe: MMIO mapping failed\n");
                return -1;
            }
        }
    }

    ctrl->regs = (volatile uint8_t *)(HHDM_BASE + bar);

    uint64_t cap = nvme_mmio_read64(ctrl, NVME_REG_CAP);

    uint32_t mqes = (uint32_t)(cap & 0xFFFF);
    uint32_t mpsmin = (uint32_t)((cap >> 48) & 0xF);
    uint32_t dstrd = (uint32_t)((cap >> 32) & 0xF);

    uint32_t stride = 4U << dstrd;
    uint32_t last_doorbell = NVME_REG_DBS + 3U * stride + sizeof(uint32_t);

    if (mqes < NVME_QUEUE_DEPTH - 1 || mpsmin != 0 || last_doorbell > 0x2000) {
        log_kernel("NVMe: Unsupported controller capabilities\n");
        return -1;
    }

    uint32_t cc = nvme_mmio_read32(ctrl, NVME_REG_CC);

    if (cc & 1) {
        nvme_mmio_write32(ctrl, NVME_REG_CC, cc & ~1U);

        if (nvme_wait_ready(ctrl, 0) != 0) {
            log_kernel("NVMe: Controller disable timeout\n");
            return -1;
        }
    }

    if (nvme_queue_alloc(ctrl, &ctrl->admin_queue, 0) != 0) {
        return -1;
    }

    nvme_mmio_write32(ctrl, NVME_REG_AQA, (NVME_QUEUE_DEPTH - 1) | ((NVME_QUEUE_DEPTH - 1) << 16));

    *(volatile uint64_t *)(ctrl->regs + NVME_REG_ASQ) = ctrl->admin_queue.sq_phys;
    *(volatile uint64_t *)(ctrl->regs + NVME_REG_ACQ) = ctrl->admin_queue.cq_phys;

    nvme_mmio_write32(ctrl, NVME_REG_CC, 1U | (6U << 16) | (4U << 20));

    if (nvme_wait_ready(ctrl, 1) != 0) {
        log_kernel("NVMe: Controller enable timeout\n");
        return -1;
    }

    ctrl->identify_phys = pmm_alloc_pages(1);

    if (!ctrl->identify_phys) {
        return -1;
    }

    ctrl->identify_buffer = phys_to_virt(ctrl->identify_phys);

    if (nvme_identify(ctrl, 0, NVME_IDENTIFY_CONTROLLER) != 0) {
        log_kernel("NVMe: Controller identify failed\n");
        return -1;
    }

    if (nvme_queue_alloc(ctrl, &ctrl->io_queue, 1) != 0) {
        return -1;
    }

    if (nvme_create_io_queues(ctrl) != 0) {
        log_kernel("NVMe: I/O queue creation failed\n");
        return -1;
    }

    ctrl->bounce_phys = pmm_alloc_pages(1);

    if (!ctrl->bounce_phys) {
        return -1;
    }

    ctrl->bounce_buffer = phys_to_virt(ctrl->bounce_phys);

    memset(ctrl->bounce_buffer, 0, NVME_PAGE_SIZE);

    if (nvme_enumerate_namespaces(ctrl) != 0) {
        log_kernel("NVMe: Namespace enumeration failed\n");
        return -1;
    }

    log_kernel("NVMe: Initialization complete (%u namespaces)\n", ctrl->namespace_count);

    return 0;
}