#include "drivers.h"
#include "../drivers/io.h"
enum { VIDEO=1, INPUT=2, CLIENT=4, MANAGE=8, FILES=16, SUPERVISE=32, MODE=64, POWER=128, COUNT=11 };
// Task 10 is the Terminal; its UI buffer lives at TERMPHYS (0x3400000).
#define TERMPHYS 0x3400000u
// Task slots: 0 Dwm (compositor), 1..3 apps, 4 Beacon, 5..7 apps, 8 Desktop shell, 9 peer test.
// 64-bit interrupt frame as pushed by kernel/entry.S: registers then the CPU frame.
// Applications stay 32-bit (IA-32e compatibility mode); user values fit in 32 bits.
typedef struct {
    u64 rax,rcx,rdx,rbx,rbp,rsi,rdi,r8,r9,r10,r11,r12,r13,r14,r15;
    u64 vector,error,ip,cs,flags,usp,ss;
} Frame;
typedef struct {
    u64 pml4[512],pdpt[512],pd[4][512],pt[1024];
    u8 stack[12288];
    Frame *saved;
    unsigned caps,alive,sleeping;
} __attribute__((aligned(4096))) Task;
static Task tasks[COUNT];
static unsigned current,tests,paging,instance;

// 64-bit TSS (104 bytes): RSP0 sits at byte offset 4.
struct tss64 { u32 reserved; u64 rsp0,rsp1,rsp2; u64 reserved2; u64 ist[7]; u64 reserved3; u16 reserved4,iomap; } __attribute__((packed));
static struct tss64 tss;
// 0:null, 1:64-bit kernel code, 2:kernel data, 3:32-bit user compat code, 4:user data, 5-6:TSS
unsigned long long kgdt[]={0,0x00af9a000000ffffULL,0x00cf92000000ffffULL,
    0x00cffa000000ffffULL,0x00cff2000000ffffULL,0,0};
static unsigned long long idt[256][2];
extern u64 vectors[];

