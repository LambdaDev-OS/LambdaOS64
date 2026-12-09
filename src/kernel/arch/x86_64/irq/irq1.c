#include <keyboard.h>
#include <stdint.h>
#include <ports.h>

void irq1_handler(void) {
    uint8_t sc = inb(0x60);

    last_scancode = sc;

    if (!keyboard_enabled)
        return;

    if (sc == 0xE0) {
        extended = true;
        return;
    }

    if (extended) {
        handle_extended_key(sc);
        extended = false;
        return;
    }

    keyboard_handle_scancode(sc);
}