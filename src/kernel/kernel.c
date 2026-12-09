#include "hhdm.h"
#include <partition.h>
#include <stdint.h>
#include <vga.h>
#include <panic.h>
#include <colors.h>
#include <isr.h>
#include <idt.h>
#include <flush.h>
#include <keyboard.h>
#include <gdt.h>
#include <bios.h>
#include <paging.h>
#include <ata.h>
#include <storage.h>
#include <kernel.h>
#include <pmm.h>
#include <mem.h>
#include <tsc.h>
#include <types.h>
#include <sound.h>
#include <vfs.h>
#include <ramfs.h>
#include <tools.h>
#include <fb.h>
#include <fbcolors.h>
#include <heap.h>
#include <pit.h>
#include <kprint.h>
#include <cpu.h>
#include <pci.h>
#include <devfs.h>
#include <fat32.h>
#include <fat12.h>
#include <scheduler.h>
#include <bootinfo.h>

vfs_node_t* vfs_cwd;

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
