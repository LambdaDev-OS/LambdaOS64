#include <vfs.h>
#include <dma.h>
#include <pci.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <ahci.h>
#include <kprint.h>
#include <colors.h>
#include <paging.h>
#include <storage.h>
#include <hhdm.h>
#include <heap.h>
#include <isr.h>
#include <pmm.h>
#include <tsc.h>

uint32_t ahci_controller_count = 0;

ahci_controller_t *ahci_controllers = NULL;

int ahci_disk_port = -1;
uint32_t ahci_port_count = 0;

static int ahci_port_setup(ahci_port_context_t *p);

int ahci_init(void) {
    ahci_controllers = NULL;
    ahci_controller_count = 0;
    ahci_port_count = 0;

    if (!pci_ahci_controllers) {
        log_error("AHCI: No AHCI controllers found!\n");
        return 1;
    }

    ahci_controller_t *tail = NULL;

    for (pci_ahci_controller_t *pci = pci_ahci_controllers; pci; pci = pci->next) {

        ahci_controller_t *controller = kmalloc(sizeof(ahci_controller_t));

        if (!controller) {
            log_error("AHCI: Controller allocation failed!\n");
            continue;
        }

        memset(controller, 0, sizeof(*controller));

        controller->pci_device = pci;

        controller->irq_line = pci_read_byte(pci->bus, pci->slot, pci->func, 0x3C);
        controller->irq_pin = pci_read_byte(pci->bus, pci->slot, pci->func, 0x3D);
        controller->abar = pci_get_bar5(pci->bus, pci->slot, pci->func);

        if (!controller->abar) {
            log_error("AHCI: Invalid ABAR!\n");
            kfree(controller);
            continue;
        }

        pci_enable_mmio_busmaster(pci->bus, pci->slot, pci->func);

        bool mapping_ok = true;

        for (uint64_t off = 0; off < 0x2000; off += 0x1000) {
            uint64_t virt = HHDM_BASE + controller->abar + off;
            uint64_t phys = controller->abar + off;

            uint64_t existing = virt_to_phys(virt);

            if (existing == phys) {
                continue;
            }

            if (!map_page(virt, phys, PAGE_RW | PAGE_PCD | PAGE_PWT)) {
                log_error("AHCI: ABAR mapping failed!\n");
                kfree(controller);
                controller = NULL;
                break;
            }
        }

        if (!controller) {
            continue;
        }

        if (!mapping_ok) {
            log_error("AHCI: ABAR mapping failed!\n");
            kfree(controller);
            continue;
        }

        controller->regs = (volatile HBA_MEM*)(HHDM_BASE + controller->abar);

        controller->implemented_ports = controller->regs->head.pi;

        controller->regs->head.ghc |= HBA_GHC_AE;
        controller->regs->head.ghc &= ~HBA_GHC_IE;

        for (uint32_t i = 0; i < 32; i++) {
            if (!(controller->implemented_ports & (1U << i))) {
                continue;
            }

            volatile HBA_PORT *regs = &controller->regs->ports[i];
            regs->ie = 0;

            if ((regs->ssts & 0x0F) != 3 || ((regs->ssts >> 8) & 0x0F) != 1 ||
                regs->sig != 0x00000101) {
                continue;
            }

            ahci_port_context_t *port_ctx = kmalloc(sizeof(ahci_port_context_t));

            if (!port_ctx) {
                log_error("AHCI: Port context allocation failed!\n");
                continue;
            }

            memset(port_ctx, 0, sizeof(*port_ctx));

            port_ctx->port_num = (uint8_t)i;
            port_ctx->regs = regs;
            port_ctx->controller = controller;

            if (ahci_port_setup(port_ctx) != 0) {
                log_error("AHCI: Port setup failed!\n");
                kfree(port_ctx);
                continue;
            }

            port_ctx->index = ahci_port_count++;

            if (!controller->ports) {
                controller->ports = port_ctx;
            } else {
                controller->ports_tail->next = port_ctx;
            }

            controller->ports_tail = port_ctx;
            controller->port_count++;
        }

        controller->regs->head.is = 0xFFFFFFFF;

        if (!ahci_controllers) {
            ahci_controllers = controller;
        } else {
            tail->next = controller;
        }

        tail = controller;
        ahci_controller_count++;

        if (controller->irq_pin != 0 && controller->irq_line >= 3 && controller->irq_line <= 15) {
            if (register_irq_shared_handler(controller->irq_line, ahci_irq_handler, controller) == 0) {
                pic_unmask_irq(controller->irq_line);

                controller->regs->head.ghc |= HBA_GHC_IE;
                log_kernel("AHCI: Shared IRQ handler registered!\n");
            } else {
                controller->irq_line = 0;
                controller->regs->head.ghc &= ~HBA_GHC_IE;

                log_error("AHCI: IRQ handler registration failed! Controller cannot perform I/O.\n");
            }
        } else {
            controller->irq_line = 0;
            controller->regs->head.ghc &= ~HBA_GHC_IE;

            log_error("AHCI: No usable PCI INTx IRQ! Controller cannot perform I/O.\n");
        }

        log_kernel("AHCI: Controller initialized!\n");
    }

    if (!ahci_controller_count) {
        log_error("AHCI: No controller could be initialized!\n");
        return 1;
    }

    return 0;
}

