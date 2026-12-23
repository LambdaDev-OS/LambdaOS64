#include <stdint.h>
#include <ports.h>
#include <idt.h>
#include <vga.h>
#include <colors.h>
#include <isr.h>
#include <panic.h>
#include <pit.h>
#include <kprint.h>
#include <task.h>
#include <heap.h>

static isr_handler_t interrupt_handlers[256] = {0};
static irq_shared_entry_t *irq_shared_handlers[16] = {0};

static void ata_primary_shared_irq(uint8_t irq, void *context) {
    (void)irq;
    (void)context;

    ata_primary_irq_handler();
}

static void ata_secondary_shared_irq(uint8_t irq, void *context) {
    (void)irq;
    (void)context;

    ata_secondary_irq_handler();
}

int register_irq_shared_handler(uint8_t irq, irq_shared_handler_t handler, void *context) {
    if (irq >= 16 || !handler) {
        return -1;
    }

    irq_shared_entry_t *entry = kmalloc(sizeof(*entry));

    if (!entry) {
        return -1;
    }

    entry->handler = handler;
    entry->context = context;

    uint64_t flags;

    asm volatile("pushfq; popq %0; cli" : "=r"(flags) :: "memory");

    entry->next = irq_shared_handlers[irq];

    irq_shared_handlers[irq] = entry;

    if (flags & (1ULL << 9)) {
        asm volatile("sti" ::: "memory");
    }

    return 0;
}

void register_interrupt_handler(uint8_t n, isr_handler_t handler) {
    interrupt_handlers[n] = handler;
}

void isr_install(void) {
    uint8_t master = inb(0x21);
    uint8_t slave  = inb(0xA1);

    master &= ~(1 << 0);
    master &= ~(1 << 1);
    master &= ~(1 << 2);
    slave  &= ~(1 << 6);
    slave  &= ~(1 << 7);

    outb(0x21, master);
    outb(0xA1, slave);

    register_interrupt_handler(33, irq1_handler);
    register_interrupt_handler(32, irq0_handler);
    register_interrupt_handler(46, ata_primary_irq_handler);
    register_interrupt_handler(47, ata_secondary_irq_handler);
}

void isr_common_handler(uint64_t vector, uint64_t error_code, void* frame_ptr_raw) {
    struct raw_isr_frame* r = (struct raw_isr_frame*)frame_ptr_raw;

    struct isr_frame f;

    for (int i = 0; i < 15; i++) {
        f.regs[i] = r->regs[i];
    }

    f.error_code = r->error_code;
    f.vector     = r->vector;
    f.rip        = r->rip;
    f.cs         = r->cs;
    f.rflags     = r->rflags;

    f.rsp = 0;
    f.ss  = 0;

    if ((r->cs & 3) == 3) {
        f.rsp = r->rsp;
        f.ss = r->ss;
    }

    if (vector == 0) {
        panic_ex("DIVIDE ERROR", vector, error_code, &f);
    }

    if (vector == 13) {
        panic_ex("GENERAL PROTECTION FAULT", vector, error_code, &f);
    }

    if (vector == 14) {
        if ((r->cs & 3) == 3) {
            log_error("Segfault!\n");
            task_exit();
        }
        panic_ex("PAGE FAULT", vector, error_code, &f);
    }

    if (vector == 6) {
        panic_ex("INVALID OPCODE", vector, error_code, &f);
    }

    if (vector == 8) {
        panic_ex("DOUBLE FAULT", vector, error_code, &f);
    }

    /*
    if (vector >= 0x20 && vector <= 0x2F) {
        uint8_t irq = (uint8_t)(vector - 0x20);

        irq_shared_entry_t *entry = irq_shared_handlers[irq];

        while (entry) {
            entry->handler(irq, entry->context);
            entry = entry->next;
        }

        if (interrupt_handlers[vector]) {
            interrupt_handlers[vector]();
        } else if (!irq_shared_handlers[irq]) {
            panic_ex("UNHANDLED INTERRUPT", vector, error_code, &f);
        }

        if (vector >= 0x28) {
            outb(0xA0, 0x20);
        }

        outb(0x20, 0x20);
        
        return;
    } */

    if (vector >= 0x20 && vector <= 0x2F) {
        if (vector >= 0x28) {
            outb(0xA0, 0x20);
        }

        outb(0x20, 0x20);
    }

    if (interrupt_handlers[vector]) {
        interrupt_handlers[vector]();
    } else {
        panic_ex("UNHANDLED INTERRUPT", vector, error_code, &f);
        return;
    }
}

void enable_interrupts() {
    asm volatile("sti");
}