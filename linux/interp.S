# Test-only ELF interpreter. The main PIE has no runtime relocation needs.
.global _start
.text
_start:
    mov (%rsp),%rcx
    lea 16(%rsp,%rcx,8),%rsi
    # Skip envp, including its terminating null, before reading auxv.
0:
    cmpq $0,(%rsi)
    lea 8(%rsi),%rsi
    jne 0b
    xor %eax,%eax
    xor %edi,%edi
1:
    mov (%rsi),%rdx
    test %rdx,%rdx
    jz 2f
    cmp $7,%rdx
    cmove 8(%rsi),%rdi
    cmp $9,%rdx
    cmove 8(%rsi),%rax
    add $16,%rsi
    jmp 1b
2:
    test %rdi,%rdi
    jz 3f
    cmpl $0x464c457f,(%rdi)
    jne 3f
    test %rax,%rax
    jz 3f
    jmp *%rax
3:
    mov $60,%eax
    mov $42,%edi
    syscall
