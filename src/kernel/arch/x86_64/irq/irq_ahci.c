#include <stdint.h>
#include <ahci.h>

#define AHCI_PXIS_FATAL_ERRORS ( \
    HBA_PxIS_UFS | \
    HBA_PxIS_TFES | \
    (1U << 24) | /* HBDS */ \
    (1U << 26) | /* IFS  */ \
    (1U << 27) | /* INFS */ \
    (1U << 28) | /* OFS  */ \
    (1U << 29)  /* IPMS */ \
)

void ahci_irq_handler(uint8_t irq, void *context) {
    (void)irq;

    ahci_controller_t *controller = context;

    if (!controller || !controller->regs) {
        return;
    }

    volatile HBA_MEM *hba = controller->regs;
    uint32_t controller_status = hba->head.is;

    if (!controller_status) {
        return;
    }

    controller->irq_status |= controller_status;

    uint32_t ports = controller_status & controller->implemented_ports;

    for (uint32_t i = 0; i < 32; i++) {
        if (!(ports & (1U << i))) {
            continue;
        }

        volatile HBA_PORT *port = &hba->ports[i];
        uint32_t status = port->is;

        if (!status) {
            continue;
        }

        port->is = status;

        for (ahci_port_context_t *p = controller->ports; p; p = p->next) {
            if (p->port_num != i) {
                continue;
            }

            p->irq_status |= status;

            uint32_t active = p->active_slot;

            if (active) {
                if (status & AHCI_PXIS_FATAL_ERRORS) {
                    __atomic_store_n(&p->command_error, 1, __ATOMIC_RELEASE);
                } else if (status & (HBA_PxIS_DHRS | HBA_PxIS_DPS)) {
                    if (!(port->ci & active)) {
                        __atomic_store_n(&p->command_completed, 1, __ATOMIC_RELEASE);
                    }
                }
            }

            break;
        }
    }

    hba->head.is = controller_status;
}