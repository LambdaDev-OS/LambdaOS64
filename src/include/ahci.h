#pragma once

#include <stddef.h>
#include <stdint.h>
#include <vfs.h>

#define HBA_PORT_CMD_ST   (1U << 0)
#define HBA_PORT_CMD_FRE  (1U << 4)
#define HBA_PORT_CMD_FR   (1U << 14)
#define HBA_PORT_CMD_CR   (1U << 15)
#define HBA_PxIS_TFES    (1U << 30)
#define ATA_CMD_READ_DMA_EXT 0x25
#define MBR_SIGNATURE 0xAA55
#define ATA_CMD_WRITE_DMA_EXT 0x35

#define PAGE_PWT (1ULL << 3)
#define PAGE_PCD (1ULL << 4)
#define AHCI_CLB_PHYS 0x00800000ULL
#define AHCI_FB_PHYS  0x00801000ULL
#define AHCI_CT_PHYS  0x00802000ULL
#define ATA_CMD_IDENTIFY 0xEC

#define HBA_GHC_AE       (1U << 31)
#define HBA_GHC_IE       (1U << 1)

#define HBA_PxIS_DHRS    (1U << 0)
#define HBA_PxIS_PSS     (1U << 1)
#define HBA_PxIS_SSS     (1U << 2)
#define HBA_PxIS_DSS     (1U << 3)
#define HBA_PxIS_UFS     (1U << 4)
#define HBA_PxIS_DPS     (1U << 5)
#define HBA_PxIS_PCS     (1U << 6)
#define HBA_PxIS_DMPS    (1U << 7)
#define HBA_PxIS_TFES    (1U << 30)

#define HBA_PxIS_IPMS   (1U << 23)
#define HBA_PxIS_OFS    (1U << 24)
#define HBA_PxIS_INFS   (1U << 26)
#define HBA_PxIS_IFS    (1U << 27)
#define HBA_PxIS_HBDS   (1U << 28)
#define HBA_PxIS_HBFS   (1U << 29)

#define HBA_PxIE_DEFAULT ( \
    HBA_PxIS_DHRS | \
    HBA_PxIS_DPS  | \
    HBA_PxIS_UFS  | \
    HBA_PxIS_TFES | \
    HBA_PxIS_OFS  | \
    HBA_PxIS_INFS | \
    HBA_PxIS_IFS  | \
    HBA_PxIS_HBDS | \
    HBA_PxIS_HBFS \
)

#define AHCI_PXIS_FATAL_ERRORS ( \
    HBA_PxIS_UFS  | \
    HBA_PxIS_TFES | \
    HBA_PxIS_OFS  | \
    HBA_PxIS_INFS | \
    HBA_PxIS_IFS  | \
    HBA_PxIS_HBDS | \
    HBA_PxIS_HBFS \
)

#define AHCI_FIS_TYPE_REG_H2D 0x27
#define AHCI_FIS_TYPE_REG_D2H 0x34

#define PHYS_PTR(p) ((void *)(HHDM_BASE + (uint64_t)(p)))

typedef struct {
    uint8_t boot;
    uint8_t chs_start[3];
    uint8_t type;
    uint8_t chs_end[3];
    uint32_t lba_start;
    uint32_t sector_count;
} __attribute__((packed)) MBR_PARTITION;

typedef struct {
    uint8_t boot_code[446];
    MBR_PARTITION partitions[4];
    uint16_t signature;
} __attribute__((packed)) MBR;

// AHCI Memory Registers (HBA)
typedef struct {
    uint32_t cap;       // 0x00
    uint32_t ghc;       // 0x04
    uint32_t is;        // 0x08
    uint32_t pi;        // 0x0C
    uint32_t vs;        // 0x10
    uint32_t ccc_ctl;   // 0x14
    uint32_t ccc_pts;   // 0x18
    uint32_t em_loc;    // 0x1C
    uint32_t em_ctl;    // 0x20
    uint32_t cap2;      // 0x24
    uint32_t bohc;      // 0x28
    uint8_t  rsv[0xA0 - 0x2C];
    uint8_t  vendor[0x100 - 0xA0];
} __attribute__((packed)) HBA_MEM_HEAD;

