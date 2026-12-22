%include "include/vgafont.asm"

[bits 16]

print_hex8:
    push ax
    push ax
    shr al, 4
    call print_hex_digit
    pop ax
    and al, 0x0F
    call print_hex_digit
    pop ax
    ret

print_hex_digit:
    cmp al, 10
    jb .number
    add al, 'A' - 10
    jmp putchar

.number:
    add al, '0'
    jmp putchar

print:
    push ax
    push si

.next_print:
    lodsb
    test al, al
    jz .done

    call putchar
    jmp .next_print

.done:
    pop si
    pop ax
    ret

putchar:
    push ax
    push bx
    push di

    cmp byte [video_mode], 1
    je .buffer

    mov ah, 0x0E
    mov bh, 0
    mov bl, 0x0F
    int 0x10
    jmp .done

.buffer:
    xor bx, bx
    mov bx, [print_buffer_pos]
    cmp bx, PRINT_BUFFER_SIZE
    jae .done

    mov di, print_buffer
    add di, bx
    mov [di], al
    inc word [print_buffer_pos]

.done:
    pop di
    pop bx
    pop ax
    ret

PRINT_BUFFER_SIZE equ 512

print_buffer_pos:
    dw 0

print_buffer:
    times PRINT_BUFFER_SIZE db 0
