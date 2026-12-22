[bits 16]

get_e820:
    pusha
    push ds
    push es

    mov ax, cs
    mov ds, ax

    xor ax, ax
    mov [e820_entries], ax

    xor ax, ax
    mov es, ax
    mov di, BOOT_E820

    xor ebx, ebx

.e820_loop:
    mov eax, 0xE820
    mov edx, 0x534D4150
    mov ecx, E820_ENTRY_SIZE

    int 0x15

    jc .e820_done

    cmp eax, 0x534D4150
    jne .e820_done

    inc word [e820_entries]

    add di, E820_ENTRY_SIZE

    cmp word [e820_entries], MAX_E820_ENTRIES
    jae .e820_done

    test ebx, ebx
    jnz .e820_loop

.e820_done:
    mov ax, [e820_entries]
    mov [es:BOOT_INFO_ADDR + 0xA34], ax

    pop es
    pop ds
    popa
    ret