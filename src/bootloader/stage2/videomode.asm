[bits 16]

init_video:
    pushad
    push es
    push fs

    mov byte [video_mode], 0
    mov word [best_mode], 0xFFFF
    mov dword [best_score], 0

    xor ax, ax
    mov es, ax
    mov dword [es:BOOT_FB_CTRL], 'VBE2'
    mov ax, 0x4F00
    mov di, BOOT_FB_CTRL
    int 0x10
    cld
    cmp ax, 0x004F
    jne .fail

    mov ax, cs
    mov ds, ax
    xor ax, ax
    mov es, ax

    mov ax, [es:BOOT_FB_CTRL + 0x04]
    mov [vbe_version], ax
    mov eax, [es:BOOT_FB_CTRL + 0x0E]
    mov [mode_ptr], eax

    call copy_oem

.next:
    lfs si, [mode_ptr]
    mov cx, [fs:si]
    cmp cx, 0xFFFF
    je .chosen
    add word [mode_ptr], 2

    call query_mode
    jc .next

    mov ax, [es:BOOT_FB_MODE + 0x00]
    and ax, 0x0091
    cmp ax, 0x0091
    jne .next
    cmp byte [es:BOOT_FB_MODE + 0x1B], 6
    jne .next
    cmp dword [es:BOOT_FB_MODE + 0x28], 0
    je .next

    mov bl, [es:BOOT_FB_MODE + 0x19]
    cmp bl, 32
    je .bpp_ok
    cmp bl, 24
    jne .next
.bpp_ok:
    cmp byte [es:BOOT_FB_MODE + 0x20], 16
    jne .next

    movzx eax, word [es:BOOT_FB_MODE + 0x12]
    movzx edx, word [es:BOOT_FB_MODE + 0x14]
    cmp eax, 640
    jb .next
    cmp eax, 1920
    ja .next
    cmp edx, 400
    jb .next
    cmp edx, 1200
    ja .next

    cmp eax, 1024
    jne .area
    cmp edx, 768
    jne .area
    mov eax, 0x10000000
    jmp .score
.area:
    imul eax, edx
.score:
    shl eax, 1
    cmp bl, 32
    jne .compare
    inc eax
.compare:
    cmp eax, [best_score]
    jbe .next
    mov [best_score], eax
    mov [best_mode], cx
    jmp .next

.chosen:
    mov cx, [best_mode]
    cmp cx, 0xFFFF
    je .fail
    call query_mode
    jc .fail

    mov ax, 0x4F02
    mov bx, cx
    or bx, 0x4000
    int 0x10
    cld
    cmp ax, 0x004F
    jne .fail

    mov ax, cs
    mov ds, ax
    xor ax, ax
    mov es, ax

    cmp word [vbe_version], 0x0300
    jb .done
    mov ax, [es:BOOT_FB_MODE + 0x32]
    test ax, ax
    jz .done
    mov [es:BOOT_FB_MODE + 0x10], ax
.done:
    mov byte [video_mode], 1
    jmp .out

.fail:
    mov ax, cs
    mov ds, ax
    mov ax, 0x0003
    int 0x10
    mov si, msg_vbe_fail
    call print

.out:
    pop fs
    pop es
    popad
    ret

query_mode:
    pushad
    push es
    xor ax, ax
    mov es, ax
    mov di, BOOT_FB_MODE
    mov ax, 0x4F01
    int 0x10
    cld
    cmp ax, 0x004F
    pop es
    popad
    je .ok
    stc
    ret
.ok:
    clc
    ret

copy_oem:
    lfs si, [es:BOOT_FB_CTRL + 0x06]
    mov di, BOOT_FB_OEM
    mov cx, 255
.loop:
    mov al, [fs:si]
    inc si
    stosb
    test al, al
    jz .done
    loop .loop
    mov byte [es:di], 0
.done:
    ret

set_text_mode:
    mov ax, 0x0003
    int 0x10
    cld
    mov byte [video_mode], 0
    ret