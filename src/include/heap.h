#ifndef HEAP_H
#define HEAP_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <paging.h>

#define HEAP_INITIAL_SIZE (16ULL * 1024 * 1024)
#define HEAP_PAGES (HEAP_INITIAL_SIZE / PAGE_SIZE)
#define HEAP_ALIGN 16
#define HEAP_GROW_PAGES 16

#define USER_SPACE_END 0x0000800000000000ULL

typedef struct heap_block {
    size_t size;
    bool free;
    struct heap_block *next;
} heap_block_t;

void heap_init(void);

void *kmalloc(size_t size);
void *kcalloc(size_t count, size_t size);
void *user_heap_sbrk(struct task *task, size_t size);

void kfree(void *ptr);

size_t heap_free(void);
size_t heap_size(void);
size_t heap_used(void);

bool user_heap_create(struct task *task);

#endif