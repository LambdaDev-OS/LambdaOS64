bits 16
org 0x7C00

start:
    cli
    cld

    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00
    sti

    mov [boot_drive], dl

    mov ax, 0x2401
    int 0x15
    in al, 0x92
    test al, 2
    jnz .a20_done
    or al, 2
    and al, 0xFE
    out 0x92, al
.a20_done:
    mov si, msg

.print:
    lodsb
    test al, al
    jz .load_stage2

    mov ah, 0x0E
    mov bh, 0
    mov bl, 2
    int 0x10

    jmp .print

.load_stage2:
    mov byte [dap], 0x10
    mov byte [dap + 1], 0

    mov word [dap + 4], 0x0000
    mov word [dap + 6], 0x0800

    mov dword [dap + 12], 0

    mov dl, [boot_drive]

    mov si, 0x0600
    mov word [si], 0x1A
    mov ah, 0x48
    int 0x13
    jc .hard_disk
    cmp word [0x0618], 2048
    jne .hard_disk

.cdrom:
    mov byte [boot_media_flag], 1
    mov word [dap + 2], 16
    mov dword [dap + 8], 3

    jmp .read

.hard_disk:
    mov byte [boot_media_flag], 0
    mov word [dap + 2], 16
    mov dword [dap + 8], 3

.read:
    mov si, dap
    mov dl, [boot_drive]
    mov ah, 0x42
    int 0x13

    jc disk_error

    mov dl, [boot_drive]
    mov dh, [boot_media_flag]

    mov ax, 0x0800
    mov ds, ax
    mov es, ax

    jmp 0x0800:0x0000

disk_error:
    xor ax, ax
    mov ds, ax
    mov si, error_msg

.error_print:
    lodsb
    test al, al
    jz .halt

    mov ah, 0x0E
    mov bh, 0
    int 0x10

    jmp .error_print

.halt:
    cli
    hlt
    jmp .halt

boot_drive: db 0
boot_media_flag: db 0
dap: times 16 db 0

msg: db "Welcome to LambdaOS64!", 0x0D, 0x0A, 0
error_msg: db "Stage2 read error!", 0x0D, 0

times 0x1B8 - ($ - $$) db 0

dd 0xC25877E2
dw 0