#include "drivers.h"
#include "../drivers/io.h"
enum { VIDEO=1, INPUT=2, CLIENT=4, MANAGE=8, FILES=16, SUPERVISE=32, MODE=64, POWER=128, COUNT=9 };
typedef struct {
    u32 edi,esi,ebp,sp,ebx,edx,ecx,eax,vector,error,ip,cs,flags,usp,ss;
} Frame;
typedef struct {
    u32 dir[1024],table[1024];
    u8 stack[12288];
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
static unsigned heartbeat[7],pending[7],attempts[7],restartTime[7];
static unsigned events[7][64],head[7],tail[7],request;
static u32 stamp,elapsed[7],period,idle;
static Config config;
static char clip[512],clipHist[5][256];
static unsigned clipLen,clipCount;
static int strsame(const char *a,const char *b,unsigned n){
    for(unsigned i=0;i<n;i++)if(a[i]!=b[i])return 0;
    return 1;
}
static unsigned strlenn(const char *s,unsigned max){unsigned n=0;while(n<max && s[n])n++;return n;}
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
    p->dir[video.base>>22]=video.base|(video.wc?0x83u:0x9bu); // MTRR WC 写合并，失败则回退未缓存
    {
        unsigned pb=payload_base();
        p->dir[14]=(pb&0xffc00000u)|0x83; // ISO 引导时的模块镜像区（E820 高地址）
        p->dir[15]=((pb+0x400000u)&0xffc00000u)|0x83;
    }
    if(!i){
        p->dir[CANVAS>>22]=0x1c00000|0x87;
        p->dir[BACK>>22]=0x2000000|0x87;
        p->dir[TM>>22]=0x2400000|0x85;
        p->dir[ATLAS>>22]=0x2c00000|0x85;
        p->dir[PAD>>22]=0x2800000|0x85;
        p->dir[24]=0x3000000|0x87; // 截屏缓冲 1（48MB）
        p->dir[25]=0x3c00000|0x87; // 截屏缓冲 2（60MB）
    }else if(i<=3)p->dir[9+i-1]=(8+i)*SIZE|0x83;
    else if(i==5)p->dir[9]=(8+1)*SIZE|0x83; // 设置窗口缓冲区位于 TM 区偏移 2MB
    else if(i==6)p->dir[10]=(8+2)*SIZE|0x83; // 工具窗口缓冲区位于 PAD 区偏移 1MB
    Frame *f=(Frame*)(p->stack+sizeof p->stack)-1;
    for(unsigned j=0;j<sizeof *f;j++)((u8*)f)[j]=0;
    if(image){copy((void*)dst,image,bytes);p->table[0]&=~2u;f->ip=BASE;}
    else{
        const char *names[]={"Prism.exe","Pulse.exe","Memo.exe","Atlas.exe","Beacon.exe","Settings.exe","Tools.exe"};
        f->ip=load_pe(names[i],dst,BASE,0x3e0000,p->table);
        if(i<4 || i==5 || i==6)head[i]=tail[i]=0;
        heartbeat[i]=ticks;pending[i]=0;
        stats.proc[i]=(Process){1,0,0,0,i?4092:12284,0,++instance,0};
        stats.proc[i].caps=caps;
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
static void power_off(void){
    outw(0x604,0x2000);
    for(volatile int i=0;i<2000000;i++);
    for(unsigned addr=0xe0000;addr<0x100000;addr+=16){
        volatile u8 *p=(volatile u8*)addr;
        if(p[0]=='R'&&p[1]=='S'&&p[2]=='D'&&p[3]==' '&&p[4]=='P'&&p[5]=='T'&&p[6]=='R'&&p[7]==' '){
            u32 rsdt=*(volatile u32*)(addr+16);
            if(rsdt<0x100000||rsdt>0x3f000000)continue;
            unsigned len=*(volatile u32*)(rsdt+4);
            if(len<36||len>65536)continue;
            unsigned n=(len-36)/4;
            for(unsigned i=0;i<n&&i<64;i++){
                u32 t=*(volatile u32*)(rsdt+36+i*4);
                if(t<0x100000||t>0x3f000000)continue;
                volatile u8 *q=(volatile u8*)t;
                if(q[0]=='F'&&q[1]=='A'&&q[2]=='C'&&q[3]=='P'){
                    u32 pm=*(volatile u32*)(t+64);
                    if(pm&&pm<0x10000)outw((u16)pm,0x2000);
                }
            }
        }
    }
    for(;;)asm volatile("cli;hlt");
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
        if(r->x>=video.width || r->y>=video.height || r->w>video.width-r->x || r->h>video.height-r->y)break;
        video.paint((void*)CANVAS,r);
        stats.blits+=r->w*r->h/1024;
        if(!stats.frames++)logline("Desktop frame");
        stats.proc[0].updates++;return 0;
    }
    case POST:{
        unsigned i=(a>>28)&7;
        if(!(caps&INPUT) || !i || (i>3 && i!=5 && i!=6) || !tasks[i].alive || stats.proc[i].paused)break;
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
        unsigned n=(current==1?TW*TH:current==2?NW*NH:current==5?SW*SH:current==6?CW*CH:FW*FH)*4;
        if(!valid(a,n,0))break;
        copy((void*)(current==5?0x2600000u:current==6?0x2900000u:(8+current)*SIZE),(void*)a,n);
        if(current==2 && stats.proc[2].updates==1)logline("Notes IPC");
        heartbeat[current]=ticks;pending[current]=0;stats.late&=~(1u<<current);
        stats.proc[current].updates++;tasks[0].sleeping=0;
        return 0;
    }
    case RECOVER:{
        if(!(caps&SUPERVISE) || a>6 || a==4 || !(stats.failed&(1u<<a) || stats.late&(1u<<a)))break;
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
        if(current>6 || !valid(a,sizeof stats,1))break;
        stats.sectors=sectors;stats.uptime=ticks;stats.checks=tests;stats.absolute=input.absolute;
        stats.gpuVendor=video.vendor;stats.gpuDevice=video.device;
        stats.gpuVramKB=video.vramKB;stats.gpuAccel=video.accel;
        stats.gpuResize=video.setmode?1:0;stats.screenW=video.width;stats.screenH=video.height;
        stats.memTotalKB=mem_total_kb;
        {
            const char *n=video.name?video.name:"";
            unsigned i=0;
            for(;i+1<sizeof stats.gpuName && n[i];i++)stats.gpuName[i]=n[i];
            for(;i<sizeof stats.gpuName;i++)stats.gpuName[i]=0;
        }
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
        if((caps&FILES) && ((a>=1 && a<=3) || a==5 || a==6)){request=a;return 0;}
        break;
    case REQUEST:
        if(!current){unsigned n=request;request=0;return n;}
        break;
    case CONTROL:{
        unsigned i=(a>>8)&255,action=a&255,expected=a>>16;
        if(i>6)break;
        // Prism may only launch stopped desktop applications.
        if(!(caps&MANAGE) && !(current==0 && action==START && ((i>=1 && i<=3) || i==5 || i==6)))break;
        Process *q=stats.proc+i;
        if(action==START){
            if(tasks[i].alive)break;
            stats.failed&=~(1u<<i);stats.late&=~(1u<<i);attempts[i]=0;
            create(i,i==6?CLIENT:tasks[i].caps,0,0);
            if(i==2)logline("Notes restarted");
            return 0;
        }
        if(!tasks[i].alive || expected!=(q->instance&65535))break;
        if(action==STOP){
            const char *reason[]={"Prism stopped","Pulse stopped","Notes stopped","Atlas stopped","Beacon stopped","Settings stopped","Tools stopped"};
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
    case SETMODE:{
        if(!(caps&MODE))break;
        unsigned w=a&65535u,h=a>>16;
        if(!video.setmode || w<800 || h<600)break;
        if(!video.setmode(w,h))break;
        video.width=w;video.height=h;
        input.width=w;input.height=h;
        logline("Display mode changed");
        return 0;
    }
    case CLOCK:{
        if(valid(a,sizeof(Clock),1)){
            Clock c;read_rtc(&c);
            copy((void*)a,&c,sizeof c);return 0;
        }
        break;
    }
    case POWEROP:
        if(caps&POWER){
            if(a==1){logline("System reboot");outb(0x64,0xfe);}
            else if(a==0){logline("System power off");power_off();}
            for(;;)asm volatile("cli;hlt");
        }
        break;
    case CONFIG:{
        if(!valid(a,sizeof(Config),1))break;
        Config *c=(Config*)a;
        if(c->cmd==1 && c->pin<=9999 && c->autoLock<=3600 && c->theme<=1){
            config.pin=c->pin;config.autoLock=c->autoLock;config.theme=c->theme;
        }
        Config out=config;out.cmd=0;
        copy(c,&out,sizeof out);
        return 0;
    }
    case CLIP:{
        if(!valid(a,sizeof(Clip),1))break;
        Clip *c=(Clip*)a;
        if(c->op==1){
            unsigned n=c->len;if(n>511)n=511;
            copy(clip,c->text,n);clip[n]=0;clipLen=n;
            int same=clipCount>0 && strlenn(clipHist[0],255)==n && strsame(clipHist[0],clip,n);
            if(n && !same){
                for(int h=4;h>0;h--)copy(clipHist[h],clipHist[h-1],256);
                unsigned m=n<255?n:255;
                copy(clipHist[0],clip,m);clipHist[0][m]=0;
                if(clipCount<5)clipCount++;
            }
        }else if(c->op==2){
            if(c->index<clipCount){
                unsigned n=strlenn(clipHist[c->index],255);
                copy(c->text,clipHist[c->index],n);c->text[n]=0;c->len=n;
            }else{c->len=0;c->text[0]=0;}
        }else if(c->op==3){
            if(c->index<clipCount){
                unsigned n=strlenn(clipHist[c->index],255);
                copy(clip,clipHist[c->index],n);clip[n]=0;clipLen=n;
                copy(c->text,clip,n);c->text[n]=0;c->len=n;
            }else{c->len=0;c->text[0]=0;}
        }else{
            c->len=clipLen;copy(c->text,clip,clipLen);c->text[clipLen]=0;
        }
        c->count=clipCount;
        return 0;
    }
    case WAIT:
        // An input IRQ can preempt a client between its last EVENT and WAIT.
        p->sleeping=!(caps&CLIENT) || head[current]==tail[current];
        if(current==4)heartbeat[4]=ticks;
        return 0;
    case EXIT:p->alive=0;if(current<7)stats.proc[current].alive=0;return 0;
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
                for(unsigned i=0;i<7;i++){
                    if(i==4)continue;
                    if(tasks[i].alive && !stats.proc[i].paused && (i<2 || pending[i]) && ticks-heartbeat[i]>350)
                        stats.late|=1u<<i;
                }
                // A deliberately stopped supervisor disables automatic recovery.
                // A missing compositor leaves the system without display or input.
                if(!tasks[0].alive && ticks-heartbeat[0]>400)fatal("DESKTOP SERVICE UNAVAILABLE",0x44534b01,0,0,0,~0u);
                if(tasks[4].alive && ticks-heartbeat[4]>800){
                    logline("Beacon timeout, restarting");
                    tasks[4].alive=stats.proc[4].alive=0;
                    create(4,SUPERVISE,0,0);
                }
            }
        }
        if(!(f->cs&3) || v!=32)return f;
    } else if(!(f->cs&3)){unsigned cr2;asm volatile("mov %%cr2,%0":"=r"(cr2));fatal("KERNEL EXCEPTION",v,f->error,f->ip,cr2,current);}
    Task *p=tasks+current;
    p->saved=f;
    if(v<32){
        p->alive=0;if(current<7)stats.proc[current].alive=0;
        unsigned fault;
        asm volatile("mov %%cr2,%0":"=r"(fault));
        if(current==6 && !(tests&1) && v==13 && f->ip==BASE+14){
            tests|=1;logline("PASS denied input and port IO");
        }else if(current==7 && !(tests&2) && v==14 && fault==BASE && (f->error&7)==7){
            tests|=2;logline("PASS read-only code");
        }else if(current==8 && !(tests&4) && v==14 && fault==SIZE && (f->error&7)==4){
            tests|=4;logline("PASS peer RAM unmapped");
        }else if(current<4 || current==5 || current==6){stats.failed|=1u<<current;logline("User exception");}
        else if(current==4){
            logline("Beacon exception, restarting");
            create(4,SUPERVISE,0,0);
            return schedule();
        }else logline("Unexpected user fault");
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
    create(0,VIDEO|INPUT|MODE|POWER,0,0);
    create(1,CLIENT|MANAGE,0,0);create(2,CLIENT,0,0);
    // int 48(KEY), require -1, then attempt OUT. Unexpected success hits UD2.
    static const u8 io[]={0xb8,KEY,0,0,0,0xcd,48,0x83,0xf8,0xff,0x74,2,0x0f,0x0b,0xe6,0x80,0x0f,0x0b};
    static const u8 ro[]={0xc6,5,0,0,0,4,0,0x0f,0x0b};
    static const u8 peer[]={0xa1,0,0,0x40,0,0x0f,0x0b};
    create(3,CLIENT|FILES,0,0);
    create(4,SUPERVISE,0,0);
    create(5,CLIENT|MODE,0,0);
    create(6,0,io,sizeof io);create(7,0,ro,sizeof ro);create(8,0,peer,sizeof peer);
    period=clock_now();
    Frame *f=activate(0);
    asm volatile("mov %%cr4,%%eax; or $16,%%eax; mov %%eax,%%cr4;"
                 "mov %%cr0,%%eax; or $0x80010004,%%eax; mov %%eax,%%cr0":::"eax","memory");
    paging=1;launch(f);
}




