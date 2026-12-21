[bits 16]

fat12_open:
    push ax
    push bx
    push cx
    push eax
    push es

    xor ax, ax
    mov es, ax

    mov eax, [DAP_FAT + 8]
    mov cx, [DAP_FAT + 2]
    mov bx, FAT12_BPB

    call disk_read_512

    jc .error

    pop es
    pop eax
    pop cx
    pop bx
    pop ax
    clc
    ret

.error:
    pop es
    pop eax
    pop cx
    pop bx
    pop ax

    mov si, msg_fat_error
    call print

    cli
    hlt
    jmp $

fat12_find_partition:
    push ax
    push bx
    push cx
    push dx
    push si
    push es

    xor ax, ax
    mov es, ax

    ; MBR partition table:
    ; 0x7C00 + 0x1BE = 0x7DBE
    mov si, 0x7DBE
    mov cx, 4

.next_partition:
    ; Partition type
    mov al, [es:si + 4]

    ; Empty partition -> next
    test al, al
    jz .next

    ; Get partition start LBA
    mov eax, [es:si + 8]

    ; Save candidate
    mov [fat_partition_start], eax

    ; Put candidate LBA into DAP
    mov [DAP_FAT + 8], eax

    ; Read partition boot sector to FAT12_BPB
    call fat12_open

    ; Check filesystem type string at BPB + 0x36 ("FAT12   ")
    cmp byte [es:FAT12_BPB + 0x36], 'F'
    jne .next
    cmp byte [es:FAT12_BPB + 0x37], 'A'
    jne .next
    cmp byte [es:FAT12_BPB + 0x38], 'T'
    jne .next
    cmp byte [es:FAT12_BPB + 0x39], '1'
    jne .next
    cmp byte [es:FAT12_BPB + 0x3A], '2'
    jne .next

    ; Found FAT12!
    pop es
    pop si
    pop dx
    pop cx
    pop bx
    pop ax
    ret

.next:
    add si, 16
    loop .next_partition

    ; No FAT12 partition found
    mov si, msg_fat_partition_error
    call print

    cli
    hlt
    jmp $

fat12_parse_bpb:
    push ax
    push bx
    push dx
    push es

    xor ax, ax
    mov es, ax

    mov ax, [es:FAT12_BPB + 0x0B]
    mov [fat_bytes_per_sector], ax

    mov al, [es:FAT12_BPB + 0x0D]
    mov [fat_sectors_per_cluster], al

    mov ax, [es:FAT12_BPB + 0x0E]
    mov [fat_reserved_sectors], ax

    mov al, [es:FAT12_BPB + 0x10]
    mov [fat_num_fats], al

    mov ax, [es:FAT12_BPB + 0x11]
    mov [fat_root_entries], ax

    mov ax, [es:FAT12_BPB + 0x16]
    mov [fat_sectors_per_fat], ax

    movzx eax, word [fat_reserved_sectors]
    movzx ebx, byte [fat_num_fats]
    movzx edx, word [fat_sectors_per_fat]

    imul ebx, edx
    add eax, ebx
    add eax, [fat_partition_start]

    mov [fat_root_start], eax

    movzx eax, word [fat_root_entries]
    shl eax, 5

    movzx ebx, word [fat_bytes_per_sector]
    add eax, ebx
    dec eax

    xor edx, edx
    div ebx

    mov [fat_root_sectors], eax

    add eax, [fat_root_start]
    mov [fat_data_start], eax

    pop es
    pop dx
    pop bx
    pop ax

    ret

fat12_read_root:
    push eax
    push bx
    push cx
    push es

    mov ax, 0x1000
    mov es, ax
    xor bx, bx
    mov cx, [fat_root_sectors]
    mov eax, [fat_root_start]
    call disk_read_512
    jc .error_read

    pop es
    pop cx
    pop bx
    pop eax
    ret

.error_read:
    mov si, msg_fat_error
    call print
    cli
    hlt
    jmp $

fat12_find_kernel:
    push ax
    push bx
    push cx
    push dx
    push si
    push di
    push es

    mov ax, 0x1000
    mov es, ax

    xor si, si
    mov cx, [fat_root_entries]

.next_entry:
    cmp byte [es:si], 0x00
    je .not_found

    cmp byte[es:si], 0xE5
    je .next_kernel

    mov al, [es:si + 11]

    test al, 0x10
    jnz .next_kernel

    mov di, kernel_filename
    push si
    push cx

    mov bx, 11

.compare:
    mov al, [es:si]
    cmp al, [di]
    jne .no_match

    inc si
    inc di
    dec bx
    jnz .compare

    pop cx
    pop si

    mov ax, [es:si + 26]
    mov [fat_kernel_cluster], ax

    mov eax, [es:si + 28]
    mov [fat_kernel_size], eax

    pop es
    pop di
    pop si
    pop dx
    pop cx
    pop bx
    pop ax

    ret

.no_match:
    pop cx
    pop si

.next_kernel:
    add si, 32
    loop .next_entry

.not_found:
    mov si, msg_kernel_not_found
    call print

    cli
    hlt
    jmp $

fat12_load_kernel:
    push ax
    push bx
    push cx
    push dx
    push si
    push di
    push es

    xor ax, ax
    mov es, ax

    mov bx, FAT_BUF
    mov cx, [fat_sectors_per_fat]
    movzx eax, word [fat_reserved_sectors]
    add eax, [fat_partition_start]
    call disk_read_512
    jc .fat_error

    mov word [fat_load_segment], 0x2000
    mov dword [fat_loaded_bytes], 0
    mov bx, [fat_kernel_cluster]

.next_cluster:
    mov eax, [fat_loaded_bytes]
    cmp eax, [fat_kernel_size]
    jae .done_load

    mov eax, [fat_kernel_size]
    sub eax, [fat_loaded_bytes]
    add eax, 511
    shr eax, 9
    movzx ecx, byte [fat_sectors_per_cluster]
    cmp eax, ecx
    jbe .sector_count_ready
    mov eax, ecx
.sector_count_ready:
    mov [fat_current_read_sectors], ax

    movzx eax, bx
    sub eax, 2
    imul eax, ecx
    add eax, [fat_data_start]
    mov cx, [fat_current_read_sectors]

    push es
    push bx
    mov es, [fat_load_segment]
    xor bx, bx
    call disk_read_512
    pop bx
    pop es
    jc .kernel_error

    movzx eax, word [fat_current_read_sectors]
    shl eax, 9
    add [fat_loaded_bytes], eax
    shr eax, 4
    add [fat_load_segment], ax
    
    mov si, bx
    shr si, 1
    add si, bx
    mov ax, [es:FAT_BUF + si]

    test bx, 1
    jnz .odd_cluster
    and ax, 0x0FFF
    jmp .next_load
.odd_cluster:
    shr ax, 4
.next_load:
    mov bx, ax

    cmp bx, 0xFF8
    jae .done_load
    cmp bx, 2
    jb .kernel_error
    jmp .next_cluster

.done_load:
    pop es
    pop di
    pop si
    pop dx
    pop cx
    pop bx
    pop ax
    ret

.fat_error:
    mov si, msg_fat_table_error
    call print
    cli
    hlt
    jmp $

.kernel_error:
    mov si, msg_kernel_read_error
    call print
    mov al, [fat_disk_error]
    call print_hex8
    cli
    hlt
    jmp $