// Linux x86-64 ABI checks for credentials, session isolation and spawn.
typedef long I;
static I sc(I nr,I a,I b,I c,I d){
    register I r10 asm("r10")=d;
    asm volatile("syscall":"+a"(nr):"D"(a),"S"(b),"d"(c),"r"(r10):"rcx","r11","memory");
    return nr;
}
static int write_file(const char *path,const char *text,I n){
    I fd=sc(2,(I)path,1,0,0);
    if(fd<0)return (int)fd;
    I result=sc(1,fd,(I)text,n,0);
    sc(3,fd,0,0,0);
    return (int)result;
}
static int check_ids(void){
    if(sc(102,0,0,0,0)!=65534 || sc(104,0,0,0,0)!=65534)return 11;
    if(write_file("/proc/self/uid_map","0 0 1",5)!=-1)return 12;
    if(write_file("/proc/self/gid_map","5 1000 1",8)!=-1)return 13;
    if(write_file("/proc/self/setgroups","deny",4)!=4)return 14;
    if(write_file("/proc/self/uid_map","7 1000 1",8)!=8)return 15;
    if(write_file("/proc/self/gid_map","5 1000 1",8)!=8)return 16;
    if(sc(102,0,0,0,0)!=7 || sc(104,0,0,0,0)!=5)return 17;
    if(write_file("/proc/self/uid_map","8 1000 1",8)!=-1)return 18;
    I pid=sc(39,0,0,0,0);
    if(sc(112,0,0,0,0)!=pid || sc(124,0,0,0,0)!=pid || sc(112,0,0,0,0)!=-1)return 19;
    I dir=sc(2,(I)"/proc/",65536,0,0);
    I tasks=sc(257,dir,(I)"self/task",65536,0);
    char buf[192];
    if(tasks<3 || sc(217,tasks,(I)buf,sizeof buf,0)<=0)return 20;
    return 0;
}
static char child_stack[32768] __attribute__((aligned(16)));
static volatile I mark;
static const char *args[]={"statbox","false",0};
static const char *env[]={"LANG=C",0};
__attribute__((used,noreturn)) static void child(void){
    mark=99;
    sc(59,(I)"/bin/statbox.elf",(I)args,(I)env,0);
    sc(60,54,0,0,0);
    __builtin_unreachable();
}
int main(void){
    I sid=sc(124,0,0,0,0);
    int pair[2];
    if(sc(53,1,1,0,(I)pair))return 28;
    I pid=sc(56,0x10000011,0,0,0);
    if(!pid){
        sc(3,pair[0],0,0,0);
        int code=check_ids();
        if(sc(1,pair[1],(I)"child",5,0)!=5)return 29;
        return code;
    }
    if(pid<0)return 30;
    sc(3,pair[1],0,0,0);
    char data[5];
    if(sc(0,pair[0],(I)data,sizeof data,0)!=5 || data[0]!='c' || data[4]!='d')return 31;
    if(sc(0,pair[0],(I)data,sizeof data,0)!=0)return 32;
    int status=-1;
    if(pid<0 || sc(61,pid,(I)&status,0,0)!=pid)return 21;
    if(status)return status>>8?status>>8:22;
    if(sc(102,0,0,0,0)!=1000 || sid!=sc(124,0,0,0,0))return 23;
    I a=sc(2,(I)"/tmp/lock",66,0600,0),b=sc(2,(I)"/tmp/lock",2,0,0);
    if(a<0 || b<0 || sc(73,a,2,0,0) || sc(73,b,6,0,0)!=-11)return 24;
    if(sc(73,a,8,0,0) || sc(73,b,6,0,0))return 25;
    pid=56;
    asm volatile("syscall; test %%rax,%%rax; jnz 1f; call child; ud2; 1:"
        :"+a"(pid):"D"(0x4111L),"S"(child_stack+sizeof child_stack):"rcx","r11","memory","cc");
    if(pid<0 || mark!=99)return 26;
    if(sc(61,pid,(I)&status,0,0)!=pid || status!=256)return 27;
    return 0;
}
