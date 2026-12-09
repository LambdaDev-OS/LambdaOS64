#include <stdint.h>

__attribute__((section(".user_text"), used, noinline))

void entry_usr(void) {
    for (;;) {
        __asm__ volatile("pause");
    }
}