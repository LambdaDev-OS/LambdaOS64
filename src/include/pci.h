#ifndef PCI_H
#define PCI_H

#include <stdint.h>

uint8_t  pci_read_byte (uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset);
uint16_t pci_read_word (uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset);
uint32_t pci_read_dword(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset);

void pci_write_dword(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, uint32_t value);
void pci_write_word(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, uint16_t value);

void pci_enable_msi(uint8_t bus, uint8_t slot, uint8_t func, uint8_t vector);

uint8_t pci_header_type();
void pci_scan(void);
void pci_scan_bus(uint8_t bus);
void pci_scan_slot(uint8_t bus, uint8_t slot);
void pci_scan_function(uint8_t bus, uint8_t slot, uint8_t func);
uint64_t pci_get_bar5(uint8_t bus, uint8_t slot, uint8_t func);
uint64_t pci_get_bar0(uint8_t bus, uint8_t slot, uint8_t func);
void pci_enable_mmio_busmaster(uint8_t bus, uint8_t slot, uint8_t func);

extern int pci_ahci_found;
extern uint8_t pci_ahci_bus;
extern uint8_t pci_ahci_slot;
extern uint8_t pci_ahci_func;

extern int pci_nvme_found;
extern uint8_t pci_nvme_bus;
extern uint8_t pci_nvme_slot;
extern uint8_t pci_nvme_func;

extern int pci_ide_found;
extern uint8_t pci_ide_bus;
extern uint8_t pci_ide_slot;
extern uint8_t pci_ide_func;

extern int pci_network_found;
extern uint8_t pci_network_bus;
extern uint8_t pci_network_slot;
extern uint8_t pci_network_func;

extern uint16_t pci_network_vendor;
extern uint16_t pci_network_device;
extern uint8_t pci_network_subclass;

extern int pci_xhci_found;
extern uint8_t pci_xhci_bus;
extern uint8_t pci_xhci_slot;
extern uint8_t pci_xhci_func;

#endif