static ahci_port_context_t *ahci_get_port(uint32_t index) {
    for (ahci_controller_t *c = ahci_controllers; c; c = c->next) {
        for (ahci_port_context_t *p = c->ports; p; p = p->next) {
            if (p->index == index) {
                return p;
            }
        }
    }

    return NULL;
}

int ahci_port_is_sata(int index) {
    return index >= 0 && (uint32_t)index < ahci_port_count;
}

static int ahci_stop_engine(volatile HBA_PORT *port) {
    port->cmd &= ~HBA_PORT_CMD_ST;
    uint64_t start = rdtsc();

    while (port->cmd & HBA_PORT_CMD_CR) {
        if (tsc_timeout(1000, start)) {
            return -1;
        }
    }

    port->cmd &= ~HBA_PORT_CMD_FRE;

    while (port->cmd & HBA_PORT_CMD_FR) {
        if (tsc_timeout(1000, start)) {
            return -1;
        }
    }

    return 0;
}

static void ahci_start_engine(volatile HBA_PORT *port) {
    port->serr = 0xFFFFFFFF;
    port->is = 0xFFFFFFFF;
    port->cmd |= HBA_PORT_CMD_FRE;
    port->cmd |= HBA_PORT_CMD_ST;
}

static int ahci_port_setup(ahci_port_context_t *p) {
    p->cmd_list_phys = pmm_alloc_page();
    uint64_t table_phys = pmm_alloc_page();
    p->data_phys = pmm_alloc_page();

    if (!p->cmd_list_phys || !table_phys || !p->data_phys ||
        ahci_stop_engine(p->regs) != 0) {
        return -1;
    }

    p->cmd_list = (HBA_CMD_HEADER *)PHYS_PTR(p->cmd_list_phys);
    p->fis_area_phys = p->cmd_list_phys + 1024;
    p->fis_area = PHYS_PTR(p->fis_area_phys);
    memset(p->cmd_list, 0, 4096);

    p->cmd_tables = kmalloc(sizeof(*p->cmd_tables));
    p->cmd_tables_phys = kmalloc(sizeof(*p->cmd_tables_phys));

    if (!p->cmd_tables || !p->cmd_tables_phys) {
        return -1;
    }

    p->cmd_tables[0] = (HBA_CMD_TBL *)PHYS_PTR(table_phys);
    p->cmd_tables_phys[0] = table_phys;
    p->command_slots = 1;

    p->regs->clb = (uint32_t)p->cmd_list_phys;
    p->regs->clbu = (uint32_t)(p->cmd_list_phys >> 32);
    p->regs->fb = (uint32_t)p->fis_area_phys;
    p->regs->fbu = (uint32_t)(p->fis_area_phys >> 32);

    ahci_start_engine(p->regs);
    p->regs->ie = HBA_PxIE_DEFAULT | HBA_PxIS_PSS;

    return 0;
}

