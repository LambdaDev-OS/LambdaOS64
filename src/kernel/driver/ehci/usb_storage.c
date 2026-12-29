#include <ehci.h>
#include <block.h>
#include <pmm.h>
#include <hhdm.h>
#include <heap.h>
#include <tsc.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <kprint.h>

static uint32_t disk_count = 0;

static uint32_t op_read(ehci_t *hc, uint32_t off) {
    return *(volatile uint32_t *)(hc->op + off);
}

static void op_write(ehci_t *hc, uint32_t off, uint32_t value) {
    *(volatile uint32_t *)(hc->op + off) = value;
}

static void delay_ms(uint32_t ms) {
    uint64_t start = rdtsc();

    while (!tsc_timeout(ms, start)) {
        asm volatile("pause");
    }
}

static bool op_wait(ehci_t *hc, uint32_t off, uint32_t mask, uint32_t value) {
    uint64_t start = rdtsc();

    while ((op_read(hc, off) & mask) != value) {
        if (tsc_timeout(1000, start)) {
            return false;
        }
    }

    return true;
}

static void td_fill(ehci_t *hc, int i, uint32_t pid, uint32_t toggle, uint64_t buf, uint32_t len, uint32_t next, uint32_t alt) {
    volatile qtd_t *td = &hc->td[i];

    memset((void *)td, 0, sizeof(*td));
    td->next = next;
    td->alt = alt;
    td->buf[0] = (uint32_t)buf;
    td->token = TD_ACTIVE | (pid << 8) | (3U << 10) | (1U << 15) | (len << 16) | (toggle << 31);
}

