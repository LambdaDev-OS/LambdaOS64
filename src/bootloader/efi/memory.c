#include <efiboot.h>

void efi_zero_memory(void *ptr, UINT64 size) {
    UINT8 *p = (UINT8 *)ptr;

    while (size && ((UINTN)p & 7)) {
        *p++ = 0;
        size--;
    }

    UINT64 qwords = size / 8;
    UINT64 rest = size % 8;

    void *dst = p;

    __asm__ volatile("rep stosq" : "+D"(dst), "+c"(qwords) : "a"((UINT64)0) : "memory");

    p = (UINT8 *)dst;

    for (UINT64 i = 0; i < rest; i++) {
        p[i] = 0;
    }
}


UINT64 align_down(UINT64 value, UINT64 alignment) {
    return value & ~(alignment - 1);
}


UINT64 align_up(UINT64 value, UINT64 alignment) {
    return (value + alignment - 1) & ~(alignment - 1);
}