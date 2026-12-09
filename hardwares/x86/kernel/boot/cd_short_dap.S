/* Reference DAP carrier for the real cd_stage2 read_cd short-count path. */
.intel_syntax noprefix
.code16

.global _start
_start:
    cli
    cld
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7c00
    mov [cd_drive], dl
    mov word ptr [0x13 * 4], offset dap_short_int13
    mov word ptr [0x13 * 4 + 2], 0
    jmp cd2_start

dap_short_int13:
    cmp ah, 0x42
    jne 2f
    push bp
    mov bp, sp
    and word ptr [bp+6], 0xfffe
    pop bp
    pusha
    push ds
    push es
    xor ax, ax
    mov ds, ax
    mov ax, 0xb800
    mov es, ax
    mov byte ptr [es:160], 'D'
    mov byte ptr [es:162], 'S'
    mov ax, [si+2]
    test ax, ax
    jz 1f
    dec ax
    mov [si+2], ax
1:
    pop es
    pop ds
    popa
    iret
2:
    push bp
    mov bp, sp
    or word ptr [bp+6], 1
    pop bp
    iret

.include "cd_stage2.S"
