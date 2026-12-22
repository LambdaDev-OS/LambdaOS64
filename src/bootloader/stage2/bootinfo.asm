[bits 16]

init_boot_info:
    xor ax, ax
    mov es, ax

    mov dword [es:BOOT_INFO_ADDR + 0x00], 0x4B545959
    mov dword [es:BOOT_INFO_ADDR + 0x04], 1

    movzx eax, byte [video_mode]
    mov [es:BOOT_INFO_ADDR + 0x08], eax

    movzx eax, word [es:BOOT_FB_MODE + 0x12]
    mov [es:BOOT_INFO_ADDR + 0x0C], eax

    movzx eax, word [es:BOOT_FB_MODE + 0x14]
    mov [es:BOOT_INFO_ADDR + 0x10], eax

    movzx eax, byte [es:BOOT_FB_MODE + 0x19]
    mov [es:BOOT_INFO_ADDR + 0x14], eax

    mov eax, [es:BOOT_FB_MODE + 0x28]
    mov [es:BOOT_INFO_ADDR + 0x18], eax
    mov dword [es:BOOT_INFO_ADDR + 0x1C], 0

    movzx eax, word [es:BOOT_FB_MODE + 0x10]
    mov [es:BOOT_FB_PITCH], eax

    mov al, [boot_drive]
    mov [es:BOOT_INFO_ADDR + 0xA20], al

    mov eax, [es:0x7DB8]
    mov [es:BOOT_INFO_ADDR + 0xA29], eax

    ret

save_boot_partition_lba:
    xor ax, ax
    mov es, ax

    mov eax, [cs:fat_partition_start]

    mov [es:BOOT_INFO_ADDR + 0xA21], eax
    mov dword [es:BOOT_INFO_ADDR + 0xA25], 0

    ret