// AHCI Port
typedef struct {
    uint32_t clb;       // 0x00
    uint32_t clbu;      // 0x04
    uint32_t fb;        // 0x08
    uint32_t fbu;       // 0x0C
    uint32_t is;        // 0x10
    uint32_t ie;        // 0x14
    uint32_t cmd;       // 0x18
    uint32_t rsv0;      // 0x1C
    uint32_t tfd;       // 0x20
    uint32_t sig;       // 0x24
    uint32_t ssts;      // 0x28
    uint32_t sctl;      // 0x2C
    uint32_t serr;      // 0x30
    uint32_t sact;      // 0x34
    uint32_t ci;        // 0x38
    uint32_t sntf;      // 0x3C
    uint32_t fbs;       // 0x40
    uint32_t rsv1[11];  // 0x44–0x6F
    uint32_t vendor[4]; // 0x70–0x7F
} __attribute__((packed)) HBA_PORT;

typedef struct {
    HBA_MEM_HEAD head;
    HBA_PORT     ports[32];
} __attribute__((packed)) HBA_MEM;

// Command Header
typedef struct {
    uint16_t flags;
    uint16_t prdtl;
    uint32_t prdbc;
    uint32_t ctba;
    uint32_t ctbau;
    uint32_t rsv1[4];
} __attribute__((packed)) HBA_CMD_HEADER;

// PRDT
typedef struct {
    uint32_t dba;
    uint32_t dbau;
    uint32_t rsv0;
    uint32_t dbc;
} __attribute__((packed)) HBA_PRDT_ENTRY;

// Command Table
typedef struct {
    uint8_t cfis[64];
    uint8_t acmd[16];
    uint8_t rsv[48];
    HBA_PRDT_ENTRY prdt[];
} __attribute__((packed)) HBA_CMD_TBL;

typedef struct {
    uint8_t fis_type;

    uint8_t pmport_c;
    uint8_t command;
    uint8_t featurel;

    uint8_t lba0;
    uint8_t lba1;
    uint8_t lba2;
    uint8_t device;

    uint8_t lba3;
    uint8_t lba4;
    uint8_t lba5;
    uint8_t featureh;

    uint8_t count;
    uint8_t count_high;
    uint8_t icc;
    uint8_t control;

    uint8_t rsv[4];
} __attribute__((packed)) FIS_REG_H2D;

struct pci_ahci_controller;

typedef struct ahci_port_context {
    uint8_t port_num;
    uint32_t index;
    struct ahci_controller *controller;
    uint64_t data_phys;
    volatile uint8_t busy;

    volatile HBA_PORT *regs;

    HBA_CMD_HEADER *cmd_list;
    uint64_t cmd_list_phys;

    void *fis_area;
    uint64_t fis_area_phys;

    HBA_CMD_TBL **cmd_tables;
    uint64_t *cmd_tables_phys;
    uint32_t command_slots;

    volatile uint32_t irq_status;
    volatile uint32_t active_slot;
    volatile int command_completed;
    volatile int command_error;

    struct ahci_port_context *next;
} ahci_port_context_t;

typedef struct ahci_controller {
    struct pci_ahci_controller *pci_device;

    uint64_t abar;
    volatile HBA_MEM *regs;

    uint32_t implemented_ports;
    uint32_t port_count;

    ahci_port_context_t *ports;
    ahci_port_context_t *ports_tail;

    uint8_t irq_line;
    uint8_t irq_pin;

    volatile uint32_t irq_status;

    struct ahci_controller *next;
} ahci_controller_t;

typedef struct {
    uint32_t sector_size;
    uint64_t sector_count;
    uint64_t capacity_bytes;
    bool lba48_supported;
} ahci_device_info_t;

_Static_assert(sizeof(HBA_MEM_HEAD) == 0x100, "HBA_MEM_HEAD size wrong!\n");
_Static_assert(sizeof(HBA_PORT) == 0x80, "HBA_PORT size wrong!\n");
_Static_assert(offsetof(HBA_MEM, ports) == 0x100, "HBA Ports offset wrong!\n");

extern ahci_controller_t *ahci_controllers;
extern uint32_t ahci_controller_count;
extern uint32_t ahci_port_count;

extern int ahci_disk_port;
extern uint32_t ahci_port_count;

int ahci_init(void);
int ahci_read(uint32_t index, uint64_t lba, uint32_t count, void *buffer);
int fat32_check_partition(uint8_t port);
int ahci_find_port(void);
int ahci_write(uint32_t index, uint64_t lba, uint32_t count, const void *buffer);
int ahci_get_device_info(int port, ahci_device_info_t *info);
int ahci_port_is_sata(int port_num);

void ahci_irq_handler(uint8_t irq, void *context);

size_t devsda_write(vfs_node_t *node, const void *buf, size_t len);
size_t devsda_read(vfs_node_t *node, void *buf, size_t len);