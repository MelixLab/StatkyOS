// Dynamically linked test: calls into libstatky.so through the PLT/GOT that
// the kernel dynamic linker (kernel/loader.c) resolves, then writes the
// result with a raw Linux write syscall and exits with Linux exit_group.
typedef long I;
static I sys3(I n, I a, I b, I c) {
    asm volatile("syscall" : "+a"(n) : "D"(a), "S"(b), "d"(c) : "rcx", "r11", "memory");
    return n;
}
extern int lib_add(int, int);
extern int lib_mul(int, int);

int main(void) {
    char msg[4] = { 'd', 'y', 'n', '\n' };
    sys3(1, 1, (I)msg, 4);
    int r = lib_add(3, 4) + lib_mul(6, 7);   // 7 + 42 = 49
    char out[4] = { '0' + r / 10, '0' + r % 10, '\n', 0 };
    sys3(1, 1, (I)out, 3);
    return 0;
}
