// A Linux PIE executable with more BSS than the original native task slab.
typedef long I;
static volatile unsigned char arena[12*1024*1024];
extern int bridge(int,int);
static I call(I nr,I a,I b,I c){
    asm volatile("syscall":"+a"(nr):"D"(a),"S"(b),"d"(c):"rcx","r11","memory");
    return nr;
}
static I call4(I nr,I a,I b,I c,I fourth){
    register I arg asm("r10")=fourth;
    asm volatile("syscall":"+a"(nr):"D"(a),"S"(b),"d"(c),"r"(arg):"rcx","r11","memory");
    return nr;
}
int main(void){
    if(bridge(19,23)!=42)return 1;
    for(unsigned i=0;i<sizeof arena;i+=4096){
        if(arena[i])return 2;
        arena[i]=i/4096+1;
    }
    I old=call(12,0,0,0),top=old+6*1024*1024;
    if(call(12,top,0,0)!=top)return 3;
    for(I a=old;a<top;a+=4096)*(volatile unsigned char*)a=77;
    if(call(12,old,0,0)!=old || call(12,top,0,0)!=top)return 4;
    for(I a=old;a<top;a+=4096)if(*(volatile unsigned char*)a)return 5;
    if(call(12,old,0,0)!=old)return 6;
    for(unsigned i=0;i<sizeof arena;i+=4096)
        if(arena[i]!=(unsigned char)(i/4096+1))return 7;
    I dir=call(2,(I)"/lib",65536,0);
    if(dir<0)return 8;
    I file=call4(257,dir,(I)"./libstatky.so",0,0);
    if(file<0)return 9;
    I st[18],at[18];
    if(call(5,file,(I)st,0) || call4(262,dir,(I)"libstatky.so",(I)at,0))return 10;
    if(st[1]!=at[1] || st[6]<=0 || st[6]!=at[6])return 11;
    if(call4(262,file,(I)"",(I)at,4096) || at[1]!=st[1])return 12;
    if(call4(257,dir,(I)"../../System/Apps/Atlas.stx",0,0)!=-2)return 13;
    if(call(21,(I)"/bin/large.elf",4,0) || call(21,(I)"/bin/large.elf",2,0)!=-30)return 14;
    unsigned char magic[4]={0};
    I vec[]={ (I)magic,1,0,0,(I)(magic+1),3 };
    if(call(19,file,(I)vec,3)!=4 || magic[0]!=127 || magic[1]!='E' ||
       magic[2]!='L' || magic[3]!='F' || call(8,file,0,1)!=4)return 17;
    if(call4(295,file,(I)vec,1,1)!=1 || magic[0]!='E' || call(8,file,0,1)!=4)return 18;
    if(call(19,file,0,0) || call(19,file,0,1025)!=-22 || call(19,file,0,1)!=-14)return 19;
    vec[4]=0;
    if(call(19,file,(I)vec,3)!=1 || call(8,file,0,1)!=5)return 20;
    if(call4(295,file,(I)vec,1,st[6])!=0)return 21;
    if(call(3,file,0,0) || call(3,dir,0,0))return 15;
    if(call4(257,dir,(I)"libstatky.so",0,0)!=-9)return 16;
    const char message[]="PIE + nested libs + 12 MiB BSS + 6 MiB brk + openat/stat OK + readv/preadv OK\n";
    call(1,1,(I)message,sizeof message-1);
    return 0;
}
