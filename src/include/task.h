#ifndef TASK_H
#define TASK_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <fd.h>

#define TASK_STACK_SIZE 16384
#define TASK_NAME_MAX 16
#define INITIAL_TASK_CAPACITY 16

extern void task_trampoline(void);

typedef enum {
    TASK_UNUSED,
    TASK_READY,
    TASK_RUNNING,
    TASK_BLOCKED,
    TASK_ZOMBIE
} task_state_t;

typedef enum {
    TASK_KERNEL,
    TASK_USER
} task_type_t;

typedef void (*task_entry_t)(void);

__attribute__((noreturn)) void task_exit(void);

struct user_memory {
    uint64_t heap_start;
    uint64_t heap_break;
    uint64_t heap_limit;
    uint64_t heap_mapped_end;

    uint64_t stack_base;
    uint64_t stack_top;
    uint64_t stack_limit;
    uint64_t stack_mapped_start;

    size_t heap_size;
    size_t stack_size;

    bool initialized;
};

struct task {
    uint64_t id;
    task_state_t state;

    uint64_t rsp;
    uint64_t cr3;
    uint64_t kernel_stack;

    size_t kernel_stack_size;

    task_entry_t entry;

    char name[32];

    uint16_t umask;

    uint64_t parent_id;
    uint64_t tgid;
    uint64_t ngid;
    uint64_t uid;
    uint64_t gid;

    uint64_t voluntary_ctxt_switches;
    uint64_t nonvoluntary_ctxt_swichtes;

    task_type_t type;

    uint64_t user_rip;
    uint64_t user_rsp;

    struct user_memory user_mem;

    struct task *next;

    file_t *fds[FD_MAX];
};

struct context {
    uint64_t rsp;

    uint64_t rbx;
    uint64_t rbp;
    uint64_t r12;
    uint64_t r13;
    uint64_t r14;
    uint64_t r15;
};

bool user_memory_init(void);
bool user_heap_create(struct task *task, size_t size);
bool user_stack_create(struct task *task, uint64_t stack_top, size_t size);

void *user_heap_sbrk(struct task *task, size_t size);

void task_init(struct task *task);

#endif