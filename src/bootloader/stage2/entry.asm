DEFAULT ABS
[org 0]

%include "globals.asm"

[bits 16]

start:
    cli
    cld

    mov [cs:boot_drive], dl
    mov [cs:boot_media], dh

    mov ax, cs
    mov ds, ax
    sti

    mov si, msg
    call print

    call detect_media

    call get_e820
    call get_fb_info
    call vesa_string
    call get_fb_mode_info
    call set_fb_mode
    ; call set_text_mode

    xor ax, ax
    mov es, ax
    mov bx, 0x7C00
    xor eax, eax
    mov cx, 1
    call disk_read_512

    call init_boot_info
    call fat12_find_partition
    call save_boot_partition_lba
    call fat12_parse_bpb
    call fat12_read_root
    call fat12_find_kernel
    call fat12_load_kernel

    mov si, msg_fat_ok
    call print

    call enter_protected_mode

fail:
    mov ah, 0x0E
    mov al, 'E'
    int 0x10
.halt:
    cli
    hlt
    jmp .halt

%include "print.asm"
%include "videomode.asm"
%include "e820.asm"
%include "bootinfo.asm"
%include "disk.asm"
%include "fat12.asm"
%include "pm.asm"
%include "lm.asm"
%include "elf.asm"