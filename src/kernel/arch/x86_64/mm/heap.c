#include <paging.h>
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <string.h>
#include <heap.h>
#include <pmm.h>
#include <kprint.h>
#include <panic.h>
#include <hhdm.h>
#include <task.h>

static heap_block_t *heap_head;
static heap_block_t *first_block = NULL;

static size_t heap_capacity = 0;
static size_t used_bytes = 0;

static uint8_t *heap_base = NULL;

static uint64_t heap_phys = 0;

static size_t align_up(size_t n) {
    return (n + HEAP_ALIGN - 1) & ~(size_t)(HEAP_ALIGN - 1);
}

size_t heap_used(void) {
    return used_bytes;
}

size_t heap_free(void) {
    if (heap_capacity < used_bytes) {
        return 0;
    }

    return heap_capacity - used_bytes;
}

size_t heap_size(void) {
    return heap_capacity;
}

bool heap_expand(size_t minimum_size) {
    if (minimum_size > SIZE_MAX - sizeof(heap_block_t)) {
        return false;
    }

    size_t required = minimum_size + sizeof(heap_block_t);

    if (required > SIZE_MAX - (PAGE_SIZE - 1)) {
        return false;
    }

    size_t pages = (required + PAGE_SIZE - 1) / PAGE_SIZE;

    if (pages < HEAP_GROW_PAGES) {
        pages = HEAP_GROW_PAGES;
    }

    uint64_t phys = pmm_alloc_pages(pages);

    if (!phys) {
        return false;
    }

    size_t grow_size = pages * PAGE_SIZE;

    uint8_t *new_memory = (uint8_t*)(HHDM_BASE + phys);

    memset(new_memory, 0, grow_size);

    heap_block_t *new_block = (heap_block_t*)new_memory;

    new_block->size = grow_size - sizeof(heap_block_t);
    new_block->free = true;
    new_block->next = NULL;

    if (!heap_head) {
        return false;
    }

    heap_block_t *last = heap_head;

    while (last->next) {
        last = last->next;
    }

    last->next = new_block;

    heap_capacity += grow_size;

    return true;
}

void heap_init(void) {
    heap_phys = pmm_alloc_pages(HEAP_PAGES);

    if (!heap_phys) {
        panic("HEAP: Allocation failed!\n");
        return;
    }

    uint64_t virt = HHDM_BASE + heap_phys;

    heap_base = (uint8_t *)virt;

    memset(heap_base, 0, HEAP_INITIAL_SIZE);

    heap_capacity = HEAP_INITIAL_SIZE;

    first_block = (heap_block_t *)heap_base;
    first_block->size = heap_capacity - sizeof(heap_block_t);
    first_block->free = true;
    first_block->next = NULL;

    heap_head = first_block;

    used_bytes = 0;
}

void kfree(void *ptr) {
    if (ptr == NULL || heap_head == NULL) {
        return;
    }

    heap_block_t *b = heap_head;

    while (b != NULL && (void *)(b + 1) != ptr)
        b = b->next;

    if (b == NULL || b->free) {
        return;
    }

    b->free = true;
    used_bytes -= b->size;

    for (b = heap_head; b != NULL && b->next != NULL; ) {
        if (b->free && b->next->free) {
            b->size += sizeof(heap_block_t) + b->next->size;
            b->next = b->next->next;
        } else {
            b = b->next;
        }
    }
}

void *kmalloc(size_t size) {
    if (size == 0 || heap_head == NULL) {
        return NULL;
    }

    size = align_up(size);

    for (heap_block_t *b = heap_head; b != NULL; b = b->next) {
        if (!b->free || b->size < size) {
            continue;
        }

        if (b->size >= size + sizeof(heap_block_t) + HEAP_ALIGN) {
            heap_block_t *rest =
                (heap_block_t *)((uint8_t *)(b + 1) + size);

            rest->size = b->size - size - sizeof(heap_block_t);
            rest->free = true;
            rest->next = b->next;

            b->next = rest;
            b->size = size;
        }

        b->free = false;
        used_bytes += b->size;
        return (void *)(b + 1);
    }

    if (!heap_expand(size)) {
        return NULL;
    }

    return kmalloc(size);
}

void *kcalloc(size_t count, size_t size) {
    if (size != 0 && count > SIZE_MAX / size) {
        return NULL;
    }

    size_t total = count * size;
    void *ptr = kmalloc(total);

    if (ptr != NULL) {
        memset(ptr, 0, total);
    }

    return ptr;
}

bool user_heap_create(struct task *task) {
    if (!task || !task->cr3 || !task->user_mem.stack_top) {
        return false;
    }

    uint64_t start = task->user_mem.stack_top + PAGE_SIZE;

    task->user_mem.heap_start = start;
    task->user_mem.heap_break = start;
    task->user_mem.heap_mapped_end = start;
    task->user_mem.heap_limit = USER_SPACE_END;
    task->user_mem.heap_size = 0;

    return true;
}

void *user_heap_sbrk(struct task *task, size_t size) {
    if (!task || !task->cr3 || size > task->user_mem.heap_limit - task->user_mem.heap_break) {
        return NULL;
    }

    uint64_t *root = (uint64_t *)phys_to_virt(task->cr3);
    uint64_t old_break = task->user_mem.heap_break;
    uint64_t new_break = old_break + size;

    while (task->user_mem.heap_mapped_end < new_break) {
        uint64_t phys = pmm_alloc_page();

        if (!phys) {
            return NULL;
        }

        memset(phys_to_virt(phys), 0, PAGE_SIZE);

        if (!map_page_in(root, task->user_mem.heap_mapped_end, phys, PAGE_PRESENT | PAGE_RW | PAGE_USER)) {
            pmm_free_page(phys);
            return NULL;
        }

        task->user_mem.heap_mapped_end += PAGE_SIZE;
    }

    task->user_mem.heap_break = new_break;
    task->user_mem.heap_size = new_break - task->user_mem.heap_start;

    return (void*)old_break;
}