#include <ata.h>
#include <stdint.h>

void ata_primary_irq_handler(uint8_t irq, void *context) {
    (void)irq;
    ata_channel_irq(context);
}