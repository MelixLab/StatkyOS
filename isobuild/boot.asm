; Statky OS 0.6 (x86-64) 的 El Torito 无模拟引导代码（BIOS 加载前 2048 字节到 0x7C00）
; BOOT.IMG 布局：0..2047 引导代码；2048 起为 32 位入门内核（最多 128 个 2KB 块）；
;               偏移 0x80000（块 256）起为磁盘 0 镜像 build/vol.img（带 MBR 分区表的 StatFS 系统卷）。
; 引导流程：读内核到 0x10000；把磁盘镜像整段拷贝到 E820 选出的高地址（0x504 记录 2MB 对齐基址），
;           在 0x500 写 ISO 魔数、0x508 写镜像扇区数；按新内核要求的 32 位保护模式状态跳入 0x10000。
BITS 16
ORG 0x7C00

start:
    jmp 0x0000:real
real:
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00
    sti
    mov [drive], dl
    cld
    ; 告知内核本次为 ISO 引导，并采集 E820 内存图
    mov dword [0x500], 0x314f5349
    in al, 0x92
    and al, 0xfe
    or al, 2
    out 0x92, al
    call e820_collect

    ; 探测 BIOS 光驱 int13 的扇区单位：0=2048 字节，1=512 字节
    mov byte [mode], 0
    call probe
    jnc .mode_ok
    mov byte [mode], 1
    call probe
    jnc .mode_ok
    mov al, 'M'
    jmp fail
.mode_ok:

    ; 读取镜像块 1..128（内核位于 BOOT.IMG 偏移 2048）到 0x10000
    xor bp, bp
.kloop:
    mov ax, 129
    sub ax, bp
    jbe .kdone
    mov cx, 30
    cmp ax, cx
    jae .kchunk
    mov cx, ax
.kchunk:
    mov bx, bp
    shl bx, 7
    add bx, 0x1000
    movzx eax, bp
    add eax, [img_lba]
    inc eax
    call cd_read
    jc .kfail
    add bp, cx
    jmp .kloop
.kfail:
    mov al, 'K'
    jmp fail
.kdone:
    ; 磁盘镜像扇区数 = (总块数 - 256) * 4，写入 0x508 供内核使用
    mov ax, [total_blocks]
    sub ax, 256
    movzx eax, ax
    shl eax, 2
    mov [0x508], eax

    ; 读取镜像块 256..TOTAL_BLOCKS-1，先入低端缓冲区，再拷贝到 0x504 选定的高地址
    mov bp, 256
.ploop:
    mov ax, [total_blocks]
    sub ax, bp
    jbe .pdone
    mov cx, 30
    cmp ax, cx
    jae .pchunk
    mov cx, ax
.pchunk:
    mov bx, 0x6000
    movzx eax, bp
    add eax, [img_lba]
    call cd_read
    jc .pfail
    push cx
    mov esi, 0x60000
    movzx eax, bp
    shl eax, 11
    sub eax, 0x80000
    add eax, [0x504]
    mov edi, eax
    movzx ecx, cx
    shl ecx, 11
    call pm_copy
    pop cx
    add bp, cx
    jmp .ploop
.pfail:
    mov al, 'P'
    jmp fail
.pdone:

    ; 进入 32 位保护模式并跳入内核（与硬盘引导扇区留给内核的状态一致）
    cli
    lgdt [gdt_desc]
    mov eax, cr0
    or al, 1
    mov cr0, eax
    jmp dword 0x08:pm_kernel

; eax=CD 块号(2048 字节单位)，cx=块数，bx=目标段(偏移 0)
cd_read:
    push ecx
    cmp byte [mode], 0
    jne .m512
    mov [dap_lba], eax
    mov [dap_cnt], cx
    jmp .go
.m512:
    shl eax, 2
    mov [dap_lba], eax
    shl cx, 2
    mov [dap_cnt], cx
.go:
    mov [dap_seg], bx
    mov dl, [drive]
    mov si, dap
    mov ah, 0x42
    int 0x13
    pop ecx
    jc .err
    ret
