#include <stdint.h>
#include <ehci.h>

void ehci_irq_handler(uint8_t irq, void *context) {
    (void)irq;

    ehci_controller_t *controller = context;

    if (!controller || !controller->op_regs) {
        return;
    }

    volatile uint32_t *op = controller->op_regs;

    uint32_t status = op[1];
    uint32_t enabled = op[2];

    uint32_t pending = status & enabled & 0x3F;

    if (!pending) {
        return;
    }

    op[1] = pending;
}