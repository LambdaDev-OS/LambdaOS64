#include <stdint.h>
#include <kprint.h>
#include <panic.h>
#include <stdbool.h>

/*
void page_fault_handler(uint64_t error_code) {
    uint64_t fault_address;

    asm volatile("mov %%cr2, %0" : "=r"(fault_address));

    bool present = error_code & (1 << 0);
    bool write = error_code & (1 << 1);
    bool user = error_code & (1 << 2);
    bool reserved = error_code & (1 << 3);
    bool fetch = error_code & (1 << 4);

    log_error()
} */