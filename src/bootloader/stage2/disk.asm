[bits 16]

detect_media:
    xor ax, ax
    mov ds, ax
    mov si, 0x0600
    mov word [si], 0x1A
    mov dl, [cs:boot_drive]
    mov ah, 0x48
    int 0x13
    mov byte [cs:boot_media], 0
    jc .done
    cmp word [0x0618], 2048
    jne .done
    mov byte [cs:boot_media], 1
.done:
    mov ax, cs
    mov ds, ax
    ret

disk_read_512:
    pushad
    push ds
    push es

    push cs
    pop ds

    mov [disk_lba], eax
    mov [disk_count], cx
    mov [disk_dest_off], bx
    mov [disk_dest_seg], es

    test cx, cx
    jz .success

    cmp byte [boot_media], 1
    je .cd_loop

.hdd:
    mov [DAP_FAT + 2], cx
    mov [DAP_FAT + 4], bx
    mov [DAP_FAT + 6], es
    mov [DAP_FAT + 8], eax
    mov si, DAP_FAT
    mov dl, [boot_drive]
    mov ah, 0x42
    int 0x13
    jc .error
    jmp .success

.cd_loop:
    mov eax, [disk_lba]
    mov dx, ax
    and dx, 3
    shl dx, 9
    mov [disk_subsector], dx
    shr eax, 2

    mov word [DAP_CD + 2], 1
    mov [DAP_CD + 8], eax
    mov si, DAP_CD
    mov dl, [boot_drive]
    mov ah, 0x42
    int 0x13
    jc .error

    mov si, CD_BOUNCE
    add si, [disk_subsector]
    mov es, [disk_dest_seg]
    mov di, [disk_dest_off]

    push ds
    xor ax, ax
    mov ds, ax
    mov cx, 256
    cld
    rep movsw
    pop ds

    inc dword [disk_lba]
    add word [disk_dest_off], 512
    dec word [disk_count]
    jnz .cd_loop

.success:
    clc
    jmp .done

.error:
    mov [fat_disk_error], ah
    stc

.done:
    pop es
    pop ds
    popad
    ret