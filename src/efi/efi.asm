section .text

global efi_entry
extern efi_prepare_stack
extern efi_main

efi_entry:
    sub rsp, 72

    mov [rsp + 32], rcx
    mov [rsp + 40], rdx

    mov [rsp + 48], r12
    mov [rsp + 56], r13
    mov [rsp + 64], r14

    lea r12, [rsp + 72]

    call efi_prepare_stack

    test rax, rax
    jz .stack_failed

    mov rsp, rax

    and rsp, -16
    sub rsp, 32

    mov rcx, [r12 - 40]
    mov rdx, [r12 - 32]

    call efi_main

    mov rsp, r12

    mov r12, [rsp - 24]
    mov r13, [rsp - 16]
    mov r14, [rsp - 8]

    add rsp, 72
    ret

.stack_failed:
    mov rsp, r12

    mov r12, [rsp - 24]
    mov r13, [rsp - 16]
    mov r14, [rsp - 8]

    add rsp, 72

    mov rax, 0x8000000000000009
    ret