extern void launch(Frame *) __attribute__((noreturn));
struct descriptor {u16 limit;u64 base;} __attribute__((packed));
static void tables(void){
    u64 b=(u64)&tss;
    tss.iomap=sizeof tss;
    kgdt[5]=0x67ULL|((b&0xffffffULL)<<16)|(0x89ULL<<40)|(((b>>24)&0xffULL)<<56);
    kgdt[6]=(b>>32)&0xffffffffULL;
    struct descriptor gd={sizeof(kgdt)-1,(u64)kgdt},id={sizeof(idt)-1,(u64)idt};
    for(int i=0;i<=48;i++){
        u64 off=vectors[i];
        idt[i][0]=(off&0xffffULL)|((u64)0x08<<16)|((u64)(i==48?0xee:0x8e)<<40)|(((off>>16)&0xffffULL)<<48);
        idt[i][1]=off>>32;
    }
    asm volatile("lgdt %0; lidt %1; ltr %%ax"::"m"(gd),"m"(id),"a"(40):"memory");
}
static void copy(void *d,const void *s,unsigned n){
    asm volatile("rep movsb":"+D"(d),"+S"(s),"+c"(n)::"memory");
}
static Stats stats;
extern unsigned load_error;
// 1 = file missing, 2 = image is not a valid PE module.
// Internet clock: UTC at ticks=0 (0 until the NTP sync succeeds).
static unsigned netBase,netSynced;
// Resident memory accounting: each task owns one 4 MiB physical slab.
// Pages touched since creation count as real in-use memory.
extern char bss_start,bss_end;
static unsigned memScan,scanTick,scanDone,censusTick;
// Task slabs live above the low shared-buffer area 0x1c00000..0x4000000 so they
// never overlap the x86-64 kernel image, the relocated drivers (0x3c0000..0x480000)
// or the canvas/back/TM/PAD/ATLAS regions.
static unsigned slab_base(unsigned i){return 0x4000000u+i*SIZE;}
static void map_scratch(unsigned phys){
    u64 *pd=tasks[current].pd[0];
    u64 p=(u64)(phys&~0x1fffffu);
    pd[24]=p|0x83;pd[25]=(p+0x200000)|0x83;
    asm volatile("invlpg (%0)"::"r"(0x3000000u):"memory");
    asm volatile("invlpg (%0)"::"r"(0x3200000u):"memory");
}
static void map_page2m(Task *p,u64 va,u64 pa,u64 flags){
    p->pd[(va>>30)&3][(va>>21)&511]=((u64)pa&~0x1fffffULL)|flags;
}
static void *kmap_phys(u32 phys){
    map_scratch(phys);
    return (void*)(0x3000000u+(phys&0x1fffffu));
}
static void unmap_scratch(void){
    u64 *pd=tasks[current].pd[0];
    pd[24]=0;pd[25]=0;
    asm volatile("invlpg (%0)"::"r"(0x3000000u):"memory");
    asm volatile("invlpg (%0)"::"r"(0x3200000u):"memory");
}
static unsigned resident_kb(unsigned i){
    // Physical slabs are not identity mapped in a task's page tables, so map
    // the slab temporarily through the scratch slot at 0x3000000.
    map_scratch(slab_base(i));
    const u8 *base=(const u8*)0x3000000u;
    unsigned kb=0;
    for(unsigned off=0;off<SIZE;off+=4096){
        const u32 *q=(const u32*)(base+off);
        unsigned n=0;
        for(unsigned k=0;k<1024;k+=8)if(q[k]){n=1;break;}
        if(n)kb+=4;
    }
    unmap_scratch();
    return kb;
}
static unsigned heartbeat[COUNT],pending[COUNT],attempts[COUNT],restartTime[COUNT];
static unsigned events[COUNT][64],head[COUNT],tail[COUNT],request;
static WmState wm;
static u32 stamp,elapsed[8],period,idle;
// File association registry: extension -> application id.
#define MAXREG 16
static struct { char ext[8]; unsigned app; } registry[MAXREG];
static unsigned regChosen[MAXREG];
static unsigned regCount;
static struct { unsigned valid,vol,inode,app; char name[28]; } openPending;
// Terminal service mailbox: a program submits one command, Terminal executes
// it and fills the reply. See TermReply in abi.h.
static char termCmd[TERM_CMD+1];
static unsigned termCmdBusy;
static char termReply[TERM_TEXT];
static unsigned termReplyLen,termReplyDone;
static int lowerc(int c){return c>='A'&&c<='Z'?c+32:c;}
static void copyreg_ext(char *d,const char *s){
    int i=0;if(!s[0])return;
    if(s[0]!='.' && i<7)d[i++]='.';
    for(int k=0;s[k] && i<7;k++)d[i++]=lowerc((u8)s[k]);
    d[i]=0;
}
static int regfind(const char *ext){
    for(unsigned k=0;k<regCount;k++){
        int i=0;while(ext[i] && registry[k].ext[i]==ext[i])i++;
        if(!ext[i] && !registry[k].ext[i])return (int)k;
    }
    return -1;
}
static void regset(const char *ext,unsigned app){
    int k=regfind(ext);
    if(k<0){
        if(regCount>=MAXREG)return;
        k=(int)regCount++;
        int i=0;while(ext[i] && i<7){registry[k].ext[i]=ext[i];i++;}registry[k].ext[i]=0;
    }
    registry[k].app=app;regChosen[k]=1;
}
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
    unsigned phys=slab_base(i);
    unsigned dst=phys;
    if(bytes>SIZE-0x20000)panic("Image too large");
    if(paging){
        // Reload from a different task through a temporary supervisor mapping.
        dst=0x3000000;
        map_scratch(phys);
    }
    for(unsigned j=0;j<SIZE;j+=4)*(volatile u32*)(dst+j)=0;
    // Build the 4-level tables: PML4[0] -> PDPT -> four PDs covering 4 GiB.
    // The kernel image and task array stay identity mapped in the first 4 MiB.
    p->pml4[0]=(u64)p->pdpt|7;
    for(int k=0;k<4;k++)p->pdpt[k]=(u64)p->pd[k]|7;
    map_page2m(p,0,0,0x83);
    map_page2m(p,0x200000,0x200000,0x83);
    // The 4 MiB user region spans two 2 MiB PDEs; pt[0..511] and pt[512..1023]
    // are the two page tables behind them.
    p->pd[0][BASE>>21]=(u64)&p->pt[0]|7;
    p->pd[0][(BASE>>21)+1]=(u64)&p->pt[512]|7;
    for(unsigned j=0;j<1024;j++)p->pt[j]=j==992?0:((u64)phys+j*4096)|7;
    map_page2m(p,video.base,video.base,video.wc?0x83:0x9b); // MTRR WC 写合并，失败则回退未缓存
    map_page2m(p,video.base+0x200000,video.base+0x200000,video.wc?0x83:0x9b);
    {
        unsigned pb=payload_base();
        for(unsigned k=0;k<4;k++)
            map_page2m(p,0x3800000u+k*0x200000u,pb+(u64)k*0x200000u,0x83); // ISO 引导时的模块镜像区
    }
    if(!i){
        map_page2m(p,CANVAS,0x1c00000,0x87);
        map_page2m(p,CANVAS+0x200000,0x1e00000,0x87);
        map_page2m(p,BACK,0x2000000,0x87);
        map_page2m(p,BACK+0x200000,0x2200000,0x87);
        map_page2m(p,TM,0x2400000,0x85);
        map_page2m(p,TM+0x200000,0x2600000,0x85);
        map_page2m(p,ATLAS,0x2c00000,0x85);
        map_page2m(p,ATLAS+0x200000,0x2e00000,0x85);
        map_page2m(p,PAD,0x2800000,0x85);
        map_page2m(p,PAD+0x200000,0x2a00000,0x85);
        map_page2m(p,0x6000000,0x3000000,0x87); // 截屏缓冲 1（48MB）
        map_page2m(p,0x6200000,0x3200000,0x87);
        map_page2m(p,0x6400000,0x3c00000,0x87); // 截屏缓冲 2（60MB）
        map_page2m(p,0x6600000,0x3e00000,0x87);
        map_page2m(p,TERMBUF,TERMPHYS,0x87); // 终端窗口缓冲区（48MB 空闲区）
        map_page2m(p,TERMBUF+0x200000,TERMPHYS+0x200000,0x87);
    }else if(i<=3){
        map_page2m(p,(8+i)*SIZE,(8+i)*SIZE,0x83);
        map_page2m(p,(8+i)*SIZE+0x200000,(8+i)*SIZE+0x200000,0x83);
    }else if(i==5){
        map_page2m(p,9*SIZE,9*SIZE,0x83);      // 设置窗口缓冲区位于 TM 区偏移 2MB
        map_page2m(p,9*SIZE+0x200000,9*SIZE+0x200000,0x83);
    }else if(i==6){
        map_page2m(p,10*SIZE,10*SIZE,0x83);    // 工具窗口缓冲区位于 PAD 区偏移 1MB
        map_page2m(p,10*SIZE+0x200000,10*SIZE+0x200000,0x83);
    }else if(i==7){
        map_page2m(p,ATLAS,0x2c00000,0x83);    // 查看器缓冲区位于 ATLAS 区尾部（VIEWBUF）
        map_page2m(p,ATLAS+0x200000,0x2e00000,0x83);
    }else if(i==8){
        map_page2m(p,BACK,0x2000000,0x87);     // 桌面层直接绘制到 BACK 缓冲区
        map_page2m(p,BACK+0x200000,0x2200000,0x87);
    }else if(i==10){
        map_page2m(p,TERMPHYS,TERMPHYS,0x83);  // 终端输出缓冲区（COMMIT 目标）
        map_page2m(p,TERMPHYS+0x200000,TERMPHYS+0x200000,0x83);
    }
    Frame *f=(Frame*)(p->stack+sizeof p->stack)-1;
    for(unsigned j=0;j<sizeof *f;j++)((u8*)f)[j]=0;
    if(image){copy((void*)dst,image,bytes);p->pt[0]&=~2ULL;f->ip=BASE;}
    else{
        const char *names[]={"/System/Apps/Dwm.exe","/System/Apps/Pulse.exe","/System/Apps/Memo.exe","/System/Apps/Atlas.exe","/System/Apps/Beacon.exe","/System/Apps/Settings.exe","/System/Apps/Tools.exe","/System/Apps/Viewer.exe","/System/Apps/Desktop.exe","/System/Apps/Unused.exe","/System/Apps/Terminal.exe"};
        f->ip=load_pe(names[i],dst,BASE,0x3e0000,p->pt);
        if(!f->ip){
            // Not a valid PE image: never panic. Record the path so the
            // desktop shows a Windows-style error dialog for the user.
            unsigned n=0;
            while(names[i][n] && n<63){stats.loadErrPath[n]=names[i][n];n++;}
            stats.loadErrPath[n]=0;
            stats.loadErrPid=i;stats.loadErrSeq++;stats.loadErrCode=load_error;
            if(paging)unmap_scratch();
            p->caps=caps;p->alive=0;p->sleeping=0;p->saved=0;
            stats.proc[i]=(Process){0,0,0,0,0,0,++instance,0};
            logline("Bad module image");
            return;
        }
        if(i<4 || i>=5)head[i]=tail[i]=0;
        heartbeat[i]=ticks;pending[i]=0;
        {
            // Report the module's own mapped size: PE image + stack + private
            // framebuffer regions that only this process owns.
            unsigned kb=loaded_kb+(sizeof p->stack>>10);
            if(i==0)kb+=3*SIZE/1024;      // compositor: canvas, back buffer, window slots
            stats.proc[i]=(Process){1,0,0,0,kb,0,++instance,loaded_pe32?1u:0u};
        }
    }
    if(paging)unmap_scratch();
    f->cs=27;f->ss=35;f->usp=BASE+SIZE-4;f->flags=0x202;
            p->saved=f;p->caps=caps;p->alive=1;p->sleeping=0;
        if(i<11){stats.styleFlags[i]=0;stats.styleColor[i]=0;}
        if(i>=1 && i<8 && !wm.init)wm.visible[i]=0;
}
static Frame *activate(unsigned i){
    current=i;
    Task *p=tasks+i;
    if(i<5)stats.proc[i].runs++;
    tss.rsp0=(u64)(p->stack+sizeof p->stack);
    asm volatile("mov %0,%%cr3"::"r"((u64)p->pml4):"memory");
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
        if((tasks[current].pt[j]&mask)!=mask)return 0;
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
static unsigned gpuPrevPixels,gpuPrevCopy,gpuPrevCmds,gpuPrevTick;
static void gpu_sample(void){
    unsigned pixels=video.rawPixels, copy=video.rawCopyPixels, cmds=video.rawCommands;
    unsigned dp=pixels-gpuPrevPixels, dc=copy-gpuPrevCopy;
    unsigned span=ticks-gpuPrevTick; if(!span)span=1;
    unsigned base=video.width*video.height;
    if(base){
        // 32-bit scaled maths only: kernels have no 64-bit divide helper.
        unsigned pd=dp>>5,cd=dc>>5,bd=base>>5;
        unsigned pct=bd?(pd*100)/(bd?bd:1)/span:0;
        unsigned cct=bd?(cd*100)/(bd?bd:1)/span:0;
        video.gpu3d=pct>100?100:pct;
        video.copyPct=cct>100?100:cct;
    }
    video.commands=cmds;
    unsigned vram=video.vramKB?video.vramKB:16384;
    unsigned over=video.vramUsedKB>vram?video.vramUsedKB-vram:0;
    video.sharedTotalKB=mem_total_kb/2;
    video.sharedUsedKB=over;
    gpuPrevPixels=pixels;gpuPrevCopy=copy;gpuPrevCmds=cmds;gpuPrevTick=ticks;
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
        // Bits 28..31 carry the slot. For slots 0..7 bit 31 is CLICK, so a
        // click to slot i arrives as nibble 8|i and the slot is the low three
        // bits. Slot 10 (Terminal) owns nibble 0xA and receives no clicks.
        unsigned n=(a>>28)&0xf,i,click=0;
        if(n==0xA){i=10;}
        else if(n&8){i=n&7;click=1;}
        else i=n;
        if(!(caps&INPUT) || !i || (i>3 && i!=5 && i!=6 && i!=7 && i!=8 && i!=10) || !tasks[i].alive || stats.proc[i].paused)break;
        if(((tail[i]+1)&63)==head[i])break;
        if(!pending[i]){pending[i]=1;heartbeat[i]=ticks;}
        unsigned ev=a&0x0fffffff;
        if(click)ev|=CLICK;
        events[i][tail[i]]=ev;tail[i]=(tail[i]+1)&63;
        stats.events++;tasks[i].sleeping=0;return 0;
    }
    case EVENT:
        if(!(caps&CLIENT))break;
        if(head[current]==tail[current])return 0;
        {unsigned e=events[current][head[current]];head[current]=(head[current]+1)&63;return e;}
    case COMMIT:{
        if(!(caps&CLIENT))break;
        unsigned n=(current==1?TW*TH:current==2?NW*NH:current==5?SW*SH:current==6?CW*CH:current==7?VW*VH:current==8?video.width*video.height:current==10?TW*TH:FW*FH)*4;
        if(!valid(a,n,0))break;
        if(current!=8 || a!=(u32)BACK)copy((void*)(current==5?0x2600000u:current==6?0x2900000u:current==7?VIEWBUF:current==8?(u32)BACK:current==10?TERMPHYS:(8+current)*SIZE),(void*)a,n);
        if(current==2 && stats.proc[2].updates==1)logline("Notes IPC");
        heartbeat[current]=ticks;pending[current]=0;stats.late&=~(1u<<current);stats.ask&=~(1u<<current);
        stats.proc[current].updates++;tasks[0].sleeping=0;
        return 0;
    }
    case RECOVER:{
        // Beacon restarts the render process; applications wait for the user.
        if(!(caps&SUPERVISE) || a!=0 || !(stats.failed&1u || stats.late&1u))break;
        if(ticks-restartTime[0]<100)break;
        restartTime[0]=ticks;
        logline("Beacon restarting service");
        if(!tasks[0].alive)create(0,VIDEO|INPUT|MODE|POWER,0,0);
        stats.failed&=~1u;stats.late&=~1u;
        stats.recoveries++;stats.lastRecovery=0;return 0;
    }
    case DECIDE:{
        // Prism asks the user what to do with a failed or hung application.
        if(current || a<1 || a>10 || a==4 || a==8 || a==9)break;
        unsigned i=a&15,choice=(a>>8)&255;
        if(!((stats.failed|stats.late)&(1u<<i)))break;
        stats.ask&=~(1u<<i);stats.failed&=~(1u<<i);stats.late&=~(1u<<i);
        if(choice==1){
            if(ticks-restartTime[i]>3000)attempts[i]=0;
            if(attempts[i]>=2){tasks[i].alive=stats.proc[i].alive=0;break;}
            restartTime[i]=ticks;attempts[i]++;
            logline("Application restarted by user");
            create(i,tasks[i].caps,0,0);
            stats.recoveries++;stats.lastRecovery=i;
        }else{
            const char *reason[]={"Dwm stopped","Pulse stopped","Notes stopped","Atlas stopped","Beacon stopped","Settings stopped","Tools stopped","Viewer stopped","Desktop stopped","Peer stopped","Terminal stopped"};
            logline(reason[i]);
            tasks[i].alive=stats.proc[i].alive=stats.proc[i].paused=pending[i]=0;
            if(request==i)request=0;
            stats.recoveries++;stats.lastRecovery=i;
        }
        return 0;
    }
    case QUERY:
        if(!current){heartbeat[0]=ticks;stats.late&=~1u;}
        if(current>10 || !valid(a,sizeof stats,1))break;
        stats.sectors=sectors;stats.uptime=ticks;stats.checks=tests;stats.absolute=input.absolute;
        stats.gpuVendor=video.vendor;stats.gpuDevice=video.device;
        stats.gpuVramKB=video.vramKB;stats.gpuAccel=video.accel;
        stats.gpuResize=video.setmode?1:0;stats.screenW=video.width;stats.screenH=video.height;
        stats.gpu3d=video.gpu3d;stats.gpuCopy=video.copyPct;
        stats.gpuVramUsedKB=video.vramUsedKB;stats.gpuSharedTotalKB=video.sharedTotalKB;
        stats.gpuSharedUsedKB=video.sharedUsedKB;stats.gpuCmds=video.commands;
        stats.memTotalKB=mem_total_kb;
        // QUERY is called on every pointer wake-up by several tasks, so the
        // expensive probes are throttled: one resident slab scan every 10
        // ticks, the disk census every 100 ticks.
        if(ticks-scanTick>=10){
            scanTick=ticks;
            memScan=memScan>=10?0:memScan+1;
            stats.proc[memScan].privateKB=tasks[memScan].alive?resident_kb(memScan):0;
        }
        if(!scanDone || ticks-censusTick>=100){
            scanDone=1;censusTick=ticks;
            Volume v0,v1;
            stats.disk0Total=stats.disk0Free=stats.disk1Total=stats.disk1Free=0;
            if(!fs_stat(0,&v0)){stats.disk0Total=v0.dataSectors/2;stats.disk0Free=v0.freeSectors/2;}
            if(!fs_stat(1,&v1)){stats.disk1Total=v1.dataSectors/2;stats.disk1Free=v1.freeSectors/2;}
            stats.appsBytes=fs_dir_bytes(0,"/System/Apps");
            stats.driversBytes=fs_dir_bytes(0,"/System/Drivers");
            stats.systemBytes=fs_dir_bytes(0,"/System")-stats.appsBytes-stats.driversBytes;
        }
        {
            unsigned used=(unsigned)(&bss_end-&bss_start)/1024+4*SIZE/1024;
            for(int i=0;i<COUNT;i++)if(tasks[i].alive)used+=stats.proc[i].privateKB;
            stats.memUsedKB=used;
        }
        {
            const char *n=video.name?video.name:"";
            unsigned i=0;
            for(;i+1<sizeof stats.gpuName && n[i];i++)stats.gpuName[i]=n[i];
            for(;i<sizeof stats.gpuName;i++)stats.gpuName[i]=0;
        }
        stats.netPresent=net.present;stats.netLink=net.link;
        stats.netSpeed=net.speed;stats.netRx=net.rx;stats.netTx=net.tx;
        stats.netTimeOk=netSynced;
        // Show local time: China standard time (UTC+8).
        stats.netTime=netSynced?netBase+ticks/100+8u*3600u:0;
        {
            const char *n=net.name;
            unsigned i=0;
            for(;i+1<sizeof stats.netName && n[i];i++)stats.netName[i]=n[i];
            for(;i<sizeof stats.netName;i++)stats.netName[i]=0;
        }
        copy((void*)a,&stats,sizeof stats);
        {Stats *s=(Stats*)a;copy(&s->wm,&wm,sizeof wm);s->focusApp=wm.focus;s->theme=wm.theme;}
        return 0;
    case FSSTAT:{
        if(!(caps&FILES) || !valid(a,sizeof(FsReq),1))break;
        FsReq *r=(FsReq*)a;
        if(r->vol>1)break;
        r->result=fs_stat(r->vol,&r->volume);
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
        // type==2 asks for a move to req.parent (rename + reparent in one step).
        if(r->type==2)r->result=fs_move(r->vol,r->inode,r->parent,r->name);
        else r->result=fs_rename(r->vol,r->inode,r->name);
        return 0;
    }
    case STYLE:{
        // An application requests its own window chrome style from the compositor.
        if(current>10 || current==9)break;
        unsigned flags=0,color=0;
        if(a){
            if(!valid(a,sizeof(WinStyle),0))break;
            WinStyle *w=(WinStyle*)a;
            flags=w->flags&(STYLE_FUSED|STYLE_BORDERLESS);color=w->color&0xffffff;
            if(!(flags&STYLE_FUSED))color=0;
        }
        stats.styleFlags[current]=flags;stats.styleColor[current]=color;
        if(current)tasks[0].sleeping=0;
        return 0;
    }
    case LAUNCH:
        if((caps&FILES) && ((a>=1 && a<=3) || a==5 || a==6 || a==7 || a==10)){request=a;return 0;}
        break;
    case LOADERACK:
        // The desktop acknowledged the module load error dialog.
        if(!current && a==stats.loadErrSeq)stats.loadErrPid=0;
        return 0;
    case TERMSUBMIT:{
        // Any client program may ask Terminal to run a command line.
        if(!current || current==9)break;
        if(termCmdBusy)break;
        if(!valid(a,1,0))break;
        unsigned n=0;
        while(n<TERM_CMD && valid(a+n,1,0) && *(const char*)(u64)(a+n)){termCmd[n]=*(const char*)(u64)(a+n);n++;}
        if(n>=TERM_CMD)break;
        termCmd[n]=0;
        termCmdBusy=1;termReplyLen=0;termReplyDone=0;
        if(!tasks[10].alive)create(10,CLIENT|FILES,0,0);
        tasks[10].sleeping=0;
        return 0;
    }
    case TERMGET:{
        if(current!=10)break;
        if(!termCmdBusy)return 0;
        unsigned n=0;while(n<TERM_CMD && termCmd[n])n++;
        if(!valid(a,n+1,1))break;
        for(unsigned k=0;k<=n;k++)((char*)(u64)a)[k]=termCmd[k];
        termCmdBusy=0;termReplyLen=0;termReplyDone=0;
        return n;
    }
    case TERMPUT:{
        if(current!=10)break;
        if(!valid(a,1,0))break;
        unsigned n=0;
        while(n<TERM_TEXT-1 && valid(a+n,1,0) && *(const char*)(u64)(a+n) && termReplyLen<TERM_TEXT-1){
            termReply[termReplyLen++]=*(const char*)(u64)(a+n);n++;
        }
        return 0;
    }
    case TERMDONE:
        if(current!=10)break;
        termReplyDone=1;
        return 0;
    case TERMREAD:{
        if(!current || current==9)break;
        if(!valid(a,sizeof(TermReply),1))break;
        TermReply *r=(TermReply*)a;
        if(!termReplyDone){r->len=0;r->done=0;r->text[0]=0;return 0;}
        r->len=termReplyLen;r->done=1;
        for(unsigned k=0;k<termReplyLen;k++)r->text[k]=termReply[k];
        r->text[termReplyLen]=0;
        termReplyDone=0;termReplyLen=0;
        return 1;
    }
    case REQUEST:
        if(!current){unsigned n=request;request=0;return n;}
        break;
    case CONTROL:{
        unsigned i=(a>>8)&255,action=a&255,expected=a>>16;
        // Dwm may launch stopped desktop applications and the shell.
        if(i>10 || i==9)break;
        if(!(caps&MANAGE) && !(current==0 && action==START && ((i>=1 && i<=3) || (i>=5 && i<=7) || i==8 || i==10)))break;
        Process *q=stats.proc+i;
        if(action==START){
            if(tasks[i].alive)break;
            stats.failed&=~(1u<<i);stats.late&=~(1u<<i);attempts[i]=0;stats.ask&=~(1u<<i);
            create(i,i==8?CLIENT:(i==6?CLIENT:(i==7?(CLIENT|FILES):i==10?(CLIENT|FILES):tasks[i].caps)),0,0);
            if(i==2)logline("Notes restarted");
            return 0;
        }
        if(!tasks[i].alive || expected!=(q->instance&65535))break;
        if(action==STOP){
            const char *reason[]={"Dwm stopped","Pulse stopped","Notes stopped","Atlas stopped","Beacon stopped","Settings stopped","Tools stopped","Viewer stopped","Desktop stopped","Peer stopped","Terminal stopped"};
            logline(reason[i]);
            tasks[i].alive=q->alive=q->paused=pending[i]=0;
            stats.late&=~(1u<<i);stats.failed&=~(1u<<i);stats.ask&=~(1u<<i);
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
    case WAIT:
        // An input IRQ can preempt a client between its last EVENT and WAIT.
        p->sleeping=!(caps&CLIENT) || head[current]==tail[current];
        if(current==4)heartbeat[4]=ticks;
        return 0;
    case WHEELDELTA:{
        // The compositor polls the mouse wheel and forwards notches to apps.
        if(!(caps&INPUT) || !input.wheel)break;
        return (unsigned)input.wheel();
    }
    case WINMOVE:{
        // Only the compositor reports window layout; the kernel keeps it so a
        // restarted compositor can restore every window.
        if(current || !valid(a,sizeof(WmState),0))break;
        copy(&wm,(void*)a,sizeof wm);
        return 0;
    }
    case EXIT:p->alive=0;if(current<COUNT)stats.proc[current].alive=0;return 0;
    case REGISTER:{
        // An application registers a file extension it can open.
        if(!current || !(caps&CLIENT) || !valid(a,sizeof(RegReq),1))break;
        RegReq *r=(RegReq*)a;
        char ext[8];ext[0]=0;copyreg_ext(ext,r->ext);
        if(ext[0]=='.' && ext[1]){
            if(regfind(ext)<0 && regCount<MAXREG){
                int i=0;while(ext[i] && i<7){registry[regCount].ext[i]=ext[i];i++;}registry[regCount].ext[i]=0;
                registry[regCount].app=current;regCount++;
            }
            r->app=current;r->result=0;
        }else r->result=-1;
        return 0;
    }
    case REGSET:{
        // A file manager saves the user's "always open with" choice.
        if(!(caps&FILES) || !valid(a,sizeof(RegReq),1))break;
        RegReq *r=(RegReq*)a;
        char ext[8];ext[0]=0;copyreg_ext(ext,r->ext);
        unsigned app=r->app;
        if(ext[0]=='.' && ext[1] && ((app>=1 && app<=3) || app==5 || app==6 || app==7 || app==10)){
            regset(ext,app);r->result=0;
        }else r->result=-1;
        return 0;
    }
    case REGQUERY:{
        if(!(caps&FILES) || !valid(a,sizeof(RegReq),1))break;
        RegReq *r=(RegReq*)a;
        if(r->mask<regCount){
            int i=0;while(registry[r->mask].ext[i] && i<7){r->ext[i]=registry[r->mask].ext[i];i++;}r->ext[i]=0;
            r->app=registry[r->mask].app;r->chosen=regChosen[r->mask];r->result=(int)regCount;
        }else{r->ext[0]=0;r->app=0;r->chosen=0;r->result=(int)regCount;}
        return 0;
    }
    case OPENFILE:{
        // A file manager hands a document to the application the user chose.
        if(!(caps&FILES) || !valid(a,sizeof(OpenReq),0))break;
        OpenReq *o=(OpenReq*)a;
        if(o->vol>1 || o->app<1 || o->app>10 || o->app==4 || o->app==8 || o->app==9)break;
        openPending.valid=1;openPending.vol=o->vol;openPending.inode=o->inode;openPending.app=o->app;
        for(int i=0;i<27 && o->name[i];i++)openPending.name[i]=o->name[i];
        openPending.name[27]=0;
        o->result=0;
        return 0;
    }
    case GETOPEN:{
        if(!current || !valid(a,sizeof(OpenReq),1))break;
        OpenReq *o=(OpenReq*)a;
        if(openPending.valid && openPending.app==current){
            o->vol=openPending.vol;o->inode=openPending.inode;o->app=openPending.app;
            for(int i=0;i<28;i++)o->name[i]=openPending.name[i];
            openPending.valid=0;o->result=0;
        }else o->result=-1;
        return 0;
    }
    }
    return -1;
}
static void tick_housekeeping(void){
    tasks[4].sleeping=0;
    for(unsigned i=0;i<COUNT;i++){
        if(i==4 || i==8 || i==9)continue;
        if(tasks[i].alive && !stats.proc[i].paused && (i<2 || pending[i]) && ticks-heartbeat[i]>350){
            stats.late|=1u<<i;
            if((i>0 && i<8) || i==10)stats.ask|=1u<<i;
        }
    }
    // The render process is a service: it pulls itself back when it dies or
    // stops responding, so losing it only costs the window chrome, never the OS.
    if(tasks[0].alive && ticks-heartbeat[0]>400)stats.late|=1u;
    if(!tasks[0].alive && ticks-restartTime[0]>50){
        restartTime[0]=ticks;
        logline("Render process restarting");
        create(0,VIDEO|INPUT|MODE|POWER,0,0);
        stats.failed&=~1u;stats.late&=~1u;
        stats.recoveries++;stats.lastRecovery=0;
    }
    if(tasks[4].alive && ticks-heartbeat[4]>800){
        logline("Beacon timeout, restarting");
        tasks[4].alive=stats.proc[4].alive=0;
        create(4,SUPERVISE,0,0);
    }
}
static void fault_task(unsigned v,Frame *f){
    Task *p=tasks+current;
    p->alive=0;if(current<10)stats.proc[current].alive=0;
    u64 fault;
    asm volatile("mov %%cr2,%0":"=r"(fault));
    if(current==6 && !(tests&1) && v==13 && f->ip==BASE+14){
        tests|=1;logline("PASS denied input and port IO");
    }else if(current==7 && !(tests&2) && v==14 && fault==BASE && (f->error&7)==7){
        tests|=2;logline("PASS read-only code");
    }else if(current==9 && !(tests&4) && v==14 && fault==SIZE && (f->error&7)==4){
        tests|=4;logline("PASS peer RAM unmapped");
    }else if(current<4 || current==5 || current==6 || current==7 || current==10){
        stats.failed|=1u<<current;logline("User exception");if(current>0)stats.ask|=1u<<current;
    }else if(current==4){
        logline("Beacon exception, restarting");
        create(4,SUPERVISE,0,0);
    }else if(current==8){
        logline("Desktop shell exception, restarting");
        create(8,CLIENT,0,0);
    }else logline("Unexpected user fault");
    if(tests==7)logline("Isolation 3/3");
}
Frame *dispatch(Frame *f){
    unsigned v=f->vector;
    if(v==2 || v==18)fatal(v==2?"NON-MASKABLE INTERRUPT":"MACHINE CHECK",v,(unsigned)f->error,(unsigned)f->ip,0,current);
    if(v>=32 && v<48){
        irq(v-32);
        if(v==32){
            if(f->cs&3)charge();
            if(ticks%100==0){sample();gpu_sample();}
            tasks[0].sleeping=0;
            if(ticks%50==0){tasks[1].sleeping=0;tasks[8].sleeping=0;}
            if(ticks%25==0)tick_housekeeping();
        }
        if(!(f->cs&3) || v!=32)return f;
    } else if(!(f->cs&3)){u64 cr2;asm volatile("mov %%cr2,%0":"=r"(cr2));fatal("KERNEL EXCEPTION",v,(unsigned)f->error,(unsigned)f->ip,(unsigned)cr2,current);}
    Task *p=tasks+current;
    p->saved=f;
    if(v<32) fault_task(v,f);
    else if(v==48){
        f->rax=(u64)(unsigned)syscall(p,(unsigned)f->rax,(u32)f->rbx);
        if(p->alive && !p->sleeping)return f;
    }
    return schedule();
}
void kmain(void){
    serial_init();logline("Statky 64-bit protected mode");
    tables();devices_init();
    video.map=kmap_phys;
    create(0,VIDEO|INPUT|MODE|POWER,0,0);
    create(1,CLIENT|MANAGE,0,0);create(2,CLIENT,0,0);
    // int 48(KEY), require -1, then attempt OUT. Unexpected success hits UD2.
    static const u8 io[]={0xb8,KEY,0,0,0,0xcd,48,0x83,0xf8,0xff,0x74,2,0x0f,0x0b,0xe6,0x80,0x0f,0x0b};
    static const u8 ro[]={0xc6,5,0,0,0,4,0,0x0f,0x0b};
    static const u8 peer[]={0xa1,0,0,0x40,0,0x0f,0x0b};
    create(3,CLIENT|FILES,0,0);
    create(4,SUPERVISE,0,0);
    create(5,CLIENT|MODE,0,0);
    create(6,0,io,sizeof io);create(7,0,ro,sizeof ro);create(9,0,peer,sizeof peer);
    create(8,CLIENT,0,0);
    create(10,CLIENT|FILES,0,0);
    registry[0].ext[0]='.';registry[0].ext[1]='t';registry[0].ext[2]='x';registry[0].ext[3]='t';registry[0].ext[4]=0;
    registry[0].app=7;regChosen[0]=0; // 系统默认关联：.txt 由文件查看器打开
    registry[1].ext[0]='.';registry[1].ext[1]='c';registry[1].ext[2]='m';registry[1].ext[3]='d';registry[1].ext[4]=0;
    registry[1].app=10;regChosen[1]=1; // .cmd 脚本由终端直接运行
    registry[2].ext[0]='.';registry[2].ext[1]='s';registry[2].ext[2]='h';registry[2].ext[3]=0;
    registry[2].app=10;regChosen[2]=1; // .sh 脚本由终端直接运行
    regCount=3;
    period=clock_now();
    Frame *f=activate(0);
    paging=1;
    // Fetch the internet clock before any task runs. The driver only touches
    // its own identity-mapped buffers, so the kernel page directory is fine.
    if(net.ntp && net.link){
        unsigned utc;
        if(net.ntp(&utc)){
            netSynced=1;
            netBase=utc-ticks/100;
            logline("NTP time synced");
        }else logline("NTP failed");
    }
    launch(f);
}




