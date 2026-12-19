#include <stdint.h>
#include <stdbool.h>

#define COM1 0x3F8
#define SERIAL_TIMEOUT 100000

bool serial_wait(uint8_t mask);
bool serial_is_initialized(void);

void serial_init(void);
void serial_write(char c);
void serial_putc(char c);
void serial_color(int ansi);