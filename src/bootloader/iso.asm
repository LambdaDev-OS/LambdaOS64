
bits 16
org 0x7C00

start:
    cli
    cld

    ; Segmente initialisieren
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00

    ; Boot-Laufwerk sichern
    mov [0x7C80], dl

    ; Begrüßung
    mov si, msg

.print:
    lodsb
    test al, al
    jz .print_done

    mov ah, 0x0E
    mov bh, 0
    mov bl, 2
    int 0x10

    jmp .print

.print_done:

    ; Stage2 laden
    ; CD-LBA 3, zwei Blöcke à 2048 Bytes
    ; Ziel: 0800:0000 (physisch 0x8000)

    mov byte [0x0200], 0x10
    mov byte [0x0201], 0x00

    mov word [0x0202], 2       ; 2 CD-Blöcke
    mov word [0x0204], 0x0000  ; Offset
    mov word [0x0206], 0x0800  ; Segment

    mov dword [0x0208], 3      ; CD-LBA 3
    mov dword [0x020C], 0

    ; BIOS-Lesezugriff
    mov si, 0x0200
    mov dl, [0x7C80]
    mov ah, 0x42
    int 0x13

    jc disk_error

    ; Stage2-Segmente vorbereiten
    mov ax, 0x0800
    mov ds, ax
    mov es, ax

    ; Stage2 starten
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
    int 0x10
    jmp .error_print

.halt:
    cli
    hlt
    jmp .halt

times 0x80 - ($ - $$) db 0
db 0

msg:
    db "Welcome to LambdaOS64!", 0x0D, 0x0A, 0

error_msg:
    db "Stage2 read error!", 0x0D, 0

times 0x1B8 - ($ - $$) db 0
dd 0xC25877E2
dw 0
