/* cd_stage1.S — El Torito no-emulation BIOS-CD boot.
 * Capture E820, then let stage-2 load the kernel and ramdisk.
 */
.intel_syntax noprefix
.code16

.include "bootcfg.inc"

.equ E820_BUF,         0x5000
.equ E820_TMP,         0x4C00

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

    mov ax, 0xB800
    mov gs, ax
    mov byte ptr [gs:0xF50], '1'

    in al, 0x92
    or al, 0x02
    out 0x92, al

    mov dword ptr [E820_BUF], 0x45383230
    xor ebp, ebp
    xor ebx, ebx
1:
    mov di, E820_TMP
    mov eax, 0xe820
    mov edx, 0x534d4150
    mov ecx, 20
    int 0x15
    jc 2f
    cmp eax, 0x534d4150
    jne 2f
    mov ax, bp
    mov cx, 24
    mul cx
    add ax, E820_BUF + 8
    mov di, ax
    mov si, E820_TMP
    mov cx, 10
    rep movsw
    mov dword ptr [di], 0
    inc bp
    cmp bp, 128
    jae 2f
    test ebx, ebx
    jnz 1b
2:
    mov dword ptr [E820_BUF + 4], ebp
    mov byte ptr [gs:0xF52], '8'
    jmp cd2_start

.include "cd_stage2.S"
