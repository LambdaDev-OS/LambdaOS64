#include <stdint.h>
#include <string.h>
#include <pci.h>
#include <ehci.h>
#include <kprint.h>
#include <heap.h>
#include <paging.h>
#include <hhdm.h>
#include <isr.h>
#include <stdbool.h>
#include <tsc.h>

ehci_controller_t *ehci_controllers = NULL;
uint32_t ehci_controller_count = 0;

void ehci_process_status(ehci_controller_t *controller) {
    if (!controller || !controller->op_regs) {
        return;
    }

    volatile uint32_t *op = controller->op_regs;
    uint32_t pending = op[1] & 0x3F;

    if (!pending) {
        return;
    }

    op[1] = pending;

    __atomic_fetch_or(&controller->pending_events, pending, __ATOMIC_RELEASE);

    if (pending & (1u << 2)) {
        __atomic_store_n(&controller->port_changes, 1, __ATOMIC_RELEASE);
    }
}

void ehci_check_ports(ehci_controller_t *controller) {
    if (!controller || !controller->port_regs) {
        return;
    }

    for (uint32_t i = 0; i < controller->port_count; i++) {
        uint32_t status = controller->port_regs[i];

        if (status & (1u << 1)) {
            log_kernel("EHCI: Device connected on port %u\n", i + 1);
        }
    }
}

