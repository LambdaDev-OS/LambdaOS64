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

uint64_t abar = 0;

uint32_t ahci_controller_count = 0;

ahci_controller_t *ahci_controllers = NULL;

static volatile HBA_MEM *hba = 0;

int ahci_disk_port = -1;

int ahci_init(void) {
    ahci_controllers = NULL;
    ahci_controller_count = 0;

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

        for (uint32_t i = 0; i < 32; i++) {
            if (!(controller->implemented_ports & (1U << i))) {
                continue;
            }

            ahci_port_context_t *port_ctx = kmalloc(sizeof(ahci_port_context_t));

            if (!port_ctx) {
                log_error("AHCI: Port context allocation failed!\n");
                continue;
            }

            memset(port_ctx, 0, sizeof(*port_ctx));

            port_ctx->port_num = (uint8_t)i;
            port_ctx->regs = &controller->regs->ports[i];

            if (!controller->ports) {
                controller->ports = port_ctx;
            } else {
                controller->ports_tail->next = port_ctx;
            }

            controller->ports_tail = port_ctx;
            controller->port_count++;
        }

        controller->regs->head.ghc |= HBA_GHC_AE;
        controller->regs->head.ghc &= ~HBA_GHC_IE;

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

                log_kernel("AHCI: Shared IRQ handler registered!\n");
            } else {
                log_error("AHCI: IRQ handler registration failed!\n");
            }
        } else {
            log_error("AHCI: No usable PCI INTx IRQ!\n");
        }

        if (ahci_controller_count == 1) {
            abar = controller->abar;
            hba = controller->regs;
        }

        log_kernel("AHCI: Controller initialized!\n");
    }

    if (!ahci_controller_count) {
        log_error("AHCI: No controller could be initialized!\n");
        return 1;
    }

    return 0;
}

int ahci_port_is_sata(int port_num) {
    if (!hba || port_num < 0 || port_num >= 32) {
        return 0;
    }

    volatile HBA_PORT *p = &hba->ports[port_num];

    if ((p->ssts & 0x0F) != 3) {
        return 0;
    }

    if (((p->ssts >> 8) & 0x0F) != 1) {
        return 0;
    }

    return p->sig = 0x00000101;
}

static int ahci_stop_engine(volatile HBA_PORT *port) {
    port->cmd &= ~HBA_PORT_CMD_ST;
    port->cmd &= ~HBA_PORT_CMD_FRE;

    uint32_t timeout = 1000000;

    while (port->cmd & (HBA_PORT_CMD_CR | HBA_PORT_CMD_FR)) {
        if (--timeout == 0) {
            return -1;
        }
    }

    return 0;
}

int ahci_find_port(void) {
    uint8_t mbr[512];

    for (int i = 0; i < 32; i++) {
        volatile HBA_PORT *p = &hba->ports[i];

        if ((p->ssts & 0x0F) != 3) {
            continue;
        }

        if (((p->ssts >> 8) & 0x0F) != 1) {
            continue;
        }

        if (p->sig != 0x00000101) {
            continue;
        }

        if (ahci_read(i, 0, 1, mbr) != 0) {
            continue;
        }

        if (mbr_matches_boot_disk(mbr)) {
            return i;
        }
    }

    return -1;
}

static uint64_t ahci_buf_phys(const void *buf, uint32_t bytes) {
    uint64_t v     = (uint64_t)buf;
    uint64_t first = virt_to_phys(v);

    if (!first) {
        return 0;
    }

    for (uint32_t off = 0x1000 - (v & 0xFFF); off < bytes; off += 0x1000) {
        if (virt_to_phys(v + off) != first + off) {
            return 0;
        }
    }

    return first;
}

static int ahci_rw(uint8_t port_num, uint64_t lba, uint16_t count, void *buffer, int write) {
    if (count == 0 || count > 16 || buffer == NULL) {
        return -1;
    }

    volatile HBA_PORT *port = &hba->ports[port_num];

    uint32_t bytes = (uint32_t)count * 512;
    uint64_t buf_phys = ahci_buf_phys(buffer, bytes);

    if (!buf_phys) {
        return -6;
    }

    port->ie = 0;

    if (ahci_stop_engine(port) != 0) {
        return -2;
    }

    port->clb  = (uint32_t)AHCI_CLB_PHYS;
    port->clbu = (uint32_t)(AHCI_CLB_PHYS >> 32);
    port->fb   = (uint32_t)AHCI_FB_PHYS;
    port->fbu  = (uint32_t)(AHCI_FB_PHYS >> 32);

    HBA_CMD_HEADER *cmd_list  = (HBA_CMD_HEADER *)PHYS_PTR(AHCI_CLB_PHYS);
    uint8_t        *fis_area  = (uint8_t *)PHYS_PTR(AHCI_FB_PHYS);
    uint8_t        *cmd_table = (uint8_t *)PHYS_PTR(AHCI_CT_PHYS);

    memset(cmd_list, 0, 1024);
    memset(fis_area, 0, 256);
    memset(cmd_table, 0, 256);

    HBA_CMD_HEADER *cmd = &cmd_list[0];

    cmd->flags = 5 | (write ? (1 << 6) : 0);
    cmd->prdtl = 1;
    cmd->ctba  = (uint32_t)AHCI_CT_PHYS;
    cmd->ctbau = (uint32_t)(AHCI_CT_PHYS >> 32);

    FIS_REG_H2D *fis = (FIS_REG_H2D *)cmd_table;

    fis->fis_type = 0x27;
    fis->pmport_c = (1 << 7);
    fis->command  = write ? ATA_CMD_WRITE_DMA_EXT : ATA_CMD_READ_DMA_EXT;

    fis->lba0 = (uint8_t)(lba);
    fis->lba1 = (uint8_t)(lba >> 8);
    fis->lba2 = (uint8_t)(lba >> 16);
    fis->lba3 = (uint8_t)(lba >> 24);
    fis->lba4 = (uint8_t)(lba >> 32);
    fis->lba5 = (uint8_t)(lba >> 40);

    fis->device     = (1 << 6);
    fis->count      = count & 0xFF;
    fis->count_high = (count >> 8) & 0xFF;

    HBA_PRDT_ENTRY *prdt = (HBA_PRDT_ENTRY *)(cmd_table + 0x80);

    prdt->dba  = (uint32_t)buf_phys;
    prdt->dbau = (uint32_t)(buf_phys >> 32);
    prdt->dbc  = bytes - 1;

    port->serr = 0xFFFFFFFF;
    port->is   = 0xFFFFFFFF;

    port->cmd |= HBA_PORT_CMD_FRE;
    port->cmd |= HBA_PORT_CMD_ST;

    asm volatile("" ::: "memory");

    port->ci |= 1;

    uint32_t timeout = 10000000;

    while (port->ci & 1) {
        if (port->is & HBA_PxIS_TFES) {
            port->cmd &= ~HBA_PORT_CMD_ST;
            return -3;
        }

        if (--timeout == 0) {
            port->cmd &= ~HBA_PORT_CMD_ST;
            return -4;
        }
    }

    port->cmd &= ~HBA_PORT_CMD_ST;

    timeout = 10000000;

    while (port->cmd & HBA_PORT_CMD_CR) {
        if (--timeout == 0) {
            return -5;
        }
    }

    return 0;
}

