#include <heap.h>
#include <stddef.h>
#include <stdint.h>
#include <pmm.h>
#include <string.h>
#include <limits.h>
#include <stdbool.h>
#include <task.h>
#include <paging.h>
#include <stack.h>

static void *boot_stack = NULL;
static size_t boot_stack_size = 0;

bool boot_kernel_stack_create(size_t size) {
    if (boot_stack || size == 0) {
        return false;
    }

    if (size > SIZE_MAX - (PAGE_SIZE - 1)) {
        return false;
    }

    size = (size + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);

    boot_stack = kmalloc(size);

    if (!boot_stack) {
        return false;
    }

    memset(boot_stack, 0, size);

    boot_stack_size = size;

    return true;
}

void boot_kernel_stack_destory(void) {
    if (!boot_stack) {
        return;
    }

    kfree(boot_stack);

    boot_stack = NULL;
    boot_stack_size = 0;
}

uint64_t boot_kernel_stack_top(void) {
    if (!boot_stack) {
        return 0;
    }

    return (uint64_t)(uintptr_t)boot_stack + boot_stack_size;
}

bool user_stack_create(struct task *task, uint64_t stack_top, size_t size) {
    if (!task || !task->cr3 || size == 0) {
        return false;
    }

    if (stack_top & (PAGE_SIZE - 1)) {
        return false;
    }

    if (size > SIZE_MAX - (PAGE_SIZE - 1)) {
        return false;
    }

    size = (size + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);

    if (stack_top < size) {
        return false;
    }

    uint64_t stack_base = stack_top - size;
    uint64_t *root = (uint64_t*)phys_to_virt(task->cr3);

    size_t mapped = 0;

    for (; mapped < size / PAGE_SIZE; mapped++) {
        uint64_t virt = stack_base + mapped * PAGE_SIZE;
        uint64_t phys = pmm_alloc_page();

        if (!phys) {
            break;
        }

        memset(phys_to_virt(phys), 0, PAGE_SIZE);

        if (!map_page_in(root, virt, phys, PAGE_PRESENT | PAGE_RW | PAGE_USER)) {
            pmm_free_page(phys);
            break;
        }
    }

    if (mapped != size / PAGE_SIZE) {
        while (mapped > 0) {
            mapped--;

            uint64_t virt = stack_base + mapped * PAGE_SIZE;
            uint64_t phys = virt_to_phys_in(root, virt);

            unmap_page_in(root, virt);

            if (phys) {
                pmm_free_page(phys & ADDR_MASK);
            }
        }

        return false;
    }

    task->user_mem.stack_base = stack_base;
    task->user_mem.stack_top = stack_top;
    task->user_mem.stack_limit = stack_base;
    task->user_mem.stack_mapped_start = stack_base;
    task->user_mem.stack_size = size;

    task->user_rsp = stack_top - sizeof(uint64_t);
    
    uint64_t return_phys = virt_to_phys_in(root, task->user_rsp);

    if (!return_phys) {
        return false;
    }

    *(uint64_t*)phys_to_virt(return_phys) = 0;

    return true;
}