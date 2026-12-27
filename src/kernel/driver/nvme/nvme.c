#include <nvme.h>
#include <pci.h>
#include <block.h>
#include <paging.h>
#include <pmm.h>
#include <hhdm.h>
#include <heap.h>
#include <isr.h>
#include <ports.h>
#include <tsc.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <kprint.h>

static uint32_t controller_count = 0;

static uint32_t reg_read32(nvme_controller_t *c, uint32_t off) {
    return *(volatile uint32_t *)(c->regs + off);
}

static void reg_write32(nvme_controller_t *c, uint32_t off, uint32_t value) {
    *(volatile uint32_t *)(c->regs + off) = value;
}

static uint64_t reg_read64(nvme_controller_t *c, uint32_t off) {
    return *(volatile uint64_t *)(c->regs + off);
}

static void reg_write64(nvme_controller_t *c, uint32_t off, uint64_t value) {
    *(volatile uint64_t *)(c->regs + off) = value;
}

static bool queue_pending(nvme_queue_t *q) {
    return q->cq && (q->cq[q->cq_head].status & 1) == q->phase;
}

static void nvme_irq(uint8_t irq, void *context) {
    (void)irq;
    nvme_controller_t *c = context;

    if (queue_pending(&c->admin_queue) || queue_pending(&c->io_queue)) {
        reg_write32(c, NVME_REG_INTMS, 1);
    }
}

static int nvme_wait_ready(nvme_controller_t *c, uint32_t ready) {
    uint64_t start = rdtsc();

    while (!tsc_timeout(5000, start)) {
        uint32_t csts = reg_read32(c, NVME_REG_CSTS);

        if (ready && (csts & 2)) {
            return -1;
        }

        if ((csts & 1) == ready) {
            return 0;
        }
    }

    return -1;
}

