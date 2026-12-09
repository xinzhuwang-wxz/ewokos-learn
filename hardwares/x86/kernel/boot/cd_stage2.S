/* Included by cd_stage1.S at linear 0x7C00.
 * Real-mode BIOS reads into LOW_BUF, protected mode copies to physical RAM.
 */
.intel_syntax noprefix
.code16

.include "bootcfg.inc"

.equ KERNEL_LOAD_HIGH, 0x00100000
.equ ROOTFS_LOAD,      0x10000000
.equ BOOTINFO,         0x03000
.equ IO_BUF,           0x10000
.equ LOW_BUF,          0x09000
.equ CD_SECTOR,        2048
.equ CHUNK_SECTORS,    8

cd2_start:
    cld
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x2f00

    /* ---- ISO9660: PVD @LBA16 -> IO_BUF ---- */
    mov dword ptr [dap_count], 1
    mov word ptr [dap_buf], 0
    mov word ptr [dap_buf+2], IO_BUF >> 4
    mov dword ptr [dap_lba], 16
    mov dword ptr [dap_lba+4], 0
    call read_cd
    mov esi, IO_BUF
    cmp byte ptr [esi], 1
    jne fail_pvd_type
    mov eax, [esi+1]
    cmp eax, 0x30304443             /* "CD0" little-endian */
    jne fail_pvd_id
    cmp byte ptr [esi+5], 0x31      /* "CD001" */
    jne fail_pvd_id
    cmp byte ptr [esi+6], 1
    jne fail_pvd_version
    mov eax, [esi+156+2]
    mov [dir_extent], eax
    mov eax, [esi+156+10]
    mov [dir_size], eax

    mov eax, [dir_size]
    add eax, CD_SECTOR-1
    shr eax, 11
    cmp eax, 8
    jbe 2f
    mov eax, 8
2:  mov [dap_count], ax
    mov eax, [dir_extent]
    mov [dap_lba], eax
    mov word ptr [dap_buf], 0
    mov word ptr [dap_buf+2], IO_BUF >> 4
    call read_cd

    /* ---- 定位 KERNEL.IMG;1 / ROOTFS.IMG;1 ---- */
    mov dword ptr [name_ptr], offset name_kern
    call find_file
    or eax, eax
    jz lf_fail
    mov [k_extent], eax
    mov [k_size], edx
    mov dword ptr [name_ptr], offset name_root
    call find_file
    or eax, eax
    jz lf_fail
    mov [r_extent], eax
    mov [r_size], edx

    /* ---- bootinfo v3 @BOOTINFO ---- */
    mov di, BOOTINFO
    xor ax, ax
    mov cx, 0x34
3:  stosw
    loop 3b
    mov dword ptr [BOOTINFO+0x00], 0x4B4F5745    /* "EWOK" */
    mov dword ptr [BOOTINFO+0x04], 3
    mov dword ptr [BOOTINFO+0x38], KERNEL_LOAD_HIGH
    mov dword ptr [BOOTINFO+0x58], ROOTFS_LOAD
    mov eax, [r_size]
    mov [BOOTINFO+0x60], eax

    /* ---- KERNEL.IMG ---- */
    mov eax, [k_extent]
    mov [file_lba], eax
    mov eax, [k_size]
    mov [file_size], eax
    mov dword ptr [pm_dst], KERNEL_LOAD_HIGH
    call load_pm

    /* ---- ROOTFS.IMG ---- */
    mov eax, [r_extent]
    mov [file_lba], eax
    mov eax, [r_size]
    mov [file_size], eax
    mov dword ptr [pm_dst], ROOTFS_LOAD
    call load_pm

    /* ---- PM: EDI = bootinfo, 跳内核 ---- */
    in al, 0x92
    or al, 0x02
    out 0x92, al
    lgdt [gdt_ptr]
    mov eax, cr0
    or eax, 1
    mov cr0, eax
    jmp 0x08:pm_final

.code32
pm_final:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov esp, 0x0009f000
    cmp dword ptr [KERNEL_LOAD_HIGH + KERNEL_ENTRY_OFFSET], KERNEL_ENTRY_MAGIC
    jne fail_pm
    mov edi, BOOTINFO
    mov eax, KERNEL_LOAD_HIGH + KERNEL_ENTRY_OFFSET
    jmp eax

fail_pm:
    mov byte ptr [0xB8000], 'E'
    mov byte ptr [0xB8002], ':'
    mov byte ptr [0xB8004], 'I'
    cli
1:  hlt
    jmp 1b

.code16
load_pm:
    mov [rm_sp], sp
