#include <stdint.h>
#include <ahci.h>
#include <isr.h>

void ahci_irq_handler(uint8_t irq, void *context) {
    (void)irq;

    ahci_controller_t *controller = (ahci_controller_t *)context;

    if (!controller || !controller->regs) {
        return;
    }

    volatile HBA_MEM *hba = controller->regs;

    uint32_t controller_status = hba->head.is;

    if (controller_status == 0) {
        return;
    }

    controller->irq_status |= controller_status;

    uint32_t ports = controller_status & controller->implemented_ports;

    for (uint32_t i = 0; i < 32; i++) {
        if (!(ports & (1U << i))) {
            continue;
        }

        volatile HBA_PORT *port = &hba->ports[i];

        uint32_t port_status = port->is;

        if (!port_status) {
            continue;
        }

        port->is = port_status;

        for (ahci_port_context_t *p = controller->ports; p; p = p->next) {

            if (p->port_num != i) {
                continue;
            }

            p->irq_status |= port_status;

            if (port_status & HBA_PxIS_TFES) {
                p->command_error = 1;
            }

            p->command_completed = 1;

            break;
        }
    }

    hba->head.is = controller_status;
}