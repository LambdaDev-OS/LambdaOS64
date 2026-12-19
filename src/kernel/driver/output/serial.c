#include <stdint.h>
#include <serial.h>
#include <ports.h>
#include <stdbool.h>

static bool serial_initialized = false;

bool serial_wait(uint8_t mask) {
    for (int i = 0; i < SERIAL_TIMEOUT; i++) {
        if (inb(COM1 + 5) & mask) {
            return true;
        }
    }

    return false;
}

bool serial_is_initialized(void) {
    return serial_initialized;
}

void serial_init(void) {
    if (serial_initialized) {
        return;
    }

    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x80);
    outb(COM1 + 0, 0x01);
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x03);
    outb(COM1 + 2, 0xC7);

    outb(COM1 + 4, 0x1E);
    outb(COM1 + 0, 0xAE);

    bool working = serial_wait(0x01) && inb(COM1 + 0) == 0xAE;

    outb(COM1 + 4, 0x0F);

    serial_initialized = working;
}

void serial_write(char c) {
    if (!serial_initialized) {
        return;
    }

    if (!serial_wait(0x20)) {
        return;
    }

    outb(COM1, (uint8_t)c);
}

void serial_putc(char c) {
    if (!serial_initialized) {
        return;
    }

    if (c == '\n') {
        serial_write('\r');
    }

    serial_write(c);
}

void serial_color(int ansi) {
    if (!serial_initialized) {
        return;
    }

    serial_putc('\033');
    serial_putc('[');

    if (ansi >= 100) {
        serial_putc('0' + ansi / 100);
        ansi %= 100;
    }

    serial_putc('0' + ansi / 10);
    serial_putc('0' + ansi % 10);
    serial_putc('m');
}
