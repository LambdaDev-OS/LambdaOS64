[bits 64]

load_elf:
    ; ELF Header
    mov r14, KERNEL_ELF_BUFFER

    ; Program Header Table
    mov rbx, [r14 + 0x20]
    add rbx, r14

    ; e_phentsize
    movzx r13d, word [r14 + 0x36]

    ; e_phnum
    movzx r12d, word [r14 + 0x38]

    cmp r13d, 56
    jb .fail

    test r12d, r12d
    jz .fail

.load_segments:
    cmp dword [rbx], 1
    jne .next_segment

    mov rax, [rbx + 0x20]
    cmp rax, [rbx + 0x28]
    ja .fail

    mov rsi, r14
    add rsi, [rbx + 0x08]

    mov rdi, [rbx + 0x18]

    mov rcx, [rbx + 0x20]
    cld
    rep movsb

    cmp dword [rbx + 0x18], 0x400000
    jne .next_segment

    mov rax, [0x400000]

    mov rcx, [rbx + 0x28]
    sub rcx, [rbx + 0x20]

    xor eax, eax
    rep stosb

.next_segment:
    add rbx, r13
    dec r12
    jnz .load_segments

    ; Kernel Entry Point
    mov rax, [r14 + 0x18]
    jmp rax

.fail:
    cli
    hlt
    jmp .fail