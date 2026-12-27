#include <stdint.h>
#include <string.h>
#include <pci.h>
#include <ehci.h>
#include <kprint.h>
#include <heap.h>
#include <paging.h>
#include <hhdm.h>

ehci_controller_t *ehci_controllers = NULL;
uint32_t ehci_controller_count = 0;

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

        log_kernel("EHCI: Version: %04x Ports: %u Caplength: %u\n", hc_version, controller->port_count, cap_length);

        if (!ehci_controllers) {
            ehci_controllers = controller;
        } else {
            tail->next = controller;
        }

        tail = controller;
        ehci_controller_count++;

        log_kernel("EHCI: Controller initialized at %02x:%02x.%u MMIO=%llx IRQ=%u\n", pci->bus, pci->slot, pci->func, controller->mmio_base, controller->irq_line);
    }

    if (!ehci_controller_count) {
        log_error("EHCI: No controller could be initialized!\n");
        return 1;
    }

    return 0;
}