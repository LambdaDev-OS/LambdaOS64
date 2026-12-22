[bits 16]

gdt_start:

    ; Null descriptor
    dq 0

    ; Code descriptor - 0x08
    dw 0xFFFF
    dw 0x0000
    db 0x00
    db 10011010b
    db 11001111b
    db 0x00

    ; Data descriptor - 0x10
    dw 0xFFFF
    dw 0x0000
    db 0x00
    db 10010010b
    db 11001111b
    db 0x00

    ; 64-bit Code descriptor - 0x18
    dw 0xFFFF
    dw 0x0000
    db 0x00
    db 10011010b
    db 10101111b
    db 0x00

gdt_end:

gdt_descriptor:
    dw gdt_end - gdt_start - 1
    dd STAGE2_BASE + gdt_start

enter_protected_mode:
    cli

    lgdt [gdt_descriptor]

    mov eax, cr0
    or eax, 1
    mov cr0, eax

    jmp 0x08:(STAGE2_BASE + protected_mode_entry)


[bits 32]

protected_mode_entry:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax

    ; Stack
    mov esp, 0x7F000

    call setup_paging

    ; Enter 64-bit code segment
    jmp 0x18:(STAGE2_BASE + long_mode_entry)

setup_fb_mapping:
    pushad

    mov dword [BOOT_FB_VIRT], 0
    mov dword [BOOT_FB_VIRT + 4], 0
    mov dword [BOOT_FB_SIZE], 0

    mov dword [BOOT_FB_PDPTE], 0
    mov dword [BOOT_FB_PDPTE + 4], 0

    cmp dword [BOOT_INFO_ADDR + 0x08], 1
    jne .done

    cld
    mov edi, FB_PD_ADDR
    xor eax, eax
    mov ecx, 1024
    rep stosd

    mov eax, FB_PD_ADDR
    or eax, 0x003
    mov [HIGH_PDPT_ADDR + 509 * 8], eax
    mov dword [HIGH_PDPT_ADDR + 509 * 8 + 4], 0

    mov eax, [BOOT_INFO_ADDR + 0x18]
    mov ebx, eax
    and ebx, 0x001FFFFF
    and eax, 0xFFE00000

    movzx ecx, word [BOOT_FB_MODE + 0x10]
    movzx edx, word [BOOT_FB_MODE + 0x14]
    imul ecx, edx
    mov [BOOT_FB_SIZE], ecx

    add ecx, ebx
    add ecx, 0x1FFFFF
    shr ecx, 21
    jz .done
    cmp ecx, 512
    jbe .count_ok
    mov ecx, 512

.count_ok:
    mov esi, [BOOT_INFO_ADDR + 0x1C]
    mov edi, FB_PD_ADDR

.map_fb_2m:
    mov edx, eax
    or edx, 0x9B
    mov [edi], edx
    mov [edi + 4], esi

    add eax, 0x200000
    adc esi, 0
    add edi, 8
    loop .map_fb_2m

    lea eax, [ebx + 0x40000000]
    mov [BOOT_FB_VIRT], eax
    mov dword [BOOT_FB_VIRT + 4], 0xFFFFFFFF

    mov dword [BOOT_FB_PDPTE], FB_PD_ADDR | 0x003

.done:
    popad
    ret

setup_paging:
    mov edi, PML4_ADDR
    xor eax, eax
    mov ecx, 512

.clear_pml4:
    mov dword [edi], eax
    mov dword [edi + 4], eax
    add edi, 8
    loop .clear_pml4

    mov edi, PDPT_ADDR
    xor eax, eax
    mov ecx, 512

.clear_pdpt:
    mov dword [edi], eax
    mov dword [edi + 4], eax
    add edi, 8
    loop .clear_pdpt

    mov edi, PD_ADDR
    xor eax, eax
    mov ecx, 512

.clear_pd:
    mov dword [edi], eax
    mov dword [edi + 4], eax
    add edi, 8
    loop .clear_pd

    mov edi, HIGH_PDPT_ADDR
    xor eax, eax
    mov ecx, 512

.clear_high_pdpt:
    mov dword [edi], eax
    mov dword [edi + 4], eax
    add edi, 8
    loop .clear_high_pdpt

    mov edi, HIGH_PD_ADDR
    xor eax, eax
    mov ecx, 512

.clear_high_pd:
    mov dword [edi], eax
    mov dword [edi + 4], eax
    add edi, 8
    loop .clear_high_pd

    mov edi, HIGH_PT_ADDR
    xor eax, eax
    mov ecx, 512

.clear_high_pt:
    mov dword [edi], eax
    mov dword [edi + 4], eax
    add edi, 8
    loop .clear_high_pt

    mov edi, USER_PT_ADDR
    xor eax, eax
    mov ecx, 1024
    cld
    rep stosd

    mov edi, PML4_ADDR
    mov eax, PDPT_ADDR
    or eax, 0x007
    mov [edi], eax
    mov dword [edi + 4], 0

    ; PDPT[0] -> PD
    mov edi, PDPT_ADDR
    mov eax, PD_ADDR
    or eax, 0x007
    mov [edi], eax
    mov dword [edi + 4], 0

    mov edi, PD_ADDR
    xor eax, eax
    mov ecx, 512

.map_identity_2m:
    mov edx, eax
    or edx, 0x083

    mov [edi], edx
    mov dword [edi + 4], 0

    add eax, 0x200000
    add edi, 8
    loop .map_identity_2m

    mov edi, PD_ADDR + (2 * 8)

    mov eax, USER_PT_ADDR
    or eax, 0x007
    mov [edi], eax
    mov dword [edi + 4], 0

    mov edi, USER_PT_ADDR

    mov eax, 0x400000
    or eax, 0x005
    mov [edi], eax
    mov dword [edi + 4], 0

    ; PML4[511] -> HIGH_PDPT
    mov edi, PML4_ADDR + (511 * 8)
    mov eax, HIGH_PDPT_ADDR
    or eax, 0x003
    mov [edi], eax
    mov dword [edi + 4], 0

    ; HIGH_PDPT[510] -> HIGH_PD
    mov edi, HIGH_PDPT_ADDR + (510 * 8)
    mov eax, HIGH_PD_ADDR
    or eax, 0x003
    mov [edi], eax
    mov dword [edi + 4], 0

    ; HIGH_PD[0] -> HIGH_PT
    mov edi, HIGH_PD_ADDR
    mov eax, HIGH_PT_ADDR
    or eax, 0x003
    mov [edi], eax
    mov dword [edi + 4], 0

    mov edi, HIGH_PT_ADDR
    mov eax, 0x00100000
    mov ecx, 512

.map_high_4k:
    mov edx, eax
    or edx, 0x003

    mov [edi], edx
    mov dword [edi + 4], 0

    add eax, 0x1000
    add edi, 8
    loop .map_high_4k

    call setup_fb_mapping

    mov eax, PML4_ADDR
    mov cr3, eax

    ; Enable PAE
    mov eax, cr4
    or eax, 0x20
    mov cr4, eax

    ; Enable Long Mode
    mov ecx, 0xC0000080
    rdmsr
    or eax, 0x100
    wrmsr

    ; Enable Paging
    mov eax, cr0
    or eax, 0x80000000
    mov cr0, eax

    ret