bits 16
org 0x7C00

start:
    cli
    xor ax, ax
    mov ax, 0x07C0
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00

    mov [0x7C80], dl
    mov si, 0x0081

.print:
    lodsb
    cmp al, 0
    je .print_done
    mov ah, 0x0E
    mov bh, 0
    mov bl, 2
    int 0x10
    jmp .print

.print_done:
    mov ax, 0x0800
    mov es, ax
    xor bx, bx
    xor bp, bp

.read_loop:
    mov byte [0x0200], 0x10
    mov byte [0x0201], 0x00
    mov word [0x0202], 1
    mov [0x0204], bx
    mov [0x0206], es
    mov ax, bp
    add ax, 3
    mov [0x0208], ax
    mov word [0x020A], 0
    mov dword [0x020C], 0

    mov ah, 0x42
    mov [0x7C80], dl
    mov si, 0x0200
    int 0x13

    add bx, 0x0200
    inc bp
    cmp bp, 0x68
    jl .read_loop

    ; hlt
    jmp 0x0800:0x0000

times 0x80 - ($ - $$) db 0
db 0
msg:
    db "Welcome to LambdaOS64!", 0x0D, 0x0A, 0x0D, 0x0A, 0
    db "r", 0x0D, 0x0A, 0x0D, 0x0A, 0

times 0x1B8 - ($ - $$) db 0
dd 0xC25877E2
dw 0