.err:
    push ax
    mov al, 'E'
    call putc
    pop ax
    stc
    ret

; 探测载荷区是否以 StatFS 超级块魔数 "STAT" 开头（镜像偏移 0x80000）
probe:
    mov eax, [img_lba]
    add eax, 512            ; 载荷起点(块 256) + vol.img 超级块偏移 0x80000(块 256)
    mov cx, 1
    mov bx, 0x5000
    call cd_read
    jc .no
    mov ax, 0x5000
    mov fs, ax
    cmp dword [fs:3], 0x41465845 ; "EXFA" of the exFAT boot sector
    jne .no
    clc
    ret
.no:
    stc
    ret

; esi=源物理地址，edi=目标物理地址，ecx=字节数
pm_copy:
    cli
    lgdt [gdt_desc]
    mov eax, cr0
    or al, 1
    mov cr0, eax
    jmp dword 0x08:pm32
BITS 32
pm32:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    rep movsb
    jmp 0x18:pm16
BITS 16
pm16:
    mov eax, cr0
    and al, 0xfe
    mov cr0, eax
    jmp 0x0000:pm_back
pm_back:
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    sti
    ret

fail:
    mov si, msg
.l:
    lodsb
    test al, al
    jz .h
    mov dx, 0x3F8
    out dx, al
    jmp .l
.h:
    cli
    hlt
    jmp .h
msg: db 13, 10, "ISO boot error ", 0

BITS 32
pm_kernel:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esp, 0x90000
    cld
    jmp 0x10000

BITS 16
times 510 - ($ - $$) db 0
dw 0xAA55

; al=字符，保留全部寄存器
putc:
    push ax
    push dx
    mov dx, 0x3F8
    out dx, al
    pop dx
    pop ax
    ret

; ---------------- 512..2047 扩展区 ----------------
; 采集 E820 到 0x600(数量) / 0x610(每项 24 字节)，选择载荷基址到 0x504
e820_collect:
    mov dword [0x600], 0
    xor ebx, ebx
    mov di, 0x610
.eloop:
    xor ax, ax
    mov es, ax
    mov eax, 0xe820
    mov edx, 0x534d4150
    mov ecx, 24
    int 0x15
    jc .edone
    cmp eax, 0x534d4150
    jne .edone
    inc dword [0x600]
    add di, 24
    test ebx, ebx
    jz .edone
    cmp di, 0x610+64*24
    jb .eloop
.edone:
    mov dword [0x504], 0x08000000
    mov si, 0x610
    mov bp, [0x600]
    test bp, bp
    jz .sel_done
.sel:
    cmp dword [si+16], 1
    jne .next
    mov eax, [si]
    cmp dword [si+4], 0
    jne .next
    mov ecx, [si+8]
    cmp dword [si+12], 0
    je .len_ok
    mov ecx, 0xffffffff
.len_ok:
    cmp ecx, 0x4400000
    jb .next
    add eax, ecx
    jnc .noov
    mov eax, 0xffffffff
.noov:
    sub eax, 0x4000000
    and eax, 0xffe00000
    cmp eax, 0x4800000
    jbe .next
    cmp eax, [0x504]
    jbe .next
    mov [0x504], eax
.next:
    add si, 24
    dec bp
    jnz .sel
.sel_done:
    ret

align 4
; ---- 构建后由脚本写入的字段（魔数用于定位）----
img_lba:      dd 0x51A7B3C9
total_blocks: dw 0x7E57

align 4
dap:
    db 16, 0
dap_cnt:  dw 0
dap_off:  dw 0
dap_seg:  dw 0
dap_lba:  dd 0
          dd 0

align 8
gdt:
    dq 0
    dq 0x00cf9a000000ffff
    dq 0x00cf92000000ffff
    dq 0x00009a000000ffff
    dq 0x000092000000ffff
gdt_end:
gdt_desc:
    dw gdt_end - gdt - 1
    dd gdt

drive: db 0
mode:  db 0

times 2048 - ($ - $$) db 0