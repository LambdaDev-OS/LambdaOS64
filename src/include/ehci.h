#ifndef EHCI_H
#define EHCI_H

#include <stdint.h>
#include <pci.h>
#include <block.h>

#define USBCMD      0x00
#define USBSTS      0x04
#define USBINTR     0x08
#define CTRLDSSEG   0x10
#define ASYNCLIST   0x18
#define CONFIGFLAG  0x40
#define PORTSC      0x44

#define CMD_RUN     (1U << 0)
#define CMD_RESET   (1U << 1)
#define CMD_ASYNC   (1U << 5)
#define STS_HALTED  (1U << 12)
#define STS_ASYNC   (1U << 15)

#define PORT_CONNECT  (1U << 0)
#define PORT_ENABLED  (1U << 2)
#define PORT_W1C      ((1U << 1) | (1U << 3) | (1U << 5))
#define PORT_RESET    (1U << 8)
#define PORT_POWER    (1U << 12)
#define PORT_OWNER    (1U << 13)

#define LINK_END      1U
#define LINK_QH       2U

#define TD_ACTIVE     (1U << 7)
#define TD_HALTED     (1U << 6)
#define PID_OUT       0U
#define PID_IN        1U
#define PID_SETUP     2U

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

typedef struct __attribute__((packed)) {
    uint32_t next;
    uint32_t alt;
    uint32_t token;
    uint32_t buf[5];
    uint32_t buf_hi[5];
    uint32_t pad[3];
} qtd_t;

typedef struct __attribute__((packed)) {
    uint32_t link;
    uint32_t ep_char;
    uint32_t ep_cap;
    uint32_t current;
    qtd_t overlay;
} qh_t;

typedef struct {
    ehci_controller_t *ctrl;
    volatile uint8_t *op;
    volatile uint8_t busy;
    uint8_t next_address;
    volatile qh_t *head;
    volatile qh_t *qh;
    volatile qtd_t *td;
    uint64_t head_phys, qh_phys, td_phys;
    uint64_t data_phys;
    uint8_t *data;
    uint64_t cmd_phys;
    uint8_t *cmd;
} ehci_t;

typedef struct {
    ehci_t *hc;
    uint8_t address;
    uint16_t mps0;
    uint8_t interface, ep_in, ep_out;
    uint16_t mps_in, mps_out;
    uint32_t toggle_in, toggle_out;
    uint32_t tag;
    block_device_t block;
    char name[16];
} usb_device_t;

extern ehci_controller_t *ehci_controllers;
extern uint32_t ehci_controller_count;

int ehci_init(void);
int usb_storage_attach(ehci_controller_t *controller);

void ehci_irq_handler(uint8_t irq, void *context);
void ehci_process_status(ehci_controller_t *controller);
void ehci_poll_controllers(void);
void ehci_check_ports(ehci_controller_t *controller);

#endif