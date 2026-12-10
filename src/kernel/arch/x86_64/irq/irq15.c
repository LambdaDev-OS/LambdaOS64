#include <isr.h>
#include <stdint.h>
#include <ports.h>

void ata_secondary_irq_handler(void) {
    uint8_t status = inb(0x177);
    (void)status;
}