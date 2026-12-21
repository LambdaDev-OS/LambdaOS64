#ifndef NVME_H
#define NVME_H

#include <stdint.h>
#include <block.h>

#define NVME_REG_CAP        0x0000
#define NVME_REG_CC         0x0014
#define NVME_REG_CSTS       0x001C
#define NVME_REG_AQA        0x0024
#define NVME_REG_ASQ        0x0028
#define NVME_REG_ACQ        0x0030
#define NVME_REG_DBS        0x1000

#define NVME_QUEUE_DEPTH    16
#define NVME_PAGE_SIZE      4096
#define NVME_TIMEOUT        50000000

#define NVME_ADMIN_IDENTIFY   0x06
#define NVME_ADMIN_CREATE_CQ  0x05
#define NVME_ADMIN_CREATE_SQ  0x01

#define NVME_IDENTIFY_NAMESPACE  0x00
#define NVME_IDENTIFY_CONTROLLER 0x01
#define NVME_IDENTIFY_ACTIVE_NS  0x02

#define NVME_IO_READ         0x02

#define NVME_MAX_NAMESPACES  32

typedef struct __attribute__((packed, aligned(64))) {
    uint8_t opcode;
    uint8_t flags;
    uint16_t cid;
    uint32_t nsid;
    uint64_t reserved;
    uint64_t mptr;
    uint64_t prp1;
    uint64_t prp2;
    uint32_t cdw10;
    uint32_t cdw11;
    uint32_t cdw12;
    uint32_t cdw13;
    uint32_t cdw14;
    uint32_t cdw15;
} nvme_command_t;

typedef struct __attribute__((packed)) {
    uint32_t result;
    uint32_t reserved;
    uint16_t sq_head;
    uint16_t sq_id;
    uint16_t cid;
    uint16_t status;
} nvme_completion_t;

typedef struct {
    nvme_command_t *sq;
    nvme_completion_t *cq;

    uint64_t sq_phys;
    uint64_t cq_phys;

    uint16_t sq_tail;
    uint16_t cq_head;
    uint8_t phase;
    uint16_t cid;
    uint16_t qid;

    volatile uint32_t *sq_db;
    volatile uint32_t *cq_db;
} nvme_queue_t;

typedef struct nvme_controller nvme_controller_t;

typedef struct {
    nvme_controller_t *controller;

    uint32_t namespace_id;
    uint64_t sector_count;
    uint32_t sector_size;
} nvme_namespace_t;

struct nvme_controller {
    volatile uint8_t *regs;

    nvme_queue_t admin_queue;
    nvme_queue_t io_queue;

    uint64_t identify_phys;
    uint64_t bounce_phys;

    uint8_t *identify_buffer;
    uint8_t *bounce_buffer;

    nvme_namespace_t namespaces[NVME_MAX_NAMESPACES];
    block_device_t block_devices[NVME_MAX_NAMESPACES];

    char namespace_names[NVME_MAX_NAMESPACES][16];

    uint32_t namespace_count;
};

int nvme_init(void);

#endif