static int ahci_wait(ahci_port_context_t *p) {
    if (!p || !p->regs || !p->active_slot) {
        return -1;
    }

    uint64_t flags;
    asm volatile("pushfq; popq %0" : "=r"(flags));

    if (!(flags & (1ULL << 9))) {
        return -1;
    }

    bool irq_available = p->controller && p->controller->irq_line >= 3 && p->controller->irq_line <= 15;

    uint64_t start = rdtsc();

    for (;;) {
        asm volatile("cli" ::: "memory");

        uint32_t status = p->regs->is;

        if (status & AHCI_PXIS_FATAL_ERRORS) {
            p->regs->is = status;
            __atomic_store_n(&p->command_error, 1, __ATOMIC_RELEASE);
        }

        if (!(p->regs->ci & p->active_slot)) {
            __atomic_store_n(&p->command_completed, 1, __ATOMIC_RELEASE);
        }

        if (p->command_error || p->command_completed ||
            tsc_timeout(10000, start)) {
            break;
        }

        if (irq_available) {
            asm volatile("sti; hlt" ::: "memory");
        } else {
            asm volatile("sti" ::: "memory");
            asm volatile("pause");
        }
    }

    asm volatile("cli" ::: "memory");

    int result = (p->command_completed && !p->command_error) ? 0 : -1;

    asm volatile("sti" ::: "memory");

    return result;
}

static int ahci_command(ahci_port_context_t *p, uint8_t command, uint64_t lba, uint32_t count, uint32_t bytes, int write) {
    uint64_t flags;
    asm volatile("pushfq; popq %0" : "=r"(flags));

    volatile HBA_PORT *port = p->regs;
    uint8_t *table = (uint8_t *)p->cmd_tables[0];
    uint64_t start = rdtsc();

    if (port->tfd & (0x80 | 0x08)) {
        return -2;
    }

    memset(table, 0, 256);

    HBA_CMD_HEADER *cmd = &p->cmd_list[0];
    cmd->flags = 5 | (write ? (1 << 6) : 0);
    cmd->prdtl = bytes ? 1 : 0;
    cmd->prdbc = 0;
    cmd->ctba = (uint32_t)p->cmd_tables_phys[0];
    cmd->ctbau = (uint32_t)(p->cmd_tables_phys[0] >> 32);

    FIS_REG_H2D *fis = (FIS_REG_H2D *)table;
    fis->fis_type = AHCI_FIS_TYPE_REG_H2D;
    fis->pmport_c = (1 << 7);
    fis->command = command;
    fis->device = (command == ATA_CMD_IDENTIFY) ? 0 : (1 << 6);
    fis->lba0 = (uint8_t)lba;
    fis->lba1 = (uint8_t)(lba >> 8);
    fis->lba2 = (uint8_t)(lba >> 16);
    fis->lba3 = (uint8_t)(lba >> 24);
    fis->lba4 = (uint8_t)(lba >> 32);
    fis->lba5 = (uint8_t)(lba >> 40);
    fis->count = count & 0xFF;
    fis->count_high = (count >> 8) & 0xFF;

    if (bytes) {
        HBA_PRDT_ENTRY *prdt = (HBA_PRDT_ENTRY *)(table + 0x80);
        prdt->dba = (uint32_t)p->data_phys;
        prdt->dbau = (uint32_t)(p->data_phys >> 32);
        prdt->dbc = bytes - 1;
    }

    if (!(flags & (1ULL << 9))) {
        return -4;
    }

    asm volatile("cli" ::: "memory");

    port->is = 0xFFFFFFFF;
    p->controller->regs->head.is = (1U << p->port_num);
    p->irq_status = 0;
    p->command_completed = 0;
    p->command_error = 0;
    p->active_slot = 1;

    asm volatile("" ::: "memory");

    port->ci = 1;

    asm volatile("sti" ::: "memory");

    int result = ahci_wait(p);

    p->active_slot = 0;

    if (result != 0) {
        ahci_stop_engine(port);
        ahci_start_engine(port);
        return -3;
    }

    return 0;
}

