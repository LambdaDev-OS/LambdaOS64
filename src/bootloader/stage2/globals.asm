STAGE2_BASE equ 0x8000

BOOT_INFO_ADDR equ 0x3000

BOOT_FB_CTRL  equ BOOT_INFO_ADDR + 0x20
BOOT_FB_MODE  equ BOOT_INFO_ADDR + 0x220
BOOT_FB_OEM   equ BOOT_INFO_ADDR + 0x320
BOOT_E820     equ BOOT_INFO_ADDR + 0x420
BOOT_FB_PITCH equ BOOT_INFO_ADDR + 0xA30
BOOT_FB_VIRT  equ BOOT_INFO_ADDR + 0xA38
BOOT_FB_SIZE  equ BOOT_INFO_ADDR + 0xA40
BOOT_FB_PDPTE equ BOOT_INFO_ADDR + 0xA48

FB_PD_ADDR equ 0x77000

HIGH_PDPT_ADDR equ 0x73000
HIGH_PD_ADDR   equ 0x74000

MAX_E820_ENTRIES equ 64
E820_ENTRY_SIZE  equ 24

PML4_ADDR     equ 0x70000
PDPT_ADDR     equ 0x71000
PD_ADDR       equ 0x72000
HIGH_PT_ADDR  equ 0x75000

USER_PT_ADDR equ 0x76000

KERNEL_ELF_BUFFER equ 0x20000
CD_BOUNCE equ 0x6800

FAT12_BPB    equ 0x4000
FAT_ROOT_BUF equ 0x4500
FAT_BUF      equ 0x5000
MBR_BUFFER   equ 0x6200

section .data

e820_entries: dw 0

video_mode: db 0

vbe_version: dw 0
mode_ptr:    dd 0
best_mode:   dw 0
best_score:  dd 0
msg_vbe_fail: db "VBE failed, using text mode", 13, 10, 0

msg: db "Booting...", 13, 10, 0
msg_fat_error: db "FAT12 read error!", 13, 10, 0
msg_fat_table_error: db "FAT Table read error!", 13, 10, 0
msg_kernel_read_error: db "Kernel read error!", 13, 10, 0
msg_fat_ok: db "FAT12 opended!", 13, 10, 0
msg_fat_partition_error: db "No FAT12 partition!", 13, 10, 0
msg_kernel_not_found: db "KERNEL.ELF not found!", 13, 10, 0

fat_bytes_per_sector:    dw 0
fat_sectors_per_cluster: db 0
fat_reserved_sectors:    dw 0
fat_num_fats:            db 0
fat_root_entries:        dw 0
fat_sectors_per_fat:     dw 0

fat_root_start:      dd 0
fat_root_sectors:    dd 0
fat_data_start:      dd 0
fat_partition_start: dd 0
fat_kernel_cluster:  dw 0
fat_kernel_size:     dd 0
fat_load_segment:    dw 0x2000
fat_loaded_bytes:    dd 0

boot_drive: db 0
boot_media: db 0

disk_lba:       dd 0
disk_count:     dw 0
disk_dest_off:  dw 0
disk_dest_seg:  dw 0
disk_subsector: dw 0

fat_current_read_sectors: dw 0

fat_disk_error: db 0

DAP_FAT:
    db 0x10
    db 0x00
    dw 0x0001
    dw FAT12_BPB
    dw 0x0000
    dq 0

DAP_CD:
    db 0x10, 0
    dw 1
    dw CD_BOUNCE
    dw 0
    dq 0

kernel_filename: db "KERNEL  ELF"

section .text