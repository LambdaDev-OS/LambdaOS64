#include <stdint.h>
#include <ehci.h>

void ehci_irq_handler(uint8_t irq, void *context) {
    (void)irq;
    ehci_process_status(context);
}