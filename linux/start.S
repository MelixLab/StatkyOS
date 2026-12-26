# Standard x86-64 Linux process entry. No Statky headers or calls.
.global _start
.text
_start:
    # Exercise the baseline SSE2 instructions used by Linux x86-64 compilers.
    pxor %xmm0,%xmm0
    mov (%rsp),%rdi
    lea 8(%rsp),%rsi
    call main
    mov %eax,%edi
    mov $60,%eax
    syscall
    ud2