static bool nvme_wait(nvme_controller_t *c, nvme_queue_t *q) {
    uint64_t flags;
    asm volatile("pushfq; popq %0" : "=r"(flags));
    bool irqs_on = flags & (1ULL << 9);
    bool sleep = irqs_on && c->irq < 16;
    uint64_t start = rdtsc();
    bool done = false;

    for (;;) {
        asm volatile("cli" ::: "memory");

        done = queue_pending(q);

        if (done || tsc_timeout(10000, start)) {
            break;
        }

        if (sleep) {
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

    return done;
}

static int nvme_submit(nvme_controller_t *c, nvme_queue_t *q, nvme_command_t *command) {
    command->cid = q->cid++;
    q->sq[q->sq_tail] = *command;
    asm volatile("mfence" ::: "memory");

    q->sq_tail = (q->sq_tail + 1) % c->depth;
    *q->sq_db = q->sq_tail;

    if (!nvme_wait(c, q)) {
        return -1;
    }

    volatile nvme_completion_t *done = &q->cq[q->cq_head];
    uint16_t status = done->status >> 1;
    uint16_t cid = done->cid;

    q->cq_head = (q->cq_head + 1) % c->depth;

    if (q->cq_head == 0) {
        q->phase ^= 1;
    }

    *q->cq_db = q->cq_head;

    if (c->irq < 16) {
        reg_write32(c, NVME_REG_INTMC, 1);
    }

    return (status == 0 && cid == command->cid) ? 0 : -1;
}

static int nvme_queue_alloc(nvme_controller_t *c, nvme_queue_t *q, uint16_t qid) {
    q->sq_phys = pmm_alloc_page();
    q->cq_phys = pmm_alloc_page();

    if (!q->sq_phys || !q->cq_phys) {
        return -1;
    }

    q->sq = phys_to_virt(q->sq_phys);
    memset(q->sq, 0, NVME_PAGE_SIZE);
    memset(phys_to_virt(q->cq_phys), 0, NVME_PAGE_SIZE);

    uint32_t stride = 4U << ((reg_read64(c, NVME_REG_CAP) >> 32) & 0xF);

    q->sq_db = (volatile uint32_t *)(c->regs + NVME_REG_DBS + 2U * qid * stride);
    q->cq_db = (volatile uint32_t *)(c->regs + NVME_REG_DBS + (2U * qid + 1U) * stride);
    q->phase = 1;
    q->qid = qid;
    q->cq = phys_to_virt(q->cq_phys);

    return 0;
}

static int nvme_identify(nvme_controller_t *c, uint32_t nsid, uint32_t cns) {
    nvme_command_t command;
    memset(&command, 0, sizeof(command));

    command.opcode = NVME_ADMIN_IDENTIFY;
    command.nsid = nsid;
    command.prp1 = c->data_phys;
    command.cdw10 = cns;

    return nvme_submit(c, &c->admin_queue, &command);
}

static int nvme_io(nvme_namespace_t *ns, uint8_t opcode, uint64_t lba, uint32_t count) {
    nvme_command_t command;
    memset(&command, 0, sizeof(command));

    command.opcode = opcode;
    command.nsid = ns->namespace_id;

    if (opcode != NVME_IO_FLUSH) {
        command.prp1 = ns->controller->data_phys;
        command.cdw10 = (uint32_t)lba;
        command.cdw11 = (uint32_t)(lba >> 32);
        command.cdw12 = count - 1;
    }

    return nvme_submit(ns->controller, &ns->controller->io_queue, &command);
}

static int nvme_rw(nvme_namespace_t *ns, uint64_t lba, uint32_t count, uint8_t *buffer, bool write) {
    if (!ns || !buffer || count == 0 || lba >= ns->sector_count ||
        count > ns->sector_count - lba) {
        return -1;
    }

    nvme_controller_t *c = ns->controller;
    uint32_t max = NVME_PAGE_SIZE / ns->sector_size;
    int result = 0;

    while (__atomic_test_and_set(&c->busy, __ATOMIC_ACQUIRE)) {
        asm volatile("pause");
    }

    while (count > 0 && result == 0) {
        uint32_t n = count > max ? max : count;
        size_t bytes = (size_t)n * ns->sector_size;

        if (write) {
            memcpy(c->data, buffer, bytes);
        }

        result = nvme_io(ns, write ? NVME_IO_WRITE : NVME_IO_READ, lba, n);

        if (result == 0 && !write) {
            memcpy(buffer, c->data, bytes);
        }

        lba += n;
        count -= n;
        buffer += bytes;
    }

    if (result == 0 && write) {
        result = nvme_io(ns, NVME_IO_FLUSH, 0, 0);
    }

    __atomic_clear(&c->busy, __ATOMIC_RELEASE);

    return result;
}

static int nvme_block_read(void *ctx, uint64_t lba, uint32_t count, void *buffer) {
    return nvme_rw(ctx, lba, count, buffer, false);
}

static int nvme_block_write(void *ctx, uint64_t lba, uint32_t count, const void *buffer) {
    return nvme_rw(ctx, lba, count, (uint8_t *)buffer, true);
}

static void nvme_add_namespace(nvme_controller_t *c, uint32_t nsid, uint32_t number) {
    if (nvme_identify(c, nsid, NVME_IDENTIFY_NAMESPACE) != 0) {
        return;
    }

    uint64_t sectors = *(uint64_t *)c->data;
    uint8_t flbas = c->data[26] & 0x0F;
    uint8_t *format = c->data + 128 + flbas * 4;
    uint16_t metadata = *(uint16_t *)format;
    uint8_t shift = format[2];

    if (!sectors || flbas > c->data[25] || metadata || shift < 9 || shift > 12) {
        return;
    }

    nvme_namespace_t *ns = kcalloc(1, sizeof(*ns));

    if (!ns) {
        return;
    }

    ns->controller = c;
    ns->namespace_id = nsid;
    ns->sector_count = sectors;
    ns->sector_size = 1U << shift;

    snprintf(ns->name, sizeof(ns->name), "nvme%un%u", c->number, number);

    ns->block.name = ns->name;
    ns->block.sector_size = ns->sector_size;
    ns->block.sector_count = sectors;
    ns->block.type = BLOCK_DEVICE_NVME;
    ns->block.read = nvme_block_read;
    ns->block.write = nvme_block_write;
    ns->block.ctx = ns;

    if (block_device_register(&ns->block) != 0) {
        kfree(ns);
        return;
    }

    log_kernel("NVMe: Registered %s\n", ns->name);
}

static int nvme_setup(nvme_controller_t *c) {
    uint64_t cap = reg_read64(c, NVME_REG_CAP);
    uint32_t entries = (uint32_t)(cap & 0xFFFF) + 1;
    uint32_t stride = 4U << ((cap >> 32) & 0xF);

    if (((cap >> 48) & 0xF) != 0 || NVME_REG_DBS + 4U * stride > 0x2000) {
        return -1;
    }

    uint32_t fit = NVME_PAGE_SIZE / sizeof(nvme_command_t);
    c->depth = entries < fit ? entries : fit;

    reg_write32(c, NVME_REG_CC, reg_read32(c, NVME_REG_CC) & ~1U);

    if (nvme_wait_ready(c, 0) != 0 || nvme_queue_alloc(c, &c->admin_queue, 0) != 0) {
        return -1;
    }

    reg_write32(c, NVME_REG_INTMS, 0xFFFFFFFF);
    reg_write32(c, NVME_REG_AQA, (c->depth - 1U) | ((c->depth - 1U) << 16));
    reg_write64(c, NVME_REG_ASQ, c->admin_queue.sq_phys);
    reg_write64(c, NVME_REG_ACQ, c->admin_queue.cq_phys);
    reg_write32(c, NVME_REG_CC, 1U | (6U << 16) | (4U << 20));

    c->data_phys = pmm_alloc_page();

    if (nvme_wait_ready(c, 1) != 0 || !c->data_phys ||
        nvme_queue_alloc(c, &c->io_queue, 1) != 0) {
        return -1;
    }

    c->data = phys_to_virt(c->data_phys);

    nvme_command_t command;
    memset(&command, 0, sizeof(command));

    command.opcode = NVME_ADMIN_CREATE_CQ;
    command.prp1 = c->io_queue.cq_phys;
    command.cdw10 = 1U | ((c->depth - 1U) << 16);
    command.cdw11 = 1U | 2U;

    if (nvme_submit(c, &c->admin_queue, &command) != 0) {
        return -1;
    }

    memset(&command, 0, sizeof(command));

    command.opcode = NVME_ADMIN_CREATE_SQ;
    command.prp1 = c->io_queue.sq_phys;
    command.cdw10 = 1U | ((c->depth - 1U) << 16);
    command.cdw11 = (1U << 16) | 1U;

    return nvme_submit(c, &c->admin_queue, &command);
}

static void nvme_add_controller(uint8_t bus, uint8_t slot, uint8_t func) {
    uint64_t bar = pci_read_dword(bus, slot, func, 0x10);

    if ((bar & 0x6) == 0x4) {
        bar |= (uint64_t)pci_read_dword(bus, slot, func, 0x14) << 32;
    }

    bar &= ~0xFULL;

    if (!bar) {
        return;
    }

    uint16_t command = pci_read_word(bus, slot, func, 0x04);
    pci_write_word(bus, slot, func, 0x04, (command | 0x06) & ~(1 << 10));

    for (uint64_t off = 0; off < 0x2000; off += NVME_PAGE_SIZE) {
        uint64_t virt = HHDM_BASE + bar + off;

        if (!virt_to_phys(virt) &&
            !map_page(virt, bar + off, PAGE_RW | PAGE_PCD | PAGE_PWT)) {
            return;
        }
    }

    nvme_controller_t *c = kcalloc(1, sizeof(*c));

    if (!c) {
        return;
    }

    c->regs = (volatile uint8_t *)(HHDM_BASE + bar);
    c->irq = 0xFF;
    c->number = controller_count;

    if (nvme_setup(c) != 0) {
        log_error("NVMe: Controller setup failed!\n");
        return;
    }

    uint8_t irq = pci_read_byte(bus, slot, func, 0x3C);

    if (irq < 16 && register_irq_shared_handler(irq, nvme_irq, c) == 0) {
        uint16_t pic = irq < 8 ? 0x21 : 0xA1;
        outb(pic, inb(pic) & ~(1 << (irq & 7)));
        c->irq = irq;
        reg_write32(c, NVME_REG_INTMC, 1);
    }

    controller_count++;

    if (nvme_identify(c, 0, NVME_IDENTIFY_ACTIVE_NS) != 0) {
        return;
    }

    uint32_t *list = kmalloc(NVME_PAGE_SIZE);

    if (!list) {
        return;
    }

    memcpy(list, c->data, NVME_PAGE_SIZE);

    for (uint32_t i = 0; i < NVME_PAGE_SIZE / 4 && list[i]; i++) {
        nvme_add_namespace(c, list[i], i + 1);
    }

    kfree(list);
}

int nvme_init(void) {
    controller_count = 0;

    for (uint16_t bus = 0; bus < 256; bus++) {
        for (uint8_t slot = 0; slot < 32; slot++) {
            for (uint8_t func = 0; func < 8; func++) {
                if (pci_read_word(bus, slot, func, 0x00) == 0xFFFF) {
                    continue;
                }

                if ((pci_read_dword(bus, slot, func, 0x08) >> 8) == 0x010802) {
                    nvme_add_controller(bus, slot, func);
                }
            }
        }
    }

    return controller_count ? 0 : -1;
}