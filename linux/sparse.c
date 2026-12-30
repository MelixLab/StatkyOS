// Touch only a handful of pages in a PIE larger than the physical pool.
static volatile unsigned char area[300*1024*1024];
static const char result[]="300 MiB PIE + 32 GiB sparse mmap OK\n";
static long call(long nr,long a,long b,long c){
    asm volatile("syscall":"+a"(nr):"D"(a),"S"(b),"d"(c):"rcx","r11","memory");
    return nr;
}
static long call4(long nr,long a,long b,long c,long d){
    register long arg asm("r10")=d;
    asm volatile("syscall":"+a"(nr):"D"(a),"S"(b),"d"(c),"r"(arg):"rcx","r11","memory");
    return nr;
}
static int startup_test(void){
    if(call(186,0,0,0)<=0 || call(186,0,0,0)!=call(39,0,0,0))return 40;
    // Exhaust the pool if close leaks anonymous backing objects.
    for(int i=0;i<24;i++){
        long fd=call(319,(long)"region",3,0);
        if(fd<3 || call(72,fd,3,0)!=2 || call(72,fd,1,0)!=1)return 41;
        long peer=call(72,fd,0,8);
        if(peer<8 || call(72,peer,1,0)!=0 || call(77,fd,4096,0))return 42;
        if(call(72,fd,1033,6) || call(3,fd,0,0) || call(72,peer,1034,0)!=6)return 43;
        if(call(77,peer,4095,0)!=-1 || call(77,peer,4097,0)!=-1 || call(3,peer,0,0))return 44;
    }
    if(call(84,(long)"/tmp",0,0)!=-16)return 45;
    long dir=call(2,(long)"/tmp",65536,0);
    long file=call4(257,dir,(long)"probe.tmp",66,0600);
    if(dir<3 || file<3 || call(1,file,(long)"a",1)!=1)return 46;
    if(call(263,dir,(long)"probe.tmp",0) || call4(257,dir,(long)"probe.tmp",0,0)!=-2)return 47;
    char byte=0;
    if(call4(17,file,(long)&byte,1,0)!=1 || byte!='a')return 48;
    if(call(3,file,0,0) || call(3,dir,0,0))return 49;
    long ignore[4]={1,0,0,0},old[4],mask=(1L<<8)|1,previous=0;
    if(call4(13,13,(long)ignore,(long)old,8) || old[0])return 23;
    if(call4(13,13,0,(long)old,8) || old[0]!=1)return 24;
    if(call4(13,9,(long)ignore,0,8)!=-22)return 25;
    if(call4(14,2,(long)&mask,0,8) || call4(14,2,0,(long)&previous,8) || previous!=1)return 26;
    char exe[6]={0};
    if(call(89,(long)"/proc/self/exe",(long)exe,5)!=5 ||
       exe[0]!='/' || exe[1]!='b' || exe[2]!='i' || exe[3]!='n' || exe[4]!='/')return 27;
    int word=0;
    long zero[2]={0,0};
    if(call4(202,(long)&word,128,0,(long)zero)!=-110)return 28;
    long tv[2],ts[2],zone=-1;
    if(call(96,(long)tv,(long)&zone,0) || zone || tv[0]<=0 || (unsigned long)tv[1]>=1000000)return 29;
    if(call(228,0,(long)ts,0) || ts[0]<tv[0] || (unsigned long)ts[1]>=1000000000)return 30;
    if(call(201,0,0,0)<ts[0])return 31;
    return 0;
}
static long reserve(long addr,long size,long prot,long flags){
    register long f asm("r10")=flags,fd asm("r8")=-1,off asm("r9")=0;
    long nr=9;
    asm volatile("syscall":"+a"(nr):"D"(addr),"S"(size),"d"(prot),"r"(f),"r"(fd),"r"(off):"rcx","r11","memory");
    return nr;
}
static int high_test(void){
    const long length=32L<<30;
    long base=reserve(0,length,0,0x4022);
    if(base<=0xffffffffL)return 10;
    long first=base+4096,last=base+length-4096;
    if(call(10,first,12288,3) || call(10,last,4096,3))return 11;
    volatile unsigned char *p=(void*)first,*q=(void*)last;
    if(*p || *q)return 12;
    *p=31;p[4096]=42;p[8192]=53;*q=64;
    // Check both fork and the clone flags used by glibc fork. The child
    // dirties the stack, two distant mappings and a lazy executable page.
    long parent=call(39,0,0,0);
    for(int round=0;round<2;round++){
        volatile int child_tid=0,marker=19;
        int status=-1;
        long pid=round?call4(56,0x1200011,0,0,(long)&child_tid):call(57,0,0,0);
        if(!pid){
            if(call(110,0,0,0)!=parent || call(39,0,0,0)==parent)return 71;
            if(round && child_tid!=call(186,0,0,0))return 72;
            if(marker!=19 || *p!=31 || *q!=64 || area[0])return 73;
            *p=1;*q=2;marker=3;area[0]=4;
            return 37+round;
        }
        if(pid<0)return 74;
        if(call4(61,pid,(long)&status,0,0)!=pid || status!=((37+round)<<8))return 75;
        if(child_tid || marker!=19 || *p!=31 || *q!=64 || area[0])return 76;
        if(call4(61,-1,(long)&status,1,0)!=-10)return 77;
    }
    long exec_pid=call(57,0,0,0);
    if(!exec_pid){
        // Build vectors at run time: ld-probe.so only forwards AT_ENTRY.
        const char *volatile args[3],*volatile env[2];
        args[0]="statbox.elf";args[1]="false";args[2]=0;
        env[0]="LANG=C";env[1]=0;
        if(call(59,(long)"/bin/not-found",(long)args,(long)env)!=-2)return 78;
        call(59,(long)"/bin/statbox.elf",(long)args,(long)env);
        return 79;
    }
    int exec_status=-1;
    if(exec_pid<0 || call4(61,exec_pid,(long)&exec_status,0,0)!=exec_pid || exec_status!=256)return 80;
    if(call(10,first,4096,1) || *p!=31 || *q!=64)return 13;
    if(call(11,first+4096,4096,0) || call(10,first,12288,3)!=-12)return 14;
    if(reserve(first+4096,4096,3,0x32)!=first+4096 || p[4096] || p[8192]!=53)return 15;
    if(call(10,last,4096,0) || call(10,last,4096,3) || *q!=64)return 16;
    if(call(28,last,4096,4) || *q!=0 || *p!=31)return 32;
    if(call(11,base,length,0))return 17;
    base=reserve(0,length,3,0x22);
    if(base<0 || *(volatile unsigned char*)(base+4096))return 18;
    if(call(11,base,length,0))return 19;
    base=reserve(0,4096,3,0x22);
    if(base<0)return 33;
    p=(void*)base;*p=123;
    if(call(10,base,4096,1) || call(28,base,4096,4) || *p!=0 || call(11,base,4096,0))return 34;
    return 0;
}
static int gui_child(void){
    long pid=call(57,0,0,0);
    if(pid<0)return 81;
    if(!pid){
        const char *volatile args[2],*volatile env[4];
        args[0]="xpaint.elf";args[1]=0;
        env[0]="HOME=/home/user";env[1]="DISPLAY=:0";env[2]="LANG=C";env[3]=0;
        call(59,(long)"/bin/xpaint.elf",(long)args,(long)env);
        return 82;
    }
    int status=0;
    if(call4(61,pid,(long)&status,0,0)!=pid)return 83;
    return status==9?0:84;
}
int main(int argc,char **argv){
    if(argc==2 && argv[1][0]=='g' && argv[1][1]=='u' && argv[1][2]=='i' && !argv[1][3])return gui_child();
    int err=startup_test();if(err)return err;
    err=high_test();if(err)return err;
    int word=1;
    if(call(202,(long)&word,129,1)!=0)return 20;
    if(call(202,(long)&word,128,0)!=-11)return 21;
    if(call(202,(long)&word+1,129,1)!=-22)return 22;
    for(unsigned i=0;i<sizeof area;i+=1024*1024){
        if(area[i])return 1;
        area[i]=i/1048576;
    }
    for(unsigned i=0;i<sizeof area;i+=1024*1024)
        if(area[i]!=(unsigned char)(i/1048576))return 2;
    long n=1;
    asm volatile("syscall":"+a"(n):"D"(1),"S"(result),"d"(sizeof result-1):"rcx","r11","memory");
    return n!=sizeof result-1;
}
