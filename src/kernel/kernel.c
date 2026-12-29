#include "string.h"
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
#include <devfs.h>
#include <ramfs.h>
#include <proc.h>
#include <fat12.h>
#include <fat32.h>
#include <partition.h>
#include <scheduler.h>
#include <config_kernel.h>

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

    // Enable Interrupts
    enable_interrupts();
    log_kernel("Enabled interrupts!\n");

    // Boot device check
    storage_init();

    // VFS Root
    vfs_init();
}

void kernel_task() {
    // Devfs
    vfs_register(&devfs);
    vfs_node_t *dev_dir = vfs_mkdir(vfs_root, "dev");
    if (!dev_dir) {
        log_error("Failed to create /dev!\n");
        return;
    }

    if (!vfs_mount("/dev", "devfs")) {
        log_error("Failed to mount DevFS");
        return;
    }

    devfs_init();
    log_kernel("DevFS mounted!\n");

    // tmp fs
    vfs_register(&ramfs_fs);
    vfs_mkdir(vfs_root, "tmp");
    vfs_mount("/tmp", "ramfs");
    log_kernel("TmpFS mounted!\n");

    // Root
    vfs_register(&fat32_fs);

    if (g_root_partition) {
        char device_path_root[64];
        snprintf(device_path_root, sizeof(device_path_root), "/dev/%s", g_root_partition->block.name);

        if (fat32_mount(device_path_root, "/")) {
            log_kernel("FAT32 mount successful!\n");
        } else {
            log_error("FAT32 mount failed!\n");
        }
    } else {
        log_error("No root partition, FAT32 skipped!\n");
    }

    // Boot
    vfs_mkdir(vfs_root, "boot");
    vfs_register(&fat12_fs);

    if (g_boot_partition) {
        char device_path_boot[64];
        snprintf(device_path_boot, sizeof(device_path_boot), "/dev/%s", g_boot_partition->block.name);

        if (fat12_mount(device_path_boot, "/boot")) {
            log_kernel("FAT12 mount successful!\n");
        } else {
            log_error("FAT12 mount failed!\n");
        }
    } else {
        log_error("No boot partition, FAT12 skipped!\n");
    }

    proc_init();

    vfs_node_t *proc = vfs_mount("/proc", "proc");

    while (1) {
        scheduler_reap_zombies();

        proc_refresh_tasks();

        if (tty_active == true) {
            tty_proccess_pending_switch();
        }

        yield();
    }
}

void kernel(void) {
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
    }
}
