#ifndef ISR_H
#define ISR_H

#include <stdint.h>

typedef struct {
    uint64_t ds;
    uint64_t rdi, rsi, rbp, rsp, rbx, rdx, rcx, rax;
    uint64_t int_no, err_code;
    uint64_t rip, cs, rflags, useresp, ss;
} registers_t;

struct isr_frame {
    uint64_t regs[15];

    uint64_t vector;
    uint64_t error_code;

    uint64_t rip;
    uint64_t cs;
    uint64_t rflags;

    uint64_t rsp;
    uint64_t ss;
};

struct raw_isr_frame {
    uint64_t regs[15];

    uint64_t vector;
    uint64_t error_code;

    uint64_t rip;
    uint64_t cs;
    uint64_t rflags;

    uint64_t rsp;
    uint64_t ss;
};

typedef void (*isr_handler_t)(void);
typedef void (*irq_shared_handler_t)(uint8_t irq, void *context);

typedef struct irq_shared_entry {
    irq_shared_handler_t handler;
    void *context;
    struct irq_shared_entry *next;
} irq_shared_entry_t;

int register_irq_shared_handler(uint8_t irq, irq_shared_handler_t handler, void *context);
int pic_unmask_irq(uint8_t irq);

void isr_install();
void enable_interrupts();
void register_interrupt_handler(uint8_t n, isr_handler_t handler);
void isr_common_handler(uint64_t vector, uint64_t error_code, void* frame_ptr);

extern void irq0_handler(void);
extern void irq1_handler(void);
extern void ata_primary_irq_handler(uint8_t irq, void *context);
extern void ata_secondary_irq_handler(uint8_t irq, void *context);

#endif