static int ahci_identify(uint8_t port_num, uint16_t *identify) {
    if (!hba || !identify || port_num >= 32) {
        return -1;
    }

    volatile HBA_PORT *port = &hba->ports[port_num];

    if (ahci_stop_engine(port) != 0) {
        return -2;
    }

    uint64_t buf_phys = ahci_buf_phys(identify, 512);

    if (!buf_phys) {
        return -3;
    }

    port->ie = 0;

    port->clb = (uint32_t)AHCI_CLB_PHYS;
    port->clbu = (uint32_t)(AHCI_CLB_PHYS >> 32);
    port->fb = (uint32_t)AHCI_FB_PHYS;
    port->fbu = (uint32_t)(AHCI_FB_PHYS >> 32);

    HBA_CMD_HEADER *cmd_list = (HBA_CMD_HEADER*)PHYS_PTR(AHCI_CLB_PHYS);

    uint8_t *fis_area = (uint8_t*)PHYS_PTR(AHCI_FB_PHYS);
    uint8_t *cmd_table = (uint8_t*)PHYS_PTR(AHCI_CT_PHYS);

    memset(cmd_list, 0, 1024);
    memset(fis_area, 0, 256);
    memset(cmd_table, 0, 256);
    memset(identify, 0, 512);

    HBA_CMD_HEADER *cmd = &cmd_list[0];

    cmd->flags = 5;
    cmd->prdtl = 1;
    cmd->ctba = (uint32_t)AHCI_CT_PHYS;
    cmd->ctbau = (uint32_t)(AHCI_CT_PHYS >> 32);

    FIS_REG_H2D *fis = (FIS_REG_H2D*)cmd_table;

    fis->fis_type = 0x27;
    fis->pmport_c = (1 << 7);
    fis->command = ATA_CMD_IDENTIFY;
    fis->device = 0;

    HBA_PRDT_ENTRY *prdt = (HBA_PRDT_ENTRY*)(cmd_table + 0x80);

    prdt->dba = (uint32_t)buf_phys;
    prdt->dbau = (uint32_t)(buf_phys >> 32);
    prdt->dbc = 512 - 1;

    port->serr = 0xFFFFFFFF;
    port->is = 0xFFFFFFFF;

    // Wait until port = ready
    uint32_t timeout = 10000000;

    while (port->tfd & (0x80 | 0x08)) {
        if (--timeout == 0) {
            return -4;
        }
    }

    port->cmd |= HBA_PORT_CMD_FRE;
    port->cmd |= HBA_PORT_CMD_ST;

    asm volatile("" ::: "memory");

    port->ci |= 1;

    timeout = 10000000;

    while (port->ci & 1) {
        if (port->is & HBA_PxIS_TFES) {
            port->cmd &= ~HBA_PORT_CMD_ST;
            return -5;
        }

        if (--timeout == 0) {
            port->cmd &= ~HBA_PORT_CMD_ST;
            return -6;
        }
    }

    port->cmd &= ~HBA_PORT_CMD_ST;

    timeout = 10000000;

    while (port->cmd & HBA_PORT_CMD_CR) {
        if (--timeout == 0) {
            return -7;
        }
    }

    return 0;
}


int ahci_get_device_info(int port, ahci_device_info_t *info) {
    if (!info || port < 0 || port >= 32) {
        return -1;
    }

    uint16_t identify[256] __attribute__((aligned(4096)));

    if (ahci_identify((uint8_t)port, identify) != 0) {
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

int ahci_read(uint8_t port_num, uint64_t lba, uint16_t count, void *buffer) {
    return ahci_rw(port_num, lba, count, buffer, 0);
}

int ahci_write(uint8_t port_num, uint64_t lba, uint16_t count, const void *buffer) {
    return ahci_rw(port_num, lba, count, (void *)buffer, 1);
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

        if (ahci_read((uint8_t)ahci_disk_port, done / 512, chunk, (uint8_t *)buf + done) != 0) {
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

        if (ahci_write((uint8_t)ahci_disk_port, done / 512, count, (const uint8_t *)buf + done) != 0) {
            break;
        }

        done += (size_t)count * 512;
        sectors -= count;
    }

    return done;
}