static int ahci_rw(uint32_t index, uint64_t lba, uint32_t count, void *buffer, int write) {
    ahci_port_context_t *p = ahci_get_port(index);

    if (!p || !buffer || count == 0) {
        return -1;
    }

    uint8_t *data = (uint8_t *)PHYS_PTR(p->data_phys);
    uint8_t *buf = buffer;
    int result = 0;

    while (__atomic_test_and_set(&p->busy, __ATOMIC_ACQUIRE)) {
        asm volatile("pause");
    }

    while (count > 0 && result == 0) {
        uint32_t n = count > 8 ? 8 : count;

        if (write) {
            memcpy(data, buf, n * 512);
        }

        result = ahci_command(p, write ? ATA_CMD_WRITE_DMA_EXT : ATA_CMD_READ_DMA_EXT, lba, n, n * 512, write);

        if (result == 0 && !write) {
            memcpy(buf, data, n * 512);
        }

        lba += n;
        buf += n * 512;
        count -= n;
    }

    if (result == 0 && write) {
        result = ahci_command(p, 0xEA, 0, 0, 0, 0);
    }

    __atomic_clear(&p->busy, __ATOMIC_RELEASE);

    return result;
}

int ahci_find_port(void) {
    uint8_t mbr[512];

    for (uint32_t i = 0; i < ahci_port_count; i++) {
        if (ahci_read(i, 0, 1, mbr) == 0 && mbr_matches_boot_disk(mbr)) {
            return i;
        }
    }

    return -1;
}

static int ahci_identify(uint32_t index, uint16_t *identify) {
    ahci_port_context_t *p = ahci_get_port(index);

    if (!p || !identify) {
        return -1;
    }

    while (__atomic_test_and_set(&p->busy, __ATOMIC_ACQUIRE)) {
        asm volatile("pause");
    }

    int result = ahci_command(p, ATA_CMD_IDENTIFY, 0, 0, 512, 0);

    if (result == 0) {
        memcpy(identify, PHYS_PTR(p->data_phys), 512);
    }

    __atomic_clear(&p->busy, __ATOMIC_RELEASE);

    return result;
}


int ahci_get_device_info(int port, ahci_device_info_t *info) {
    if (!info || port < 0 || (uint32_t)port >= ahci_port_count) {
        return -1;
    }

    uint16_t identify[256] __attribute__((aligned(4096)));

    if (ahci_identify((uint32_t)port, identify) != 0) {
        return -2;
    }

    memset(info, 0, sizeof(*info));

    info->lba48_supported =
        (identify[83] & (1 << 10)) != 0;

    if (info->lba48_supported) {
        info->sector_count = ((uint64_t)identify[103] << 48) | ((uint64_t)identify[102] << 32) | ((uint64_t)identify[101] << 16) | ((uint64_t)identify[100]);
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

    if (info->sector_count == 0 ||
        info->sector_size == 0) {
        return -3;
    }

    if (info->sector_count >
        UINT64_MAX / info->sector_size) {
        return -4;
    }

    info->capacity_bytes = info->sector_count * info->sector_size;

    return 0;
}

int ahci_read(uint32_t index, uint64_t lba, uint32_t count, void *buffer) {
    return ahci_rw(index, lba, count, buffer, 0);
}

int ahci_write(uint32_t index, uint64_t lba, uint32_t count, const void *buffer) {
    return ahci_rw(index, lba, count, (void *)buffer, 1);
}

size_t devsda_read(vfs_node_t *node, void *buf, size_t len) {
    (void)node;

    if (!buf || len == 0) {
        return 0;
    }

    if (ahci_disk_port < 0) {
        return 0;
    }

    if (len % 512 != 0) {
        return 0;
    }

    uint16_t sectors = len / 512;
    size_t done = 0;

    while (sectors > 0) {
        uint16_t chunk = sectors > 16 ? 16 : sectors;

        if (ahci_read(ahci_disk_port, done / 512, chunk, (uint8_t *)buf + done) != 0) {
            return done;
        }

        done += chunk * 512;
        sectors -= chunk;
    }

    return done;
}

size_t devsda_write(vfs_node_t *node, const void *buf, size_t len) {
    (void)node;

    if (!buf || len == 0) {
        return 0;
    }

    if (ahci_disk_port < 0) {
        return 0;
    }

    if (len % 512 != 0) {
        return 0;
    }

    uint32_t sectors = len / 512;
    size_t done = 0;

    while (sectors > 0) {
        uint16_t count = sectors > 16 ? 16 : sectors;

        if (ahci_write(ahci_disk_port, done / 512, count, (const uint8_t *)buf + done) != 0) {
            break;
        }

        done += (size_t)count * 512;
        sectors -= count;
    }

    return done;
}