.section .entry,"ax"
.code64
.global _start64
_start64:
    mov $bss_start,%rdi
    mov $bss_end,%rcx
    sub %rdi,%rcx
    xor %eax,%eax
    rep stosb
    call kmain
1:  cli
    hlt
    jmp 1b

.section .rodata
.global kgdt
gdt32: .word 55
       .long kgdt

.text
.altmacro
.macro gate i
isr\i:
    .if (\i!=8 && \i!=10 && \i!=11 && \i!=12 && \i!=13 && \i!=14 && \i!=17 && \i!=21 && \i!=29 && \i!=30)
    pushq $0
    .endif
    pushq $\i
    jmp common
.section .rodata
    .quad isr\i
.text
.endm
.section .rodata
.global vectors
vectors:
.text
.set n,0
.rept 49
    gate %n
    .set n,n+1
.endr
# SYSCALL does not switch stacks. Save user RSP without touching user
# memory, then build the same frame as an interrupt from ring 3.
# Single CPU only, with interrupts masked by IA32_FMASK on entry.
.global linux_entry
linux_entry:
    mov %rsp,linux_user_rsp(%rip)
    mov linux_rsp0(%rip),%rsp
    pushq $0x23
    pushq linux_user_rsp(%rip)
    push %r11
    pushq $0x3b
    push %rcx
    pushq $0
    pushq $49
    jmp common
.global compat_entry
compat_entry:
    mov %rsp,linux_user_rsp(%rip)
    mov linux_rsp0(%rip),%rsp
    pushq $0x23
    pushq linux_user_rsp(%rip)
    pushq $0x202
    pushq $0x1b
    push %rcx
    pushq $0
    pushq $6
common:
    cld
    push %r15
    push %r14
    push %r13
    push %r12
    push %r11
    push %r10
    push %r9
    push %r8
    push %rdi
    push %rsi
    push %rbp
    push %rbx
    push %rdx
    push %rcx
    push %rax
    mov %rsp,%rdi
    call dispatch
    mov %rax,%rdi
    jmp restore
.global launch
launch:
    # Frame* in rdi
restore:
    mov %rdi,%rsp
    # The 32-bit clients use flat segments. IRETQ restores CS and SS only;
    # a ring-0 DS/ES becomes unusable when returning to ring 3. Load the
    # user data descriptor (GDT index 4, RPL 3) before restoring RAX.
    # CS follows 15 registers, vector, error code and RIP.
    testb $3,144(%rsp)
    jz .Lrestore_regs
    mov $0x23,%eax
    mov %ax,%ds
    mov %ax,%es
    mov %ax,%fs
    mov %ax,%gs
    cmpq $0,linux_fs_base(%rip)
    je .Lrestore_regs
    mov linux_fs_base(%rip),%rax
    mov %rax,%rdx
    shr $32,%rdx
    mov $0xc0000100,%ecx
    wrmsr
.Lrestore_regs:
    pop %rax
    pop %rcx
    pop %rdx
    pop %rbx
    pop %rbp
    pop %rsi
    pop %rdi
    pop %r8
    pop %r9
    pop %r10
    pop %r11
    pop %r12
    pop %r13
    pop %r14
    pop %r15
    add $16,%rsp
    iretq
.section .rodata
.global emergency
emergency: .incbin "build/emergency.bin"

.balign 4
.global font
font: .incbin "build/rescue-font.bin"
