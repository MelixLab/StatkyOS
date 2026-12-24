#include "drivers.h"
enum { VIDEO=1, INPUT=2, CLIENT=4, MANAGE=8, FILES=16, SUPERVISE=32, COUNT=8 };
typedef struct {
    u32 edi,esi,ebp,sp,ebx,edx,ecx,eax,vector,error,ip,cs,flags,usp,ss;
} Frame;
typedef struct {
    u32 dir[1024],table[1024];
    u8 stack[16384];
    Frame *saved;
    unsigned caps,alive,sleeping;
} __attribute__((aligned(4096))) Task;
static Task tasks[COUNT];
static unsigned current,tests,paging,instance;


static u32 tss[26];
static unsigned long long gdt[]={0,0xcf9a000000ffffULL,0xcf92000000ffffULL,
    0xcffa000000ffffULL,0xcff2000000ffffULL,0};
static u32 idt[256][2];
extern u32 vectors[];

extern void launch(Frame *) __attribute__((noreturn));
struct descriptor {u16 limit;u32 base;} __attribute__((packed));
static void tables(void){
    tss[2]=16;tss[25]=sizeof(tss)<<16;
    u32 addr=(u32)tss;
    gdt[5]=103ULL|((unsigned long long)(addr&0xffffff)<<16)|
        (0x89ULL<<40)|((unsigned long long)(addr>>24)<<56);
    struct descriptor gd={sizeof(gdt)-1,(u32)gdt},id={sizeof(idt)-1,(u32)idt};
    for(int i=0;i<=48;i++){
        idt[i][0]=0x80000|(vectors[i]&65535);
        idt[i][1]=(vectors[i]&0xffff0000)|(i==48?0xee00:0x8e00);
    }
    asm volatile("lgdt %0; lidt %1; ltr %%ax"::"m"(gd),"m"(id),"a"(40):"memory");
}
static void copy(void *d,const void *s,unsigned n){
    asm volatile("rep movsb":"+D"(d),"+S"(s),"+c"(n)::"memory");
}
static Stats stats;
static unsigned heartbeat[5],pending[5],attempts[5],restartTime[5];
static unsigned events[4][64],head[4],tail[4],request;
static u32 stamp,elapsed[5],period,idle;
static u32 clock_now(void){
    u32 lo,hi;asm volatile("rdtsc":"=a"(lo),"=d"(hi));return (hi<<22)|(lo>>10);
}
static void charge(void){
    unsigned now=clock_now();
    if(current<5)elapsed[current]+=now-stamp;
    stamp=now;
}
static void sample(void){
    unsigned now=clock_now(),dt=now-period;
    if(!dt)return;
    stats.idleCPU=idle>=dt?100:idle*100u/dt;
    stats.cpu=100-stats.idleCPU;
    for(int i=0;i<5;i++){
        stats.proc[i].cpu=elapsed[i]*100u/dt;
        elapsed[i]=0;
    }
    period=now;idle=0;
}
static void create(unsigned i,unsigned caps,const u8 *image,unsigned bytes){
    Task *p=tasks+i;
    unsigned phys=(i>=6?i+7:i+1)*SIZE;
    unsigned dst=phys;
    if(bytes>SIZE-0x20000)panic("Image too large");
    if(paging){
        // Reload from a different task through a temporary supervisor mapping.
        dst=0x3000000;
        tasks[current].dir[12]=phys|0x83;
        asm volatile("invlpg (%0)"::"r"(dst):"memory");
    }
    for(unsigned j=0;j<SIZE;j+=4)*(volatile u32*)(dst+j)=0;
    p->dir[0]=0x83;
    p->dir[BASE>>22]=(u32)p->table|7;
    for(unsigned j=0;j<1024;j++)p->table[j]=j==992?0:(phys+j*4096)|7;
    p->dir[video.base>>22]=video.base|0x9b;
    if(!i){
        p->dir[CANVAS>>22]=0x1c00000|0x87;
        p->dir[BACK>>22]=0x2000000|0x87;
        p->dir[TM>>22]=0x2400000|0x85;
        p->dir[ATLAS>>22]=0x2c00000|0x85;
        p->dir[PAD>>22]=0x2800000|0x85;
    }else if(i<=3)p->dir[9+i-1]=(8+i)*SIZE|0x83;
    Frame *f=(Frame*)(p->stack+sizeof p->stack)-1;
    for(unsigned j=0;j<sizeof *f;j++)((u8*)f)[j]=0;
    if(image){copy((void*)dst,image,bytes);p->table[0]&=~2u;f->ip=BASE;}
    else{
        const char *names[]={"/System/Apps/Prism.exe","/System/Apps/Pulse.exe","/System/Apps/Memo.exe","/System/Apps/Atlas.exe","/System/Apps/Beacon.exe"};
        f->ip=load_pe(names[i],dst,BASE,0x3e0000,p->table);
        if(i<4)head[i]=tail[i]=0;
        heartbeat[i]=ticks;pending[i]=0;
        stats.proc[i]=(Process){1,0,0,0,i?4092:12284,0,++instance};
    }
    if(dst!=phys){
        tasks[current].dir[12]=0;
        asm volatile("invlpg (%0)"::"r"(dst):"memory");
    }
    f->cs=27;f->ss=35;f->usp=BASE+SIZE-4;f->flags=0x202;
    p->saved=f;p->caps=caps;p->alive=1;p->sleeping=0;
}
static Frame *activate(unsigned i){
    current=i;
    Task *p=tasks+i;
    if(i<5)stats.proc[i].runs++;
    tss[1]=(u32)(p->stack+sizeof p->stack);
    asm volatile("mov %0,%%cr3"::"r"(p->dir):"memory");
    stamp=clock_now();
    return p->saved;
}
static Frame *schedule(void){
    charge();
    for(;;){
        for(unsigned d=1;d<=COUNT;d++){
            unsigned i=(current+d)%COUNT;
            if(tasks[i].alive && !tasks[i].sleeping && (i>=5 || !stats.proc[i].paused))return activate(i);
        }
        unsigned before=clock_now();
        asm volatile("sti; hlt; cli":::"memory");
        idle+=clock_now()-before;stats.idleRuns++;
    }
}
static int valid(unsigned a,unsigned n,int write){
    if(a<BASE || n>SIZE || a>BASE+SIZE-n)return 0;
    for(unsigned j=(a-BASE)>>12;j<=(a-BASE+n-1)>>12;j++){
        unsigned mask=write?7:5;
        if((tasks[current].table[j]&mask)!=mask)return 0;
    }
    return 1;
}
static int syscall(Task *p,unsigned op,u32 a){
    unsigned caps=p->caps;
    switch(op){
    case TIME:return ticks;
    case POINTER:if(caps&INPUT)return input.pointer();break;
    case KEY:if(caps&INPUT)return input.key();break;
    case PRESENT:{
        if(!(caps&VIDEO) || !valid(a,sizeof(Rect),0))break;
        Rect *r=(Rect*)a;
        if(r->x>=WIDTH || r->y>=HEIGHT || r->w>WIDTH-r->x || r->h>HEIGHT-r->y)break;
        video.paint((void*)CANVAS,r);
        stats.blits+=r->w*r->h/1024;
        if(!stats.frames++)logline("Desktop frame");
        stats.proc[0].updates++;return 0;
    }
    case POST:{
        unsigned i=(a>>28)&3;
        if(!(caps&INPUT) || !i || i>3 || !tasks[i].alive || stats.proc[i].paused)break;
        if(((tail[i]+1)&63)==head[i])break;
        if(!pending[i]){pending[i]=1;heartbeat[i]=ticks;}
        events[i][tail[i]]=a&0x8fffffff;tail[i]=(tail[i]+1)&63;
        stats.events++;tasks[i].sleeping=0;return 0;
    }
    case EVENT:
        if(!(caps&CLIENT))break;
        if(head[current]==tail[current])return 0;
        {unsigned e=events[current][head[current]];head[current]=(head[current]+1)&63;return e;}
    case COMMIT:{
        if(!(caps&CLIENT))break;
        unsigned n=(current==1?TW*TH:current==2?NW*NH:FW*FH)*4;
        if(!valid(a,n,0))break;
        copy((void*)((8+current)*SIZE),(void*)a,n);
        if(current==2 && stats.proc[2].updates==1)logline("Notes IPC");
        heartbeat[current]=ticks;pending[current]=0;stats.late&=~(1u<<current);
        stats.proc[current].updates++;tasks[0].sleeping=0;
        return 0;
    }
    case RECOVER:{
        if(!(caps&SUPERVISE) || a>3 || !(stats.failed&(1u<<a) || stats.late&(1u<<a)))break;
        if(ticks-restartTime[a]>3000)attempts[a]=0;
        if(attempts[a]>=2){
            if(!a)panic("COMPOSITOR RESTART LIMIT");
            tasks[a].alive=stats.proc[a].alive=0;stats.late&=~(1u<<a);stats.failed&=~(1u<<a);
            break;
        }
        restartTime[a]=ticks;attempts[a]++;
        logline("Beacon restarting service");
        create(a,tasks[a].caps,0,0);
        stats.failed&=~(1u<<a);stats.late&=~(1u<<a);
        stats.recoveries++;stats.lastRecovery=a;return 0;
    }
    case QUERY:
        if(!current){heartbeat[0]=ticks;stats.late&=~1u;}
        if(current>=5 || !valid(a,sizeof stats,1))break;
        stats.sectors=sectors;stats.uptime=ticks;stats.checks=tests;stats.absolute=input.absolute;
        copy((void*)a,&stats,sizeof stats);return 0;
    case FSSTAT:{
        if(!(caps&FILES) || !valid(a,sizeof(FsReq),1))break;
        FsReq *r=(FsReq*)a;
        if(r->vol>1)break;
        r->result=fs_stat(r->vol,&r->volume);
        r->inode=0;r->parent=0;
        return 0;
    }
    case FSTABLE:{
        if(!(caps&FILES) || !valid(a,sizeof(FsReq),1))break;
        FsReq *r=(FsReq*)a;
        if(r->vol>1)break;
        r->result=fs_table(r->vol,r->parent,r);
        return 0;
    }
    case FSREAD:{
        if(!(caps&FILES) || !valid(a,sizeof(FsReq),1))break;
        FsReq *r=(FsReq*)a;
        if(r->vol>1)break;
        r->result=fs_read(r->vol,r->inode,r->data,sizeof r->data);
        if(r->result>0)r->size=r->result;
        return 0;
    }
    case FSWRITE:{
        if(!(caps&FILES) || !valid(a,sizeof(FsReq),0))break;
        FsReq *r=(FsReq*)a;
        if(r->vol>1 || r->size>sizeof r->data)break;
        r->result=fs_write(r->vol,r->inode,r->data,r->size);
        return 0;
    }
    case FSMKDIR:{
        if(!(caps&FILES) || !valid(a,sizeof(FsReq),0))break;
        FsReq *r=(FsReq*)a;
        if(r->vol>1)break;
        r->name[27]=0;
        r->result=fs_create(r->vol,r->parent,r->name,r->type==FS_DIR?2:1);
        return 0;
    }
    case FSDELETE:{
        if(!(caps&FILES) || !valid(a,sizeof(FsReq),0))break;
        FsReq *r=(FsReq*)a;
        if(r->vol>1)break;
        r->result=fs_delete(r->vol,r->inode);
        return 0;
    }
    case FSRENAME:{
        if(!(caps&FILES) || !valid(a,sizeof(FsReq),0))break;
        FsReq *r=(FsReq*)a;
        if(r->vol>1)break;
        r->name[27]=0;
        r->result=fs_rename(r->vol,r->inode,r->name);
        return 0;
    }
    case LAUNCH:
        if((caps&FILES) && a>=1 && a<=3){request=a;return 0;}
        break;
    case REQUEST:
        if(!current){unsigned n=request;request=0;return n;}
        break;
    case CONTROL:{
        unsigned i=(a>>8)&255,action=a&255,expected=a>>16;
        if(i>=5)break;
        // Prism may only launch stopped desktop applications.
        if(!(caps&MANAGE) && !(current==0 && action==START && i>=1 && i<=3))break;
        Process *q=stats.proc+i;
        if(action==START){
            if(tasks[i].alive)break;
            stats.failed&=~(1u<<i);stats.late&=~(1u<<i);attempts[i]=0;
            create(i,tasks[i].caps,0,0);
            if(i==2)logline("Notes restarted");
            return 0;
        }
        if(!tasks[i].alive || expected!=(q->instance&65535))break;
        if(action==STOP){
            const char *reason[]={"Prism stopped","Pulse stopped","Notes stopped","Atlas stopped","Beacon stopped"};
            logline(reason[i]);
            tasks[i].alive=q->alive=q->paused=pending[i]=0;
            stats.late&=~(1u<<i);stats.failed&=~(1u<<i);
            if(!i){stats.failed|=1;heartbeat[0]=ticks;}
            if(request==i)request=0;
            return 0;
        }
        if((action==PAUSE || action==RESUME) && (i==2 || i==3)){
            q->paused=action==PAUSE;heartbeat[i]=ticks;stats.late&=~(1u<<i);
            if(i==2)logline(q->paused?"Notes paused":"Notes resumed");
            else logline(q->paused?"Atlas paused":"Atlas resumed");
            return 0;
        }
        break;
    }
    case WAIT:
        // An input IRQ can preempt a client between its last EVENT and WAIT.
        p->sleeping=!(caps&CLIENT) || head[current]==tail[current];
        if(current==4)heartbeat[4]=ticks;
        return 0;
    case EXIT:p->alive=0;if(current<5)stats.proc[current].alive=0;return 0;
    }
    return -1;
}
Frame *dispatch(Frame *f){
    unsigned v=f->vector;
    if(v==2 || v==18)fatal(v==2?"NON-MASKABLE INTERRUPT":"MACHINE CHECK",v,f->error,f->ip,0,current);
    if(v>=32 && v<48){
        irq(v-32);
        if(v==32){
            if(f->cs&3)charge();
            if(ticks%100==0)sample();
            tasks[0].sleeping=0;
            if(ticks%50==0)tasks[1].sleeping=0;
            if(ticks%25==0){
                tasks[4].sleeping=0;
                for(unsigned i=0;i<4;i++){
                    if(tasks[i].alive && !stats.proc[i].paused && (i<2 || pending[i]) && ticks-heartbeat[i]>350)
                        stats.late|=1u<<i;
                }
                // A deliberately stopped supervisor disables automatic recovery.
                // A missing compositor leaves the system without display or input.
                if(!tasks[0].alive && ticks-heartbeat[0]>400)fatal("DESKTOP SERVICE UNAVAILABLE",0x44534b01,0,0,0,~0u);
                if(tasks[4].alive && ticks-heartbeat[4]>800)panic("SUPERVISOR TIMEOUT");
            }
        }
        if(!(f->cs&3) || v!=32)return f;
    } else if(!(f->cs&3)){unsigned cr2;asm volatile("mov %%cr2,%0":"=r"(cr2));fatal("KERNEL EXCEPTION",v,f->error,f->ip,cr2,current);}
    Task *p=tasks+current;
    p->saved=f;
    if(v<32){
        p->alive=0;if(current<5)stats.proc[current].alive=0;
        unsigned fault;
        asm volatile("mov %%cr2,%0":"=r"(fault));
        if(current==5 && v==13 && f->ip==BASE+14){
            tests|=1;logline("PASS denied input and port IO");
        }else if(current==6 && v==14 && fault==BASE && (f->error&7)==7){
            tests|=2;logline("PASS read-only code");
        }else if(current==7 && v==14 && fault==SIZE && (f->error&7)==4){
            tests|=4;logline("PASS peer RAM unmapped");
        }else if(current<4){stats.failed|=1u<<current;logline("User exception");}
        else if(current==4)fatal("SUPERVISOR EXCEPTION",v,f->error,f->ip,fault,current);
        else logline("Unexpected user fault");
        if(tests==7)logline("Isolation 3/3");
    }else if(v==48){
        f->eax=syscall(p,f->eax,f->ebx);
        if(p->alive && !p->sleeping)return f;
    }
    return schedule();
}
void kmain(void){
    serial_init();logline("Statky protected mode");
    tables();devices_init();
    create(0,VIDEO|INPUT,0,0);
    create(1,CLIENT|MANAGE,0,0);create(2,CLIENT,0,0);
    // int 48(KEY), require -1, then attempt OUT. Unexpected success hits UD2.
    static const u8 io[]={0xb8,KEY,0,0,0,0xcd,48,0x83,0xf8,0xff,0x74,2,0x0f,0x0b,0xe6,0x80,0x0f,0x0b};
    static const u8 ro[]={0xc6,5,0,0,0,4,0,0x0f,0x0b};
    static const u8 peer[]={0xa1,0,0,0x40,0,0x0f,0x0b};
    create(3,CLIENT|FILES,0,0);
    create(4,SUPERVISE,0,0);
    create(5,0,io,sizeof io);create(6,0,ro,sizeof ro);create(7,0,peer,sizeof peer);
    period=clock_now();
    Frame *f=activate(0);
    asm volatile("mov %%cr4,%%eax; or $16,%%eax; mov %%eax,%%cr4;"
                 "mov %%cr0,%%eax; or $0x80010004,%%eax; mov %%eax,%%cr0":::"eax","memory");
    paging=1;launch(f);
}




