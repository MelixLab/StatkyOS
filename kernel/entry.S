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
.rept 66
    gate %n
    .set n,n+1
.endr
# SYSCALL does not switch stacks. Save user RSP without touching user
# memory, then build the same frame as an interrupt from ring 3.
# Single CPU only, with interrupts masked by IA32_FMASK on entry.
.global linux_entry
linux_entry:
    swapgs
    mov %rsp,%gs:0x10
    mov %gs:0x18,%rsp
    pushq $0x23
    pushq %gs:0x10
    push %r11
    pushq $0x3b
    push %rcx
    pushq $0
    pushq $49
    jmp common_ks
.global compat_entry
compat_entry:
    swapgs
    mov %rsp,%gs:0x10
    mov %gs:0x18,%rsp
    pushq $0x23
    pushq %gs:0x10
    pushq $0x202
    pushq $0x1b
    push %rcx
    pushq $0
    pushq $6
    jmp common_ks
common:
    # Interrupt/exception: swap to this CPU's kernel GS only when coming
    # from CPL3. CS sits 24 bytes above the stub's vector/error pair.
    testb $3,24(%rsp)
    jz common_ks
    swapgs
common_ks:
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
    call sched_retire_old
    # The 32-bit clients use flat segments. IRETQ restores CS and SS only;
    # a ring-0 DS/ES becomes unusable when returning to ring 3. Load the
    # user data descriptor (GDT index 4, RPL 3) before restoring RAX.
    # CS follows 15 registers, vector, error code and RIP.
    testb $3,144(%rsp)
    jnz 20f
    # CPL0 frames from hardware interrupts carry only RIP/CS/RFLAGS, but
    # IRETQ in long mode always pops RSP/SS too. Build a 5-slot IRET frame
    # over vector/error/ip/cs/flags below the original kernel RSP.
    mov 136(%rsp),%rax
    mov 144(%rsp),%rcx
    mov 152(%rsp),%rdx
    lea 160(%rsp),%r8
    mov %rax,120(%rsp)
    mov %rcx,128(%rsp)
    mov %rdx,136(%rsp)
    mov %r8,144(%rsp)
    movq $0x10,152(%rsp)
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
    iretq
20: mov $0x23,%eax
    mov %ax,%ds
    mov %ax,%es
    mov %ax,%fs
    cmpq $0x23,168(%rsp)
    jne .Lbad_user_frame
    mov 144(%rsp),%rax
    cmp $0x3b,%eax
    je 1f
    cmp $0x1b,%eax
    jne .Lbad_user_frame
1:  mov 136(%rsp),%rax
    cmp $0x10000,%rax
    jb .Lbad_user_frame
    mov %rax,%rdx
    shr $47,%rdx
    test %rdx,%rdx
    jnz .Lbad_user_frame
    mov 160(%rsp),%rax
    cmp $0x40000,%rax
    jb .Lbad_user_frame
    mov %rax,%rdx
    shr $47,%rdx
    test %rdx,%rdx
    jnz .Lbad_user_frame
    mov %gs:0x20,%rax
    mov %rax,%rdx
    shr $32,%rdx
    mov $0xc0000100,%ecx
    wrmsr
    swapgs
    jmp .Lrestore_regs
.Lbad_user_frame:
    mov %rsp,%rdi
    call bad_restore
    jmp .Lrestore_regs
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
.global sched_idle_switch
sched_idle_switch:
    mov %rdi,%rsp
    mov %esi,%edi
    xor %ebp,%ebp
    call sched_idle_main
1:  cli
    hlt
    jmp 1b
.section .rodata
.global emergency
emergency: .incbin "build/emergency.bin"

.balign 4
.global font
font: .incbin "build/rescue-font.bin"

# ---- AP bootstrap trampoline ------------------------------------------------
# Copied to physical 0x7000 and started with SIPI vector 0x07. Runs in real
# mode with CS base 0x7000, switches to flat 32-bit protected mode, then long
# mode using the already-present boot page tables at 0x8000. All absolute
# operands below are fixed addresses inside the copied page / mailbox area.
.section .rodata
.balign 16
.global ap_tramp_start, ap_tramp_end, ap_pm32, ap_lm64
ap_tramp_start:
.code16
    cli
    xor %ax,%ax
    mov %ax,%ds
    mov %ax,%es
    mov %ax,%ss
    mov $0x6800,%sp
    lgdt 0x77f0
    mov %cr0,%eax
    or $1,%eax
    mov %eax,%cr0
    ljmpl *0x77e0
ap_pm32:
.code32
    mov $0x10,%ax
    mov %ax,%ds
    mov %ax,%es
    mov %ax,%ss
    mov %cr4,%eax
    or $0x20,%eax
    mov %eax,%cr4
    mov $0x8000,%eax
    mov %eax,%cr3
    mov $0xc0000080,%ecx
    rdmsr
    or $0x100,%eax
    wrmsr
    mov %cr0,%eax
    or $0x80000001,%eax
    mov %eax,%cr0
    ljmp *0x77e8
ap_lm64:
.code64
    mov $0x20,%ax
    mov %ax,%ds
    mov %ax,%es
    mov %ax,%ss
    mov $0xfee00020,%edx
    mov (%rdx),%eax
    shr $24,%eax
    and $7,%eax
    mov %eax,%edi
    shl $12,%rax
    add $0x611000,%rax
    mov %rax,%rsp
    xor %ebp,%ebp
    movabs $ap_main,%rax
    call *%rax
1:  cli
    hlt
    jmp 1b
ap_tramp_end:
