global task_user_trampoline
global enter_user_mode

extern task_enter_user

section .text

task_user_trampoline:
    cli

    pop rdi

    call task_enter_user

.hang:
    cli
    hlt
    jmp .hang

enter_user_mode:
    mov rsp, rdx

    mov ax, 0x23
    mov ds, ax
    mov es, ax

    xor eax, eax
    mov fs, ax
    mov gs, ax

    push qword 0x23
    push rsi
    push qword 0x202
    push qword 0x1B
    push rdi

    xchg bx, bx

    iretq