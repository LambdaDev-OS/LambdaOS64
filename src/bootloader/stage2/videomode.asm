[bits 16]

vesa_string:
    xor ax, ax
    mov ds, ax

    mov si, [BOOT_FB_CTRL + 0x06]
    mov ax, [BOOT_FB_CTRL + 0x08]
    mov ds, ax

    xor ax, ax
    mov es, ax
    mov di, BOOT_FB_OEM

.copy_oem:
    lodsb
    stosb

    test al, al
    jnz .copy_oem

    mov ax, cs
    mov ds, ax

    ret

get_fb_info:
    mov ax, 0
    mov es, ax

    mov ax, 0x4F00
    mov di, BOOT_FB_CTRL
    int 0x10

    cmp ax, 0x004F
    jne fb_fail

    ret

get_fb_mode_info:
    mov ax, 0
    mov es, ax

    mov ax, 0x4F01
    mov cx, 0x118
    mov di, BOOT_FB_MODE

    int 0x10

    cmp ax, 0x004F
    jne fb_fail

    ret

fb_fail:
    mov byte [video_mode], 0
    ret

set_text_mode:
    mov ax, 0x0003
    int 0x10

    mov byte [video_mode], 0

    ret

set_fb_mode:
    mov ax, 0x4F02
    mov bx, 0x4118
    int 0x10

    cmp ax, 0x004F
    jne fb_fail

    mov byte [video_mode], 1
    ret