static int ehci_run(ehci_t *hc, uint8_t address, uint8_t endpoint, uint16_t mps, int count) {
    op_write(hc, USBCMD, op_read(hc, USBCMD) & ~CMD_ASYNC);

    if (!op_wait(hc, USBSTS, STS_ASYNC, 0)) {
        return -1;
    }

    volatile qh_t *qh = hc->qh;

    qh->ep_char = address | ((uint32_t)endpoint << 8) | (2U << 12) | (1U << 14) | ((uint32_t)mps << 16);
    qh->ep_cap = 1U << 30;
    qh->current = 0;
    memset((void *)&qh->overlay, 0, sizeof(qtd_t));
    qh->overlay.alt = LINK_END;
    qh->overlay.next = (uint32_t)hc->td_phys;

    asm volatile("mfence" ::: "memory");
    op_write(hc, USBCMD, op_read(hc, USBCMD) | CMD_ASYNC);

    uint64_t flags;
    asm volatile("pushfq; popq %0" : "=r"(flags));
    bool irqs_on = flags & (1ULL << 9);
    uint64_t start = rdtsc();
    int result = -1;

    for (;;) {
        asm volatile("cli" ::: "memory");

        bool halted = false;

        for (int i = 0; i < count; i++) {
            halted = halted || (hc->td[i].token & TD_HALTED);
        }

        if (halted) {
            result = -2;
            break;
        }

        if (!(hc->td[count - 1].token & TD_ACTIVE)) {
            result = 0;
            break;
        }

        if (tsc_timeout(5000, start)) {
            break;
        }

        if (irqs_on && !hc->ctrl->polling_fallback) {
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

    return result;
}

static int usb_control(usb_device_t *dev, uint8_t type, uint8_t request, uint16_t value, uint16_t index, void *data, uint16_t length) {
    ehci_t *hc = dev->hc;
    bool in = type & 0x80;
    uint8_t *setup = hc->cmd;

    if (length > 4096) {
        return -1;
    }

    setup[0] = type;
    setup[1] = request;
    setup[2] = value & 0xFF;
    setup[3] = value >> 8;
    setup[4] = index & 0xFF;
    setup[5] = index >> 8;
    setup[6] = length & 0xFF;
    setup[7] = length >> 8;

    if (length && !in) {
        memcpy(hc->data, data, length);
    }

    int count = length ? 3 : 2;
    uint32_t status_td = (uint32_t)(hc->td_phys + (count - 1) * sizeof(qtd_t));

    td_fill(hc, 0, PID_SETUP, 0, hc->cmd_phys, 8, (uint32_t)(hc->td_phys + sizeof(qtd_t)), LINK_END);

    if (length) {
        td_fill(hc, 1, in ? PID_IN : PID_OUT, 1, hc->data_phys, length, status_td, status_td);
    }

    td_fill(hc, count - 1, (length && in) ? PID_OUT : PID_IN, 1, 0, 0, LINK_END, LINK_END);

    int result = ehci_run(hc, dev->address, 0, dev->mps0, count);

    if (result == 0 && length && in) {
        memcpy(data, hc->data, length);
    }

    return result;
}

static int usb_bulk(usb_device_t *dev, bool in, uint64_t phys, uint32_t len) {
    ehci_t *hc = dev->hc;
    uint32_t *toggle = in ? &dev->toggle_in : &dev->toggle_out;

    td_fill(hc, 0, in ? PID_IN : PID_OUT, *toggle, phys, len, LINK_END, LINK_END);

    int result = ehci_run(hc, dev->address, in ? dev->ep_in : dev->ep_out, in ? dev->mps_in : dev->mps_out, 1);

    if (result == 0) {
        *toggle = hc->qh->overlay.token >> 31;
    } else if (result == -2) {
        uint8_t endpoint = in ? (0x80 | dev->ep_in) : dev->ep_out;
        usb_control(dev, 0x02, 1, 0, endpoint, 0, 0);
        *toggle = 0;
    }

    return result;
}

static int scsi_command(usb_device_t *dev, const uint8_t *cdb, uint8_t cdb_len, uint32_t len, bool in) {
    ehci_t *hc = dev->hc;
    uint8_t *cbw = hc->cmd + 64;
    uint8_t *csw = hc->cmd + 128;
    uint32_t tag = ++dev->tag;

    memset(cbw, 0, 31);
    memcpy(cbw, "USBC", 4);
    memcpy(cbw + 4, &tag, 4);
    memcpy(cbw + 8, &len, 4);
    cbw[12] = in ? 0x80 : 0;
    cbw[14] = cdb_len;
    memcpy(cbw + 15, cdb, cdb_len);

    if (usb_bulk(dev, false, hc->cmd_phys + 64, 31) != 0) {
        return -1;
    }

    if (len) {
        int result = usb_bulk(dev, in, hc->data_phys, len);

        if (result != 0 && result != -2) {
            return -1;
        }
    }

    int result = usb_bulk(dev, true, hc->cmd_phys + 128, 13);

    if (result == -2) {
        result = usb_bulk(dev, true, hc->cmd_phys + 128, 13);
    }

    if (result != 0 || memcmp(csw, "USBS", 4) != 0 || memcmp(csw + 4, &tag, 4) != 0) {
        return -1;
    }

    return csw[12] ? -1 : 0;
}

static int usb_disk_rw(usb_device_t *dev, uint64_t lba, uint32_t count, uint8_t *buffer, bool write) {
    if (!dev || !buffer || count == 0 || lba >= dev->block.sector_count ||
        count > dev->block.sector_count - lba) {
        return -1;
    }

    ehci_t *hc = dev->hc;
    int result = 0;

    while (__atomic_test_and_set(&hc->busy, __ATOMIC_ACQUIRE)) {
        asm volatile("pause");
    }

    while (count > 0 && result == 0) {
        uint32_t n = count > 8 ? 8 : count;
        uint8_t cdb[10] = {0};

        cdb[0] = write ? 0x2A : 0x28;
        cdb[2] = lba >> 24;
        cdb[3] = lba >> 16;
        cdb[4] = lba >> 8;
        cdb[5] = lba;
        cdb[8] = n;

        if (write) {
            memcpy(hc->data, buffer, n * 512);
        }

        result = scsi_command(dev, cdb, 10, n * 512, !write);

        if (result == 0 && !write) {
            memcpy(buffer, hc->data, n * 512);
        }

        lba += n;
        count -= n;
        buffer += n * 512;
    }

    __atomic_clear(&hc->busy, __ATOMIC_RELEASE);

    return result;
}

static int usb_block_read(void *ctx, uint64_t lba, uint32_t count, void *buffer) {
    return usb_disk_rw(ctx, lba, count, buffer, false);
}

static int usb_block_write(void *ctx, uint64_t lba, uint32_t count, const void *buffer) {
    return usb_disk_rw(ctx, lba, count, (uint8_t *)buffer, true);
}

static bool usb_storage_add(usb_device_t *dev) {
    uint8_t test[6] = {0};
    uint8_t sense[6] = {0x03, 0, 0, 0, 18, 0};
    bool ready = false;

    for (int i = 0; i < 50 && !ready; i++) {
        ready = scsi_command(dev, test, 6, 0, false) == 0;

        if (!ready) {
            scsi_command(dev, sense, 6, 18, true);
            delay_ms(100);
        }
    }

    uint8_t capacity[10] = {0x25};

    if (!ready || scsi_command(dev, capacity, 10, 8, true) != 0) {
        return false;
    }

    uint8_t *d = dev->hc->data;
    uint32_t last = ((uint32_t)d[0] << 24) | (d[1] << 16) | (d[2] << 8) | d[3];
    uint32_t size = ((uint32_t)d[4] << 24) | (d[5] << 16) | (d[6] << 8) | d[7];

    if (size != 512 || last == 0xFFFFFFFF) {
        return false;
    }

    snprintf(dev->name, sizeof(dev->name), "usb%u", disk_count);

    dev->block.name = dev->name;
    dev->block.sector_size = 512;
    dev->block.sector_count = (uint64_t)last + 1;
    dev->block.type = BLOCK_DEVICE_USB;
    dev->block.read = usb_block_read;
    dev->block.write = usb_block_write;
    dev->block.ctx = dev;

    if (block_device_register(&dev->block) != 0) {
        return false;
    }

    disk_count++;
    log_kernel("USB: Registered %s\n", dev->name);

    return true;
}

static void usb_enumerate(ehci_t *hc);

static void usb_hub(usb_device_t *hub) {
    uint8_t desc[8] = {0};

    if (usb_control(hub, 0xA0, 6, 0x2900, 0, desc, 8) != 0) {
        return;
    }

    uint8_t ports = desc[2];

    for (uint8_t port = 1; port <= ports; port++) {
        usb_control(hub, 0x23, 3, 8, port, 0, 0);
    }

    delay_ms(desc[5] * 2 + 100);

    for (uint8_t port = 1; port <= ports; port++) {
        uint8_t status[4] = {0};

        if (usb_control(hub, 0xA3, 0, 0, port, status, 4) != 0 || !(status[0] & 1)) {
            continue;
        }

        usb_control(hub, 0x23, 3, 4, port, 0, 0);
        delay_ms(60);
        usb_control(hub, 0xA3, 0, 0, port, status, 4);
        usb_control(hub, 0x23, 1, 20, port, 0, 0);
        delay_ms(20);

        if (!(status[1] & 0x04)) {
            log_kernel("USB: Hub port %u is not high speed, skipped\n", port);
            continue;
        }

        usb_enumerate(hub->hc);
    }
}

static void usb_enumerate(ehci_t *hc) {
    if (hc->next_address > 127) {
        return;
    }

    usb_device_t *dev = kcalloc(1, sizeof(*dev));
    uint8_t *config = kcalloc(1, 4096);

    if (!dev || !config) {
        goto drop;
    }

    dev->hc = hc;
    dev->mps0 = 64;

    uint8_t desc[18] = {0};

    if (usb_control(dev, 0x80, 6, 0x0100, 0, desc, 8) != 0 ||
        usb_control(dev, 0x00, 5, hc->next_address, 0, 0, 0) != 0) {     // SET_ADDRESS
        goto drop;
    }

    dev->address = hc->next_address++;
    delay_ms(10);

    if (usb_control(dev, 0x80, 6, 0x0100, 0, desc, 18) != 0 ||
        usb_control(dev, 0x80, 6, 0x0200, 0, config, 9) != 0) {
        goto drop;
    }

    uint16_t total = config[2] | (config[3] << 8);

    if (total < 9 || total > 4096 ||
        usb_control(dev, 0x80, 6, 0x0200, 0, config, total) != 0 || usb_control(dev, 0x00, 9, config[5], 0, 0, 0) != 0) {
        goto drop;
    }

    if (desc[4] == 9) {
        usb_hub(dev);
        kfree(config);
        return;
    }

    bool storage = false;

    for (uint16_t i = 0; i + 2 <= total && config[i] >= 2; i += config[i]) {
        if (config[i + 1] == 4 && i + 9 <= total) {
            storage = config[i + 5] == 8 && config[i + 6] == 6 && config[i + 7] == 0x50;

            if (storage) {
                dev->interface = config[i + 2];
            }
        } else if (storage && config[i + 1] == 5 && i + 7 <= total && (config[i + 3] & 3) == 2) {
            uint16_t mps = (config[i + 4] | (config[i + 5] << 8)) & 0x7FF;

            if (config[i + 2] & 0x80) {
                dev->ep_in = config[i + 2] & 0x0F;
                dev->mps_in = mps;
            } else {
                dev->ep_out = config[i + 2] & 0x0F;
                dev->mps_out = mps;
            }
        }
    }

    if (dev->ep_in && dev->ep_out && usb_storage_add(dev)) {
        kfree(config);
        return;
    }

drop:
    kfree(config);
    kfree(dev);
}

static void ehci_port(ehci_t *hc, uint32_t port) {
    uint32_t reg = PORTSC + port * 4;

    op_write(hc, reg, (op_read(hc, reg) & ~PORT_W1C) | PORT_POWER);
    delay_ms(100);

    uint32_t status = op_read(hc, reg);

    if (!(status & PORT_CONNECT)) {
        return;
    }

    if (((status >> 10) & 3) == 1) {                    // Low Speed
        op_write(hc, reg, (status & ~PORT_W1C) | PORT_OWNER);
        return;
    }

    op_write(hc, reg, (status & ~(PORT_W1C | PORT_ENABLED)) | PORT_RESET);
    delay_ms(50);
    op_write(hc, reg, op_read(hc, reg) & ~(PORT_W1C | PORT_RESET));

    if (!op_wait(hc, reg, PORT_RESET, 0)) {
        return;
    }

    delay_ms(10);
    status = op_read(hc, reg);

    if (!(status & PORT_ENABLED)) {                     // Full Speed
        op_write(hc, reg, (status & ~PORT_W1C) | PORT_OWNER);
        return;
    }

    usb_enumerate(hc);
}

int usb_storage_attach(ehci_controller_t *ctrl) {
    ehci_t *hc = kcalloc(1, sizeof(*hc));
    uint64_t page = pmm_alloc_page();

    if (!hc || !page) {
        return -1;
    }

    hc->ctrl = ctrl;
    hc->op = (volatile uint8_t *)ctrl->op_regs;
    hc->next_address = 1;
    hc->data_phys = pmm_alloc_page();
    hc->cmd_phys = pmm_alloc_page();

    if (!hc->data_phys || !hc->cmd_phys) {
        return -1;
    }

    hc->data = phys_to_virt(hc->data_phys);
    hc->cmd = phys_to_virt(hc->cmd_phys);

    uint8_t *virt = phys_to_virt(page);
    memset(virt, 0, 4096);

    hc->head_phys = page;
    hc->qh_phys = page + 256;
    hc->td_phys = page + 512;
    hc->head = (volatile qh_t *)virt;
    hc->qh = (volatile qh_t *)(virt + 256);
    hc->td = (volatile qtd_t *)(virt + 512);

    hc->head->link = (uint32_t)hc->qh_phys | LINK_QH;
    hc->head->ep_char = (1U << 15) | (2U << 12);
    hc->head->overlay.next = LINK_END;
    hc->head->overlay.alt = LINK_END;
    hc->head->overlay.token = TD_HALTED;
    hc->qh->link = (uint32_t)hc->head_phys | LINK_QH;
    hc->qh->overlay.next = LINK_END;
    hc->qh->overlay.alt = LINK_END;

    if (ctrl->cap_regs[2] & 1) {
        op_write(hc, CTRLDSSEG, 0);
    }

    op_write(hc, ASYNCLIST, (uint32_t)hc->head_phys);
    op_write(hc, USBINTR, ctrl->polling_fallback ? 0 : 7);
    op_write(hc, USBCMD, op_read(hc, USBCMD) | CMD_RUN);

    if (!op_wait(hc, USBSTS, STS_HALTED, 0)) {
        return -1;
    }

    delay_ms(100);

    for (uint32_t port = 0; port < ctrl->port_count; port++) {
        ehci_port(hc, port);
    }

    return 0;
}