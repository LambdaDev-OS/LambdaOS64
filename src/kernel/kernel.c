#include <stdint.h>
#include <stdbool.h>
#include <vfs.h>
#include <heap.h>
#include <kprint.h>
#include <gdt.h>
#include <idt.h>
#include <isr.h>
#include <tsc.h>
#include <pit.h>
#include <storage.h>
#include <mem.h>
#include <pmm.h>
#include <bootinfo.h>
#include <serial.h>
#include <scheduler.h>

vfs_node_t *vfs_cwd;

uint16_t mem_count;

uint64_t mem_size;
uint64_t mb;

void init() {
    // HEAP
    heap_init();
    log_kernel("Heap Initialized!\n");

    // GDT
    gdt_init();
    log_kernel("GDT Initialized!\n");

    // IDT
    idt_init();
    isr_install();
    log_kernel("IDT Initialized!\n");

    // TSC
    calibrate_tsc();
    log_kernel("TSC Calibrated!\n");

    // PIT
    pit_init(100);
    log_kernel("PIT Initialized!\n");

    // Boot device check
    storage_init();

    // VFS Root
    vfs_init();

    enable_interrupts();
    log_kernel("Enabled interrupts!\n");

    // vfs_cwd = vfs_root;
}

void kernel (void) {
    mem_size = get_ram_size();
    mb = mem_size / (1024 * 1024);

    // PMM
    pmm_init(get_ram_size());

    paging_init();
    boot_info_relocate();
    check_video_mode();

    init();

    scheduler_start();

    while (1) {
        // keyboard_poll();
    }
}
