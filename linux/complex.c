// Freestanding x86-64 Linux syscall coverage probe for the compatibility
// layer: time, sleep, randomness, pipes, dup/fcntl, poll, special devices,
// statx/statfs, rlimits, affinity, cwd/chdir, readlink, mremap and futex.
typedef long I;
typedef unsigned long U;
static I sys6(I n,I a,I b,I c,I d,I e,I f){
    register I r10 asm("r10")=d;
    register I r8 asm("r8")=e;
    register I r9 asm("r9")=f;
    asm volatile("syscall":"+a"(n):"D"(a),"S"(b),"d"(c),"r"(r10),"r"(r8),"r"(r9):"rcx","r11","memory");
    return n;
}
static I sys3(I n,I a,I b,I c){return sys6(n,a,b,c,0,0,0);}
static void say(const char *s){I n=0;while(s[n])n++;sys3(1,1,(I)s,n);}
static int eq(const char *a,const char *b){
    while(*a && *a==*b){a++;b++;}
    return *a==*b;
}
int main(void){
    // identity
    if(sys3(39,0,0,0)<=0 || sys3(110,0,0,0)<=0 || sys3(186,0,0,0)<=0)return 1;
    // clocks and nanosleep
    I ts[2],ts2[2],tv[2];
    if(sys3(228,1,(I)ts,0))return 2;                         // clock_gettime MONOTONIC
    if(sys3(228,0,(I)ts2,0))return 3;                        // REALTIME
    if(sys3(96,(I)tv,0,0))return 4;                          // gettimeofday
    I t0=sys3(201,0,0,0);if(t0<=0)return 5;                  // time
    if(sys3(35,(I)(I[]){0,30000000},0,0))return 6;           // nanosleep 30ms
    I tn[2];if(sys3(228,1,(I)tn,0))return 7;
    I ms=(tn[0]-ts[0])*1000+(tn[1]-ts[1])/1000000;
    if(ms<15)return 8;
    // getrandom
    unsigned char rnd[16];for(int k=0;k<16;k++)rnd[k]=0;
    I gr=sys3(318,(I)rnd,16,0);
    if(gr!=16)return 109;
    int nz=0;for(int k=0;k<16;k++)nz|=rnd[k];if(!nz)return 10;
    // pipe2 + dup + fcntl + poll
    int pp[2];if(sys3(293,(I)pp,0,0))return 11;
    I wr=sys3(1,pp[1],(I)"abc",3);
    if(wr!=3)return 112;
    I dupd=sys3(32,pp[0],0,0);if(dupd<0)return 13;
    if(sys3(3,pp[0],0,0))return 14;
    I fl=sys3(72,dupd,3,0);if(fl<0)return 15;
    if(sys3(72,dupd,4,2048))return 16;
    if(!(sys3(72,dupd,3,0)&2048))return 17;
    struct { int fd; short ev, re; } pfd={ (int)dupd,1,0 };
    if(sys3(7,(I)&pfd,1,100)!=1 || !(pfd.re&1))return 18;
    char pb[8];if(sys3(0,dupd,(I)pb,8)!=3 || pb[0]!='a' || pb[2]!='c')return 19;
    if(sys3(7,(I)&pfd,1,0)!=0)return 20;                      // empty pipe, zero timeout
    if(sys3(3,dupd,0,0)||sys3(3,pp[1],0,0))return 21;
    // special devices
    I fd=sys3(2,(I)"/dev/null",2,0);if(fd<0)return 22;
    if(sys3(1,fd,(I)"x",1)!=1 || sys3(0,fd,(I)pb,4)!=0)return 23;
    sys3(3,fd,0,0);
    fd=sys3(2,(I)"/dev/zero",0,0);if(fd<0)return 24;
    for(int k=0;k<4;k++)pb[k]=9;
    if(sys3(0,fd,(I)pb,4)!=4 || pb[0]||pb[3])return 25;
    sys3(3,fd,0,0);
    fd=sys3(2,(I)"/dev/urandom",0,0);if(fd<0)return 26;
    if(sys3(0,fd,(I)rnd,8)!=8)return 27;
    sys3(3,fd,0,0);
    // statx / statfs / access / readlink
    unsigned char sx[256];for(int k=0;k<256;k++)sx[k]=0;
    if(sys6(332,-100,(I)"/bin/complex.elf",0,0x7ff,(I)sx,0))return 28;
    if(!(*(unsigned*)sx&0x7ff) || *(U*)(sx+40)<64)return 29;
    unsigned long sf[16];for(int k=0;k<16;k++)sf[k]=0;
    if(sys3(137,(I)"/",(I)sf,0))return 30;
    if(!sf[1])return 31;
    if(sys3(21,(I)"/bin/complex.elf",4,0))return 32;
    char lb[64];I ln=sys3(89,(I)"/proc/self/exe",(I)lb,63);
    if(ln<=0)return 33;lb[ln]=0;
    int has=0;for(I k=0;k+11<=ln;k++){int j=0;while(j<11 && lb[k+j]=="complex.elf"[j])j++;if(j==11){has=1;break;}}
    if(!has)return 34;
    // sysinfo / rlimit / affinity
    unsigned char si[112];for(int k=0;k<112;k++)si[k]=0;
    if(sys3(99,(I)si,0,0))return 35;
    if(*(U*)(si+32)==0 || *(I*)si<0)return 36;
    U lim[2];if(sys3(97,7,(I)lim,0))return 37;
    if(lim[0]!=1024 || lim[1]!=1024)return 38;
    lim[0]=lim[1]=0;
    if(sys6(302,0,7,0,(I)lim,0,0))return 39;
    if(!lim[0] || lim[0]==~0ul)return 40;
    U mask=0;if(sys3(204,0,8,(I)&mask)!=8 || !(mask&1))return 41;
    if(sys3(24,0,0,0))return 42;                             // sched_yield
    // cwd / chdir / openat relative to cwd
    char cw[64];if(sys3(79,(I)cw,64,0)<=0 || !eq(cw,"/"))return 43;
    if(sys3(80,(I)"/bin",0,0))return 44;
    if(sys3(79,(I)cw,64,0)<=0 || !eq(cw,"/bin"))return 45;
    I cf=sys6(257,-100,(I)"complex.elf",0,0,0,0);
    if(cf<0)return 46;sys3(3,cf,0,0);
    if(sys3(80,(I)"/",0,0))return 47;
    // mremap grow (in place or moved) preserves data
    I m=sys6(9,0,4096,3,34,-1,0);
    if(m<=0)return 48;
    volatile unsigned char *mp=(void*)m;mp[0]=0x5a;mp[4095]=0xa5;
    I m2=sys6(25,m,4096,8192,1,0,0);
    if(m2<=0)return 49;
    mp=(void*)m2;
    if(mp[0]!=0x5a || mp[4095]!=0xa5)return 50;
    mp[4096]=0x3c;if(mp[4096]!=0x3c)return 51;
    if(sys3(11,m2,8192,0))return 52;
    // signal/futex no-op surface
    if(sys6(13,10,0,0,8,0,0))return 53;
    I fv=0;if(sys6(202,(I)&fv,129,1,0,0,0))return 54;
    say("Linux complex syscalls OK\n");
    return 0;
}
