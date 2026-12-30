// Linux thread + futex ABI test: clone(CLONE_VM|CLONE_THREAD) and the futex
// operations used by glibc/Chrome (WAIT, WAKE, BITSET variants, WAKE_OP).
typedef long I;
static I sc6(I nr,I a,I b,I c,I d,I e,I f){
    register I r10 asm("r10")=d,r8 asm("r8")=e,r9 asm("r9")=f;
    asm volatile("syscall":"+a"(nr):"D"(a),"S"(b),"d"(c),"r"(r10),"r"(r8),"r"(r9):"rcx","r11","memory");
    return nr;
}
static void exit_thread(I code){sc6(60,code,0,0,0,0,0);for(;;);}
static volatile unsigned word,otherword,word2;
static char stack1[65536] __attribute__((aligned(16)));
static char stack2[65536] __attribute__((aligned(16)));
static char stack3[65536] __attribute__((aligned(16)));
static I spawn(void *top){
    I flags=0x100|0x200|0x400|0x800|0x10000|0x40000;
    return sc6(56,flags,(I)top,0,0,0,0);
}
static I futex(I *u,I op,I val,I timeout,I *u2,I val3){
    return sc6(202,(I)u,op,val,timeout,(I)u2,val3);
}
int main(void){
    // 1. Blocking WAIT is woken by another thread.
    word=0;
    I r=spawn(stack1+sizeof stack1);
    if(r==0){
        word=42;
        futex((I*)&word,1,1,0,0,0);
        exit_thread(0);
    }
    if(r<0)return 10;
    while(word==0){
        I rc=futex((I*)&word,0,0,0,0,0);
        if(rc && rc!=-11)return 11;
    }
    if(word!=42)return 12;
    // 2. Value mismatch returns EAGAIN without sleeping.
    if(futex((I*)&word,0,7,0,0,0)!=-11)return 20;
    // 3. Zero/relative timeout on an unchanged word returns ETIMEDOUT.
    word=0;
    I ts[2]={0,50000000};
    if(futex((I*)&word,0,0,(I)ts,0,0)!=-110)return 30;
    // 4. WAIT_BITSET/WAKE_BITSET with a matching private bitset.
    word=0;
    r=spawn(stack2+sizeof stack2);
    if(r==0){
        word=7;
        futex((I*)&word,10|128,1,0,0,0x2);
        exit_thread(0);
    }
    if(r<0)return 40;
    if(futex((I*)&word,9|128,0,0,0,0x2)!=0)return 41;
    if(word!=7)return 42;
    // 5. WAKE_OP atomically adds to uaddr2 and wakes it when old==cmparg.
    word2=5;otherword=0;
    r=spawn(stack3+sizeof stack3);
    if(r==0){
        I val3=(1u<<28)|(0u<<24)|(1u<<12)|5u; // ADD 1, compare EQ 5
        futex((I*)&otherword,5|128,1,1,(I*)&word2,val3);
        exit_thread(0);
    }
    if(r<0)return 50;
    if(futex((I*)&word2,0,5,0,0,0)!=0)return 51;
    if(word2!=6)return 52;
    static const char ok[]="FUTEX OK\n";
    sc6(1,1,(I)ok,sizeof ok-1,0,0,0);
    return 0;
}