1:
    cmp dword ptr [file_size], 0
    je 2f
    mov eax, [file_size]
    add eax, CD_SECTOR-1
    shr eax, 11
    cmp eax, CHUNK_SECTORS
    jbe 3f
    mov eax, CHUNK_SECTORS
3:
    mov [dap_count], ax
    mov dword ptr [dap_buf], LOW_BUF
    mov eax, [file_lba]
    mov [dap_lba], eax
    mov dword ptr [dap_lba+4], 0
    call read_cd
    lgdt [gdt_ptr]
    mov eax, cr0
    or eax, 1
    mov cr0, eax
    jmp 0x08:pm_copy

.code32
pm_copy:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov esp, 0x0009f000
    cld
    mov esi, LOW_BUF
    mov edi, [pm_dst]
    movzx ecx, word ptr [dap_count]
    shl ecx, 9
    rep movsd
    jmp 0x18:pm16

.code16
pm16:
    mov ax, 0x20
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov eax, cr0
    and eax, 0x7ffffffe
    mov cr0, eax
    jmp 0x00:rm_back

rm_back:
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, [rm_sp]
    movzx eax, word ptr [dap_count]
    add [file_lba], eax
    shl eax, 11
    add [pm_dst], eax
    sub [file_size], eax
    ja 1b
2:  ret

read_cd:
    mov ax, [dap_count]
    mov [dap_requested], ax
    mov si, offset dap
    mov ah, 0x42
    mov dl, byte ptr [cd_drive]
    int 0x13
    jnc 1f
    jmp fail_cd
1:  mov ax, [dap_requested]
    cmp [dap_count], ax
    jne fail_cd_short
    ret

find_file:
    mov esi, IO_BUF
    mov ecx, 16384
ff_next:
    movzx eax, byte ptr [esi]
    test eax, eax
    jz ff_none
    cmp byte ptr [esi+25], 0
    jne ff_adv
    cmp byte ptr [esi+32], 12
    jne ff_adv
    push esi
    push edi
    push ecx
    mov edi, esi
    add edi, 33
    mov esi, [name_ptr]
    mov ecx, 12
    .byte 0x67
    repe cmpsb
    pop ecx
    pop edi
    pop esi
    jne ff_adv
    mov eax, [esi+2]
    mov edx, [esi+10]
    ret
ff_adv:
    movzx eax, byte ptr [esi]
    sub ecx, eax
    jc ff_none
    add esi, eax
    jmp ff_next
ff_none:
    xor eax, eax
    xor edx, edx
    ret

lf_fail:
    mov si, offset msg_img
    jmp prt_fail
fail_pvd_type:
    mov si, offset msg_pvd_type
    jmp prt_fail
fail_pvd_id:
    mov si, offset msg_pvd_id
    jmp prt_fail
fail_pvd_version:
    mov si, offset msg_pvd_version
    jmp prt_fail
fail_cd_short:
    mov si, offset msg_cd_short
    jmp prt_fail
fail_cd:
    mov si, offset msg_cd
prt_fail:
    push 0xB800
    pop es
    xor di, di
1:  lodsb
    or al, al
    jz 2f
    stosb
    inc di
    jmp 1b
2:
    cli
    hlt
    jmp 2b

msg_cd:
    .asciz "E:CD-READ"
msg_cd_short:
    .asciz "E:CD-SHORT"
msg_img:
    .asciz "E:I"
msg_pvd_type:
    .asciz "E:PVD-TYPE"
msg_pvd_id:
    .asciz "E:PVD-ID"
msg_pvd_version:
    .asciz "E:PVD-VERSION"

.align 4
cd_drive:
    .byte 0
name_ptr:
    .long 0
dir_extent:
    .long 0
dir_size:
    .long 0
k_extent:
    .long 0
k_size:
    .long 0
r_extent:
    .long 0
r_size:
    .long 0
r_sectors:
    .long 0
file_lba:
    .long 0
file_size:
    .long 0
pm_dst:
    .long 0
rm_sp:
    .word 0
dap_requested:
    .word 0
dap:
    .byte 0x10
    .byte 0
dap_count:
    .word 1
dap_buf:
    .long 0
dap_lba:
    .quad 0
name_kern:
    .ascii "KERNEL.IMG;1"
name_root:
    .ascii "ROOTFS.IMG;1"

.align 4
gdt:
    .quad 0
    .quad 0x00cf9a000000ffff
    .quad 0x00cf92000000ffff
    .quad 0x00009a000000ffff
    .quad 0x000092000000ffff
gdt_ptr:
    .word (5*8)-1
    .long gdt
