#include <stdint.h>
#include <ports.h>
#include <kprint.h>

void ata_primary_irq_handler(void) {
    // while (1) {}
    inb(0x1F7);

    outb(0xA0, 0x20);
    outb(0x20, 0x20);
}