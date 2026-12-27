#ifndef EHCI_H
#define EHCI_H

#include <stdint.h>
#include <pci.h>

typedef struct ehci_controller {
    pci_ehci_controller_t *pci_device;

    uint64_t mmio_base;

    volatile uint32_t *op_regs;
    volatile uint32_t *cap_regs;

    uint8_t irq_line;
    uint8_t irq_pin;
    uint8_t polling_fallback;

    volatile uint32_t pending_events;
    volatile uint32_t port_changes;
    uint32_t *port_regs;

    uint32_t port_count;

    struct ehci_controller *next;
} ehci_controller_t;

extern ehci_controller_t *ehci_controllers;
extern uint32_t ehci_controller_count;

int ehci_init(void);

void ehci_irq_handler(uint8_t irq, void *context);
void ehci_process_status(ehci_controller_t *controller);
void ehci_poll_controllers(void);
void ehci_check_ports(ehci_controller_t *controller);

#endif