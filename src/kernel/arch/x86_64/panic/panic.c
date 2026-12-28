#include <vga.h>
#include <colors.h>
#include <panic.h>
#include <isr.h>
#include <kprint.h>
#include <tty.h>

#define REG_R15 0
#define REG_R14 1
#define REG_R13 2
#define REG_R12 3
#define REG_R11 4
#define REG_R10 5
#define REG_R9  6
#define REG_R8  7
#define REG_RDI 8
#define REG_RSI 9
#define REG_RBP 10
#define REG_RBX 11
#define REG_RDX 12
#define REG_RCX 13
#define REG_RAX 14 

static inline uint64_t read_cr2(void) {
    uint64_t value;
    __asm__ volatile("mov %%cr2, %0" : "=r"(value));
    return value;
}

static void print_address(const char* name, uint64_t addr) {
    uint32_t high = (uint32_t)(addr >> 32);
    uint32_t low  = (uint32_t)addr;

    kprintf(WHITE "<" YELLOW " INFO " WHITE "> " "%s: %x%x\n", name, high, low);
}

__attribute__((noreturn))
void panic_ex(const char* msg, uint64_t vector, uint64_t error_code, struct isr_frame* f) {
    tty_switch(0);

    kclear_screen();
    log_error("KERNEL PANIC!\n\n");

    print_address("INT", (unsigned)vector);
    print_address("EC", (unsigned)error_code);
    print_address("CS", f->cs);
    print_address("RFLAGS", f->rflags);

    print_address("RIP", f->rip);
    print_address("CR2", read_cr2());

    print_address("R15", f->regs[0]);
    print_address("R14", f->regs[1]);
    print_address("R13", f->regs[2]);
    print_address("R12", f->regs[3]);
    print_address("R11", f->regs[4]);
    print_address("R10", f->regs[5]);
    print_address("R9",  f->regs[6]);
    print_address("R8",  f->regs[7]);
    print_address("RDI", f->regs[8]);
    print_address("RSI", f->regs[9]);
    print_address("RBP", f->regs[10]);
    print_address("RBX", f->regs[11]);
    print_address("RDX", f->regs[12]);
    print_address("RCX", f->regs[13]);
    print_address("RAX", f->regs[14]);
    
    kprintf("\n");

    log_error("%s\n", msg);
    kprintf("\nSystem halted!");

    for (;;) {
        __asm__("hlt");
    }
}

void panic(const char* msg) {
    kclear_screen();

    log_error("KERNEL PANIC!\n\n");
    log_error("%s\n", msg);
    kprintf("\nSystem halted!");

    for (;;) {
        __asm__("hlt");
    }
}