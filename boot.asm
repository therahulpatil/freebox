; Minimal 512-byte x86 BIOS Bootloader
; Loads the kernel from sector 2+ to 0x1000, enables A20,
; switches to 32-bit Protected Mode, and jumps to 0x1000.

[BITS 16]
[ORG 0x7C00]

KERNEL_OFFSET equ 0x1000

start:
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00
    sti

    mov [BOOT_DRIVE], dl

    ; Load kernel (16 sectors = 8 KB) from disk to 0x1000
    mov bx, KERNEL_OFFSET
    mov dh, 16              ; number of sectors to read
    mov dl, [BOOT_DRIVE]
    call disk_load

    ; Switch to 32-bit protected mode
    call switch_to_pm
    jmp $

disk_load:
    push dx
    mov ah, 0x02            ; BIOS read sector
    mov al, dh              ; sector count
    mov ch, 0x00            ; cylinder 0
    mov dh, 0x00            ; head 0
    mov cl, 0x02            ; start at sector 2
    int 0x13
    jc disk_error
    pop dx
    cmp dh, al
    jne disk_error
    ret

disk_error:
    mov si, MSG_DISK_ERR
    call print_16
    jmp $

print_16:
    lodsb
    or al, al
    jz .done
    mov ah, 0x0E
    int 0x10
    jmp print_16
.done:
    ret

; GDT
gdt_start:
gdt_null:
    dd 0x0
    dd 0x0
gdt_code:
    dw 0xFFFF
    dw 0x0
    db 0x0
    db 10011010b
    db 11001111b
    db 0x0
gdt_data:
    dw 0xFFFF
    dw 0x0
    db 0x0
    db 10010010b
    db 11001111b
    db 0x0
gdt_end:

gdt_descriptor:
    dw gdt_end - gdt_start - 1
    dd gdt_start

CODE_SEG equ gdt_code - gdt_start
DATA_SEG equ gdt_data - gdt_start

switch_to_pm:
    cli
    ; Fast A20 gate
    in al, 0x92
    or al, 2
    out 0x92, al

    lgdt [gdt_descriptor]
    mov eax, cr0
    or eax, 0x1
    mov cr0, eax
    jmp CODE_SEG:init_pm

[BITS 32]
init_pm:
    mov ax, DATA_SEG
    mov ds, ax
    mov ss, ax
    mov es, ax
    mov fs, ax
    mov gs, ax

    mov ebp, 0x90000
    mov esp, ebp

    call KERNEL_OFFSET
    jmp $

BOOT_DRIVE db 0
MSG_DISK_ERR db "Disk read error!", 0

times 510 - ($ - $$) db 0
dw 0xAA55
