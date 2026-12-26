# Standalone Linux syscall smoke test. Also runs on x86-64 Linux.
.global _start
.text
_start:
    cmpq $1,(%rsp)
    je check_tls
    cmpq $2,(%rsp)
    jne fail
    mov 16(%rsp),%rax
    cmpw $0x6b6f,(%rax)
    jne fail
check_tls:
    mov $158,%eax
    mov $0x1002,%edi
    mov $tls,%esi
    syscall
    test %rax,%rax
    jne fail
    mov $73,%eax
    movd %eax,%xmm1
    mov $256,%ebp
again:
    mov $39,%eax
    syscall
    test %rax,%rax
    jle fail
    dec %ebp
    jnz again
    movd %xmm1,%edx
    cmp %fs:0,%edx
    jne fail
    mov $1,%eax
    mov $1,%edi
    mov $message,%esi
    mov $length,%edx
    syscall
    cmp $length,%rax
    jne fail
    xor %edi,%edi
    jmp done
fail:
    mov $1,%edi
done:
    mov $60,%eax
    syscall
.section .rodata
message: .ascii "Linux ELF: TLS and SSE2 OK\n"
.set length, . - message
.data
tls: .long 73
