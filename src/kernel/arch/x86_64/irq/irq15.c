#include <ata.h>
#include <stdint.h>

void ata_secondary_irq_handler(uint8_t irq, void *context) {
    (void)irq;
    ata_channel_irq(context);
}