static int ehci_wait_event(ehci_controller_t *controller, volatile uint32_t *event_flag) {
    if (!controller || !event_flag) {
        return -1;
    }

    uint64_t flags;
    asm volatile("pushfq; popq %0" : "=r"(flags));

    if (!(flags & (1ULL << 9))) {
        return -1;
    }

    bool irq_available = controller->irq_line >= 3 && controller->irq_line <= 15 && !controller->polling_fallback;

    uint64_t start = rdtsc();

    for (;;) {
        asm volatile("cli" ::: "memory");

        ehci_process_status(controller);

        if (__atomic_load_n(event_flag, __ATOMIC_ACQUIRE)) {
            break;
        }

        if (tsc_timeout(10000, start)) {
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

    int result = __atomic_load_n(event_flag, __ATOMIC_ACQUIRE) ? 0 : -1;

    asm volatile("sti" ::: "memory");

    return result;
}

void ehci_poll_controllers(void) {
    for (ehci_controller_t *controller = ehci_controllers; controller; controller = controller->next) {

        if (controller->polling_fallback) {
            ehci_process_status(controller);
        }
    }
}

static int ehci_handoff(ehci_controller_t *controller) {
    uint32_t hccparams = controller->cap_regs[2];
    uint8_t eecp = (hccparams >> 8) & 0xFF;

    if (eecp < 0x40 || eecp > 0xFC || (eecp & 3)) {
        return 0;
    }

    for (uint32_t i = 0; i < 48 && eecp; i++) {
        uint32_t cap = pci_read_dword(controller->pci_device->bus, controller->pci_device->slot, controller->pci_device->func, eecp);
        uint8_t id = cap & 0xFF;
        uint8_t next = (cap >> 8) & 0xFF;

        if (id == 1) {
            pci_write_dword(controller->pci_device->bus, controller->pci_device->slot, controller->pci_device->func, eecp, 1u << 24);

            for (volatile uint32_t wait = 0; wait < 1000000; wait++) {
                cap = pci_read_dword(controller->pci_device->bus, controller->pci_device->slot, controller->pci_device->func, eecp);

                if (!(cap & (1u << 16))) {
                    return 0;
                }
            }

            return -1;
        }

        if (!next) {
            break;
        }

        eecp = next;
    }

    pci_write_dword(controller->pci_device->bus, controller->pci_device->slot, controller->pci_device->func, eecp + 4, 0);
    return 0;
}

static int ehci_reset(ehci_controller_t *controller) {
    volatile uint32_t *op = controller->op_regs;

    op[3] = 0;

    op[0] &= ~1u;

    uint32_t timeout = 1000000;

    while ((op[1] & (1u << 12)) && timeout--) {
        __asm__ volatile("pause");
    }

    if (!timeout) {
        log_error("EHCI: Controller stop timeout!\n");
        return -1;
    }

    op[0] |= (1u << 1);

    timeout = 1000000;

    while ((op[0] & (1u << 1)) && timeout--) {
        __asm__ volatile("pause");
    }

    if (!timeout) {
        log_error("EHCI: Controller reset timeout!\n");
        return -1;
    }

    return 0;
}


int ehci_init(void) {
    ehci_controllers = NULL;
    ehci_controller_count = 0;

    if (!pci_ehci_controllers) {
        log_kernel("EHCI: No USB 2.0 controllers found!\n");
        return 1;
    }

    ehci_controller_t *tail = NULL;

    for (pci_ehci_controller_t *pci = pci_ehci_controllers; pci; pci = pci->next) {

        ehci_controller_t *controller = kmalloc(sizeof(ehci_controller_t));

        if (!controller) {
            log_error("EHCI: Controller allocation failed!\n");
            continue;
        }

        memset(controller, 0, sizeof(*controller));

        controller->pci_device = pci;
        controller->irq_line = pci_read_byte(pci->bus, pci->slot, pci->func, 0x3C);
        controller->irq_pin = pci_read_byte(pci->bus, pci->slot, pci->func, 0x3D);
        controller->mmio_base = pci_get_bar0(pci->bus, pci->slot, pci->func);

        if (!controller->mmio_base) {
            log_error("EHCI: Invalid BAR0!\n");
            kfree(controller);
            continue;
        }

        pci_enable_mmio_busmaster(pci->bus, pci->slot, pci->func);

        for (uint64_t off = 0; off < 0x1000; off += 0x1000) {
            uint64_t virt = HHDM_BASE + controller->mmio_base + off;
            uint64_t phys = controller->mmio_base + off;

            if (virt_to_phys(virt) == phys) {
                continue;
            }

            if (!map_page(virt, phys, PAGE_RW | PAGE_PCD | PAGE_PWT)) {

                log_error("EHCI: MMIO mapping failed!\n");
                kfree(controller);
                controller = NULL;
                break;
            }
        }

        if (!controller) {
            continue;
        }

        controller->cap_regs = (volatile uint32_t*)(HHDM_BASE + controller->mmio_base);

        uint8_t cap_length = (uint8_t)(controller->cap_regs[0] & 0xFF);
        uint16_t hc_version = (uint16_t)(controller->cap_regs[0] >> 16);

        controller->port_count = controller->cap_regs[1] & 0x0F;

        if (cap_length < 0x10 || controller->port_count == 0 || controller->port_count > 15) {

            log_error("EHCI: Invalid capability registers!\n");
            kfree(controller);
            continue;
        }

        controller->op_regs = (volatile uint32_t*)((uintptr_t)controller->cap_regs + cap_length);
        controller->port_regs = (uint32_t*)((uintptr_t)controller->op_regs + 0x44);

        log_kernel("EHCI: Version: %04x Ports: %u Caplength: %u\n", hc_version, controller->port_count, cap_length);

        if (ehci_handoff(controller) != 0) {
            log_error("EHCI: BIOS ownership handoff failed!\n");
            kfree(controller);
            continue;
        }

        if (ehci_reset(controller) != 0) {
            log_error("EHCI: Controller reset failed!\n");
            kfree(controller);
            continue;
        }

        controller->polling_fallback = 1;

        if (controller->irq_pin != 0 && controller->irq_line >= 3 && controller->irq_line <= 15) {

            if (register_irq_shared_handler(controller->irq_line, ehci_irq_handler, controller) == 0) {

                pic_unmask_irq(controller->irq_line);
                controller->polling_fallback = 0;

                log_kernel("EHCI: IRQ %u registered!\n", controller->irq_line);

            } else {
                controller->irq_line = 0;

                log_error("EHCI: IRQ registration failed, using polling fallback!\n");
            }

        } else {
            controller->irq_line = 0;

            log_error("EHCI: No usable PCI INTx IRQ, using polling fallback!\n");
        }

        controller->op_regs[1] = 0x3F;
        controller->op_regs[2] = controller->polling_fallback ? 0 : (1u << 2);
        controller->op_regs[16] = 1;
        controller->op_regs[0] |= 1u;

        if (!ehci_controllers) {
            ehci_controllers = controller;
        } else {
            tail->next = controller;
        }

        tail = controller;
        ehci_controller_count++;

        if (usb_storage_attach(controller) != 0) {
            log_error("EHCI: USB setup failed!\n");
        }

        log_kernel("EHCI: Controller initialized at %02x:%02x.%u " "MMIO: %llx IRQ: %u\n", pci->bus, pci->slot, pci->func, controller->mmio_base, controller->irq_line);
    }

    if (!ehci_controller_count) {
        log_error("EHCI: No controller could be initialized!\n");
        return 1;
    }

    log_kernel("EHCI: Initialized %u controller(s)!\n", ehci_controller_count);

    return 0;
}