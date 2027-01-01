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
    if(r!=49)return 1;
    I file=sys3(2,(I)"/lib/libstatky.so",0,0);
    if(file<0)return 2;
    register I flags asm("r10")=2;
    register I fd asm("r8")=file;
    register I offset asm("r9")=0;
    I addr=9;
    asm volatile("syscall" : "+a"(addr) : "D"(0L),"S"(4096L),"d"(1L),
                 "r"(flags),"r"(fd),"r"(offset) : "rcx","r11","memory");
    sys3(3,file,0,0);
    if(addr<0 || *(unsigned*)addr!=0x464c457f)return 3;
    if(sys3(11,addr,4096,0))return 4;
    sys3(1,1,(I)"mmap OK\n",8);
    return 0;
}
