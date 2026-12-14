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
    jmp .print_hex

.number:
    add al, '0'

.print_hex:
    mov ah, 0x0E
    mov bh, 0
    int 0x10
    ret

print:
    push ax
    push si

.next_print:
    lodsb

    test al, al
    jz .done

    mov ah, 0x0E
    mov bh, 0x00
    mov bl, 0x0F
    int 0x10

    jmp .next_print

.done:
    pop si
    pop ax
    ret