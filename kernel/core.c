#include "drivers.h"
#include "../drivers/io.h"
static void loghex(const char*,u64,u64,u64);
#include "boot_splash.h"
#include "../common/stksig.h"
enum { VIDEO=1, INPUT=2, CLIENT=4, MANAGE=8, FILES=16, SUPERVISE=32, MODE=64, POWER=128, COUNT=PKG_SLOTS };
// Task 10 is the Terminal; its UI buffer lives at TERMPHYS (0x3400000).
#define TERMPHYS 0x3400000u
// Task slots: 0 Dwm (compositor), 1..3 apps, 4 Beacon, 5..7 apps, 8 Desktop shell,
// 9 peer test, 10 Terminal, 11 Package store, 12..13 installed packages.
// 64-bit interrupt frame as pushed by kernel/entry.S: registers then the CPU frame.
// System applications run as native 64-bit ring-3 PE32+ images; borrowed 32-bit
// PE32 images may still enter through the compatibility-mode code selector.
typedef struct {
    u64 rax,rcx,rdx,rbx,rbp,rsi,rdi,r8,r9,r10,r11,r12,r13,r14,r15;
    u64 vector,error,ip,cs,flags,usp,ss;
} Frame;
typedef struct {
    u64 pml4[512],pdpt[512],pd[4][512],pt[1024];
    u8 stack[12288];
    u8 fx[512] __attribute__((aligned(16)));
    Frame *saved;
    unsigned caps,alive,sleeping,priv;
} __attribute__((aligned(4096))) Task;
// Privilege level a slot starts with (selinux-style labels). Only the SYSTEM
// level may run the network stack, power ops and stop/start other services.
// Only the kernel-pinned compositor and network service are true system
// processes. Every other program starts as an ordinary user; administrator
// privilege is granted per launch only after an explicit UAC-style consent.
static unsigned default_priv(unsigned i){
    if(i==0 || i==SVC_SLOT)return PRIV_SYSTEM;
    return PRIV_USER;
}
static int core_service_slot(unsigned i){return i==0 || i==SVC_SLOT;}
// Per-slot code-signature metadata and pending consent requests.
static unsigned slotReqPriv[COUNT],slotSigStatus[COUNT],slotAlg[COUNT];
static unsigned slotSignedTime[COUNT],slotTsTime[COUNT],slotTsOk[COUNT];
static unsigned slotHasManifest[COUNT],slotUacKeep[COUNT];
static char slotSigner[COUNT][64],slotIssuer[COUNT][64];
static u64 uacQueue;
static unsigned systemBooted;
static AppList apps;
static int slot_admin_required(unsigned i){
    return i<COUNT && i!=9 && !core_service_slot(i) && slotReqPriv[i]==PRIV_ADMIN;
}
static int sig_kread_kernel(void *ctx,unsigned off,void *buf,unsigned n){
    unsigned *id=(unsigned*)ctx;
    return fs_read_at(id[0],id[1],off,(u8*)buf,n);
}
static void slot_clear_sig(unsigned i){
    if(i>=COUNT)return;
    slotReqPriv[i]=slotSigStatus[i]=slotAlg[i]=slotSignedTime[i]=slotTsTime[i]=slotTsOk[i]=0;
    slotHasManifest[i]=slotUacKeep[i]=0;
    slotSigner[i][0]=slotIssuer[i][0]=0;
}
static void slot_capture_sig(unsigned i){
    extern StsResult loaded_sig;
    slot_clear_sig(i);
    slotSigStatus[i]=loaded_sig.status;
    slotReqPriv[i]=loaded_sig.requiredPriv>1u?1u:loaded_sig.requiredPriv;
    slotHasManifest[i]=loaded_sig.hasManifest;
    if(loaded_sig.hasManifest && loaded_sig.manifestIcon<24u && i>=APP_FIRST)
        apps.slot[i].window.icon=loaded_sig.manifestIcon;
    if(loaded_sig.count){
        slotAlg[i]=loaded_sig.sig[0].algorithm;
        slotSignedTime[i]=loaded_sig.sig[0].signedTime;
        slotTsTime[i]=loaded_sig.sig[0].timestampTime;
        slotTsOk[i]=loaded_sig.sig[0].timestampOk;
        for(unsigned k=0;k<64;k++){
            slotSigner[i][k]=loaded_sig.sig[0].signer[k];
            slotIssuer[i][k]=loaded_sig.sig[0].issuer[k];
        }
    }
}
static void svc_init(void);
static int svc_critical(unsigned i);
static Task tasks[COUNT] __attribute__((section(".tasks")));
static inline unsigned taskbit(unsigned i){return i<32?1u<<i:0u;}
static unsigned tests,paging,instance;
static CursorMap cursorMaps[COUNT];
// Current client-area dimensions per fixed slot. The compositor updates these
// when a window is resized; each application reads its own slot through
// WINSIZE_GET and re-lays out its surface at the new logical size.
static unsigned clientW[COUNT],clientH[COUNT];
// Last logical size an application asked for (WINSIZE_GET) and the size of its
// most recent COMMIT. The compositor only reads a client surface when the
// committed dimensions match the window's current client rectangle.
static unsigned gotW[COUNT],gotH[COUNT],surfPacked[COUNT];
static void client_defaults(unsigned i,unsigned *w,unsigned *h){
    *w=0;*h=0;
    switch(i){
    case 1:*w=TW;*h=TH;break;
    case 2:*w=NW;*h=NH;break;
    case 3:*w=FW;*h=FH;break;
    case 5:*w=SW;*h=SH;break;
    case 6:*w=CW;*h=CH;break;
    case 7:*w=VW;*h=VH;break;
    case 10:*w=TW;*h=TH;break;
    case 11:*w=PACKW;*h=PACKH;break;
    }
}
// Client-side logical rectangle for each window slot; installed packages use
// their own window spec, fixed apps use the last size pushed by the compositor.
static void client_size(unsigned i,unsigned *w,unsigned *h);

// 64-bit TSS (104 bytes): RSP0 sits at byte offset 4.
struct tss64 { u32 reserved; u64 rsp0,rsp1,rsp2; u64 reserved2; u64 ist[7]; u64 reserved3; u16 reserved4,iomap; } __attribute__((packed));
// Per-CPU block at physical 0x600000+id*0x1000. Offsets 0x00/0x10/0x18/0x20/
// 0x28 are shared with kernel/entry.S for %gs-relative syscall entry.
typedef struct {
    volatile unsigned current;          // 0x00
    unsigned apic_id;                   // 0x04
    volatile unsigned online;           // 0x08
    unsigned pad0;                      // 0x0c
    volatile u64 user_rsp;              // 0x10
    volatile u64 rsp0;                  // 0x18
    volatile u64 fs_base;               // 0x20
    volatile u64 self;                  // 0x28
    volatile u64 stamp;                 // 0x30
    volatile u64 run_start;             // 0x38
    volatile u64 busy_acc;              // 0x40
    volatile u64 last_used;             // 0x48
    volatile u64 last_sample;           // 0x50
    unsigned kind;                      // 0x58
    volatile unsigned retired;          // 0x5c task stack being retired
    struct tss64 tss;                   // 0x60..0xc7
    u64 gdt[8] __attribute__((aligned(16))); // 0xd0..0x10f
} CpuLocal;
#define CPU_PTR(id) ((CpuLocal*)(0x600000u+(unsigned)(id)*0x1000u))
#define CPU_IDLE_TOP(id) (0x620000u+(unsigned)(id)*0x2000u+0x2000u)
static inline CpuLocal *cpu_self(void){
    CpuLocal *c;asm volatile("mov %%gs:0x28,%0":"=r"(c));return c;
}
static inline unsigned cpu_id(void){return cpu_self()->apic_id;}
#define current (cpu_self()->current)
static const u64 gdt_template[8]={0,0x00af9a000000ffffULL,0x00cf92000000ffffULL,
    0x00cffa000000ffffULL,0x00cff2000000ffffULL,0,0,0x00affa000000ffffULL};
// Boot GDT used by entry32.S before C code runs.
unsigned long long kgdt[8]={0,0x00af9a000000ffffULL,0x00cf92000000ffffULL,0x00cffa000000ffffULL,0x00cff2000000ffffULL,0,0,0x00affa000000ffffULL};
static unsigned long long idt[256][2];
extern u64 vectors[];
void boot_early_irq(unsigned);

extern void launch(Frame *) __attribute__((noreturn));

struct descriptor {u16 limit;u64 base;} __attribute__((packed));
extern void linux_entry(void),compat_entry(void);
static void set_msr(u32 reg,u64 value){
    asm volatile("wrmsr"::"c"(reg),"a"((u32)value),"d"((u32)(value>>32)));
}
static void cpu_build_tables(CpuLocal *c,u32 id,int load_idt){
    c->apic_id=id;c->self=(u64)c;c->retired=0xffu;c->tss.iomap=sizeof c->tss;
    for(int i=0;i<8;i++)c->gdt[i]=gdt_template[i];
    u64 b=(u64)&c->tss;
    c->gdt[5]=0x67ULL|((b&0xffffffULL)<<16)|(0x89ULL<<40)|(((b>>24)&0xffULL)<<56);
    c->gdt[6]=(b>>32)&0xffffffffULL;
    struct descriptor gd={sizeof(c->gdt)-1,(u64)c->gdt};
    if(load_idt){
        struct descriptor id={sizeof(idt)-1,(u64)idt};
        asm volatile("lgdt %0; lidt %1; ltr %%ax"::"m"(gd),"m"(id),"a"(40):"memory");
    }else asm volatile("lgdt %0; ltr %%ax"::"m"(gd),"a"(40):"memory");
    // Reload CS with the kernel 64-bit code selector from the new GDT.
    asm volatile("pushq $0x08; leaq 1f(%%rip),%%rax; pushq %%rax; lretq; 1:\n\t"
                 "mov $0x10,%%ax; mov %%ax,%%ds; mov %%ax,%%es; mov %%ax,%%ss"
                 :::"rax","memory");
    set_msr(0xc0000101,(u64)c);
    set_msr(0xc0000102,0);
}
static void cpu_msrs_and_idt(void){
    u64 cr0,cr4;
    asm volatile("mov %%cr0,%0; mov %%cr4,%1":"=r"(cr0),"=r"(cr4));
    cr0=(cr0&~12ull)|2;cr4|=0x600;
    asm volatile("mov %0,%%cr0; mov %1,%%cr4"::"r"(cr0),"r"(cr4):"memory");
    u32 lo,hi;
    asm volatile("rdmsr":"=a"(lo),"=d"(hi):"c"(0xc0000080));
    set_msr(0xc0000081,8ull<<32);
    set_msr(0xc0000082,(u64)linux_entry);
    set_msr(0xc0000083,(u64)compat_entry);
    set_msr(0xc0000084,0x47700);
    set_msr(0xc0000080,((u64)hi<<32)|lo|1);
    for(int i=0;i<=65;i++){
        u64 off=vectors[i];
        idt[i][0]=(off&0xffffULL)|((u64)0x08<<16)|((u64)(i==48?0xee:0x8e)<<40)|(((off>>16)&0xffffULL)<<48);
        idt[i][1]=off>>32;
    }
}
static void tables(void){
    cpu_msrs_and_idt();
    cpu_build_tables(CPU_PTR(0),0,1);
}
static void cpu_init_ap_arch(unsigned id){
    cpu_msrs_and_idt();
    cpu_build_tables(CPU_PTR(id),id,1);
}
static void copy(void *d,const void *s,unsigned n){
    unsigned words=n/8;
    asm volatile("rep movsq":"+D"(d),"+S"(s),"+c"(words)::"memory");
    n&=7;
    asm volatile("rep movsb":"+D"(d),"+S"(s),"+c"(n)::"memory");
}
// Struct assignments in syscalls lower to memcpy; the kernel is freestanding.
void *memcpy(void *d,const void *s,unsigned n){
    u8 *a=d;const u8 *b=s;
    while(n--)*a++=*b++;
    return d;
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
#define LINUX_OWNER_EXTRA 27u
static unsigned high_base=0x10000000u;
static unsigned slab_base(unsigned i){
    if(i<LINUX_OWNER_EXTRA)return 0x4000000u+i*SIZE;
    return high_base+(i-LINUX_OWNER_EXTRA)*SIZE;
}
// System font store: the kernel loads a packed font family from /System/Fonts
// into a shared 4 MiB physical window and maps it read-only at FONTMAP for
// every ring-3 task. Layout fixed by the pack header:
//   +0x001000 proportional UI atlas (Latin + UI CJK, up to 2 MiB)
//   +0x200000 CJK IME/fallback bitmap atlas  +0x300000 mono atlas
#define FONTMAP 0x0a000000u
#define FONT_PHYS 0x0f000000u
#define FONT_BYTES 0x400000u
typedef struct {u32 magic,version,total,latinOff,latinSize,cjkOff,cjkSize,monoOff,monoSize;char name[24];} FontPack;
static unsigned fontReady;
static int font_try(const char *name){
    char path[48]="/System/Fonts/";unsigned n=14,j=0;
    while(name[j] && n<47)path[n++]=name[j++];
    if(name[j])return 0;
    path[n]=0;
    u32 inode,sz;
    if(fs_lookup(0,path,&inode)<0)return 0;
    sz=fs_size(0,inode);
    if(sz<64 || sz>FONT_BYTES)return 0;
    if(fs_read_at(0,inode,0,(u8*)FONT_PHYS,sz)<0)return 0;
    FontPack *h=(FontPack*)FONT_PHYS;
    if(h->magic!=0x464B5453u || h->version!=1u)return 0;
    if(h->total<64 || h->total>sz || h->total>FONT_BYTES)return 0;
    if(h->latinOff!=0x1000u || h->cjkOff!=0x200000u || h->monoOff!=0x300000u)return 0;
    if(!h->latinSize || h->latinOff+h->latinSize>h->cjkOff)return 0;
    if(!h->cjkSize || h->cjkOff+h->cjkSize>h->monoOff)return 0;
    if(!h->monoSize || h->monoOff+h->monoSize>h->total)return 0;
    return 1;
}
static void fonts_init(void){
    // Installed HarmonyOS UI font first, then a user override, then the
    // built-in language fallback. Any valid pack dropped into /System/Fonts
    // named ui.fnt takes effect without rebuilding the kernel.
    if(font_try("HarmonyOS.fnt")){
        fontReady=1;logline("Fonts: loaded /System/Fonts/HarmonyOS.fnt");return;
    }
    if(font_try("ui.fnt")){
        fontReady=1;logline("Fonts: loaded /System/Fonts/ui.fnt");return;
    }
    if(font_try("zh-CN.fnt")){
        fontReady=1;logline("Fonts: fallback /System/Fonts/zh-CN.fnt");return;
    }
    logline("Fonts: no usable font in /System/Fonts");
}
/* Single shared native system library. Loaded once into a free physical
 * window above the task slabs; every task page table maps the same pages
 * (RO code/rodata + RW data), like a Windows DLL at its preferred base. */
#define SK_LIB_BASE  0x05000000u
#define SK_LIB_PHYS  0x0D000000u
#define SK_LIB_SIZE  0x00200000u
/* Private writable SDK data pool: one 1 MiB copy per dynamic app slot
 * (APP_FIRST..LINUX_OWNERS-1), followed by one 4 KiB page table each. */
#define SK_PRIV_DATA 0x0D200000u
#define SK_PRIV_PT   0x0E000000u
static int sdkReady;
// One shared page table describes the statky.slib window for every process
// (identical VA->PA, RO code + RW data), so no per-task page table is needed.
static u64 sdk_libpt[512] __attribute__((aligned(4096)));
static int sdk_init(void){
    u32 inode=0,sz=0;
    if(fs_lookup(0,"/System/Lib/statky.slib",&inode)<0)return 0;
    sz=fs_size(0,inode);
    if(sz<0x200 || sz>SK_LIB_SIZE)return 0;
    for(unsigned i=0;i<SK_LIB_SIZE;i+=4)*(volatile u32*)(SK_LIB_PHYS+i)=0;
    if(fs_read_at(0,inode,0,(u8*)SK_LIB_PHYS,sz)<0)return 0;
    const u32 *h=(const u32*)SK_LIB_PHYS;
    if(h[0]!=0x494c4b53u || h[1]!=0x00003142u || h[2]!=1u ||
       h[3]!=0x100u || h[4]!=0x100u || h[6]!=0x100000u ||
       h[8]>SK_LIB_SIZE)return 0;
    for(unsigned j=0;j<256;j++)sdk_libpt[j]=(u64)(SK_LIB_PHYS+j*4096)|5;
    for(unsigned j=0;j<256;j++)sdk_libpt[256+j]=(u64)(SK_LIB_PHYS+0x100000+j*4096)|7;
    sdkReady=1;
    logline("SDK: loaded /System/Lib/statky.slib");
    return 1;
}
// Slots 0..26 own low 4 MiB slabs (64..172 MiB), window surfaces for
// slots 11..26 follow at 172..204 MiB.  Slots 27..31 live in the reserved
// high block described by linux_vm_init(): slabs, then surfaces, private SDK
// data and page tables; 32..63 remain Linux thread slots.
static unsigned pkgwin_phys(unsigned i){
    if(i<LINUX_OWNER_EXTRA)return 0xAC00000u+(i-PACK_SLOT)*0x200000u;
    return high_base+0x01400000u+(i-LINUX_OWNER_EXTRA)*0x200000u;
}
static void map_scratch(u64 phys){
    u64 *pd=tasks[current].pd[0];
    u64 p=phys&~0x1fffffull;
    pd[24]=p|0x83;pd[25]=(p+0x200000)|0x83;
    asm volatile("invlpg (%0)"::"r"(0x3000000u):"memory");
    asm volatile("invlpg (%0)"::"r"(0x3200000u):"memory");
}
static void map_page2m(Task *p,u64 va,u64 pa,u64 flags){
    p->pd[(va>>30)&3][(va>>21)&511]=((u64)pa&~0x1fffffULL)|flags;
}
static void * SYSV kmap_phys64(u64 phys){
    map_scratch(phys);
    return (void*)(0x3000000ull+(phys&0x1fffffull));
}
static void * SYSV kmap_phys(u32 phys){ return kmap_phys64(phys); }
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
// ---- Service registry -----------------------------------------------------
// Every kernel driver is a driver service; each privileged system process is a
// process service. The task manager lists them (like Windows 服务主机).
static ServiceInfo svcReg[SVC_MAX];
static unsigned svcN;
static int svc_critical(unsigned i){
    for(unsigned k=0;k<svcN;k++)
        if(svcReg[k].kind==SVC_PROCESS && svcReg[k].slot==i && svcReg[k].critical)return 1;
    return 0;
}
static void svc_add(const char *id,const char *name,unsigned kind,unsigned slot,unsigned autoStart,unsigned critical){
    if(svcN>=SVC_MAX)return;
    ServiceInfo *s=&svcReg[svcN++];
    unsigned i=0;for(;i+1<sizeof s->id && id[i];i++)s->id[i]=id[i];s->id[i]=0;
    i=0;for(;i+1<sizeof s->name && name[i];i++)s->name[i]=name[i];s->name[i]=0;
    s->kind=kind;s->slot=slot;s->autoStart=autoStart;s->critical=critical;s->running=0;
}
static void svc_at(ServiceInfo *d,const ServiceInfo *s){
    unsigned i=0;for(;i<sizeof d->id;i++)d->id[i]=s->id[i];
    for(i=0;i<sizeof d->name;i++)d->name[i]=s->name[i];
    d->kind=s->kind;d->slot=s->slot;d->autoStart=s->autoStart;d->critical=s->critical;d->running=s->running;
}
// Service registry setup: kernel drivers are always driver services; the
// network service is hosted by the NetSvc service host. Ordinary processes
// (explorer, terminal, store...) are processes, not services.
static void svc_init(void){
    svcN=0;
    svc_add("display","Canvas.skd",SVC_DRIVER,0,1,0);
    svc_add("input","Pointer.skd",SVC_DRIVER,0,1,0);
    svc_add("netdrv","Net.skd",SVC_DRIVER,0,1,0);
    // The network service host cannot be relaunched by the kernel, so stopping
    // it is fatal.
    svc_add("netsvc","网络服务",SVC_PROCESS,SVC_SLOT,1,1);
}
// ---- User-mode network service mailbox ------------------------------------
// Applications may call NETREQ/NETPOLL/NETREPLY. The kernel brokers the request
// to the NetSvc process (slot SVC_SLOT), which owns the only path to drivers.
static struct { unsigned active,taken,owner; NetReq req; } netReq;
static unsigned netDone;
static NetReq netReply;
// Large network payloads (HTTP bodies) travel through this kernel buffer so
// NetSvc can return multi-kilobyte pages to the owning browser process.
#define NET_DATA_MAX 524288
static u8 netData[NET_DATA_MAX];
static unsigned netDataLen;
static unsigned heartbeat[COUNT],pending[COUNT],wakeAt[COUNT];
static unsigned events[COUNT][64],head[COUNT],tail[COUNT],request;
// Package processes: per-slot grant mask (copied from the store at start).
static unsigned pkgGrant[PKG_MAX];
static WmState wm;
static u32 elapsed[COUNT],period,idle;
static volatile u32 bkl_lock;
static unsigned task_owner[COUNT];
static u8 task_pref[COUNT],task_slice[COUNT];
static void bkl_acquire(void){while(__atomic_exchange_n(&bkl_lock,1,__ATOMIC_ACQUIRE))asm volatile("pause");}
static void bkl_release(void){__atomic_store_n(&bkl_lock,0,__ATOMIC_RELEASE);}
// File association registry: extension -> application id.
#define MAXREG 16
static struct { char ext[8]; unsigned app; } registry[MAXREG];
static unsigned regChosen[MAXREG];
static unsigned regCount;
static struct { unsigned valid,vol,inode,app; char name[28]; } openPending;
// 文件浏览对话框：浏览窗口由调用方进程自己用 create_window() 申请
// （见 user/filedlg.h），内核只提供窗口/输入机制，不参与浏览逻辑。
// Terminal service mailbox: a program submits one command, Terminal executes
// it and fills the reply. See TermReply in abi.h.
static char termCmd[TERM_CMD+1];
static unsigned termCmdBusy;
static char termReply[TERM_TEXT];
static unsigned termReplyLen,termReplyDone;
// ---- Accounts and roles ---------------------------------------------------
// Local account table. Passwords are never stored in the clear: each slot
// holds FNV-1a("StatkyOS-0.5-acct" | slot | password) folded to a non-zero
// 32-bit value. The slot number is part of the hash, so deleting an account
// only clears its slot and never shifts the others.
struct account { char name[16]; u32 hash; u8 role,flags,used,uid; };
static struct account accts[MAXACCT];
static unsigned acctCount,sessionAcct=1,sessionRole=ROLE_ADMIN,sessionUid=2;
static char sessionName[16]="Administrator";
// While Terminal serves a TERMSUBMIT request it acts with the submitter's
// role instead of its own, so the mailbox cannot be used to borrow Terminal's
// file-system capability.
static unsigned termApiActive,termApiRole,termApiUid;
static unsigned authFails,authFailTick;
static void scpy_n(char *d,const char *s,unsigned max){unsigned i=0;for(;i+1<max && s[i];i++)d[i]=s[i];if(max)d[i]=0;}
static int lowerc(int c);
static int str_eq_ci(const char *a,const char *b,unsigned max){
    unsigned i=0;
    for(;i<max;i++){
        int x=lowerc((u8)a[i]),y=lowerc((u8)b[i]);
        if(x!=y)return 0;
        if(!x)return 1;
    }
    return 1;
}
static void logcat(const char *a,const char *b){
    char buf[96];unsigned n=0;
    while(*a && n<94)buf[n++]=*a++;
    while(*b && n<94)buf[n++]=*b++;
    buf[n]=0;logline(buf);
}
static u64 tr_buf[96][3];static unsigned tr_pos;
static void loghex(const char *tag,u64 a,u64 b,u64 c){
    char buf[96];unsigned n=0;
    while(*tag && n<90)buf[n++]=*tag++;
    u64 v[3]={a,b,c};const char *sep=" ";
    for(unsigned k=0;k<3;k++){
        const char *s=sep;while(*s && n<92)buf[n++]=*s++;
        const char *h="0123456789ABCDEF";char tmp[16];unsigned m=0;
        if(!v[k])tmp[m++]='0';
        while(v[k]){tmp[m++]=h[v[k]&15];v[k]>>=4;}
        while(m && n<94)buf[n++]=tmp[--m];
    }
    buf[n]=0;logline(buf);
}
void bad_restore(Frame *f){
    loghex("BADFRAME cs/ss/ip",f->cs,f->ss,f->ip);
    loghex("BADFRAME ax/bx/di",f->rax,f->rbx,f->rdi);
    loghex("BADFRAME fl/usp",f->flags,f->usp,f->vector);
    fatal("BAD USER FRAME",0x42444652,(unsigned)f->cs,(unsigned)f->ip,(unsigned)f->ss,current);
}
static u32 acct_hash(unsigned slot,const char *pw){
    u32 h=2166136261u;
    const char *tag="StatkyOS-0.5-acct";
    for(const char *p=tag;*p;p++){h^=(u8)*p;h*=16777619u;}
    h^=slot;h*=16777619u;
    for(const char *p=pw;*p;p++){h^=(u8)*p;h*=16777619u;}
    h^=h>>15;h*=2246822519u;h^=h>>13;
    return h|1u;
}
static int acct_find(const char *name){
    if(!name[0])return -1;
    for(unsigned k=0;k<MAXACCT;k++)
        if(accts[k].used && str_eq_ci(accts[k].name,name,15))return (int)k;
    return -1;
}
static int acct_add(const char *name,const char *pw,unsigned role,unsigned flags){
    if(acct_find(name)>=0)return -1;
    for(unsigned k=0;k<MAXACCT;k++){
        if(accts[k].used)continue;
        scpy_n(accts[k].name,name,16);
        accts[k].hash=acct_hash(k,pw);
        accts[k].role=(u8)role;accts[k].flags=(u8)flags;accts[k].used=1;
        // UID 0 is reserved for the built-in SYSTEM (特殊权限) account; other
        // accounts get a stable UID derived from their slot (1 unused).
        accts[k].uid=(u8)(k==0?0:(k+1));
        acctCount++;
        return (int)k;
    }
    return -2;
}
// Resolve a file owner UID to its account slot / name / role.
static int uid_slot(unsigned uid){
    if(uid==0)return 0;
    unsigned k=uid-1;
    return (k<MAXACCT && accts[k].used)?(int)k:-1;
}
static void uid_name(unsigned uid,char *out,unsigned max){
    int k=uid_slot(uid);
    if(k<0){scpy_n(out,"SYSTEM",max);return;}
    scpy_n(out,accts[k].name,max);
}
static unsigned uid_role(unsigned uid){
    int k=uid_slot(uid);
    return k<0?ROLE_SYSTEM:(unsigned)accts[k].role;
}
static unsigned acct_admins(void){
    unsigned n=0;
    for(unsigned k=0;k<MAXACCT;k++)if(accts[k].used && !(accts[k].flags&ACCT_DISABLED) && accts[k].role>=ROLE_ADMIN)n++;
    return n;
}
static void session_set(unsigned k){
    sessionAcct=k;sessionRole=accts[k].role;sessionUid=accts[k].uid;scpy_n(sessionName,accts[k].name,16);
}
static void acct_init(void){
    acct_add("SYSTEM","statky-root",ROLE_SYSTEM,ACCT_BUILTIN);
    acct_add("Administrator","statky",ROLE_ADMIN,ACCT_BUILTIN);
    acct_add("Yinbo","silverfox",ROLE_ADMIN,0);
    acct_add("User","statky",ROLE_USER,0);
    acct_add("Guest","",ROLE_GUEST,0);
    session_set(1); // 默认会话：Administrator
}
// Role/UID used for permission checks: the active session, or the caller on
// whose behalf Terminal is currently executing a mailbox command.
static unsigned effective_role(void){return termApiActive?termApiRole:sessionRole;}
static unsigned effective_uid(void){return termApiActive?termApiUid:sessionUid;}
static int can_write_vol(unsigned vol){
    unsigned r=effective_role();
    return vol?r>=ROLE_USER:r>=ROLE_ADMIN;
}
static int can_perm(int vol,u32 inode,unsigned op){
    return fs_perm(vol,inode,effective_uid(),effective_role(),op);
}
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
u32 clock_now(void){
    u32 lo,hi;asm volatile("rdtsc":"=a"(lo),"=d"(hi));return (hi<<22)|(lo>>10);
}
static void charge(void){
    CpuLocal *c=cpu_self();
    unsigned now=clock_now();
    elapsed[current]+=now-(u32)c->stamp;
    c->stamp=now;
}
// ---- Multicore bring-up ----------------------------------------------------
// APs are woken with INIT-SIPI-SIPI and enter the same scheduler as the BSP.
// Only the BSP receives the PIT IRQ; APs poll while idle. All kernel entry is
// serialized by a global kernel lock while user-mode code runs in parallel.
extern u8 ap_tramp_start[],ap_tramp_end[],ap_pm32[],ap_lm64[];
static unsigned cpuCount=1,cpuBspApic=0;
static volatile unsigned smp_go;
static void ap_sched_loop(unsigned id);
void ap_main(unsigned id);
static void apic_write(u32 off,u32 v){*(volatile u32*)(0xfee00000u+off)=v;}
static u32 apic_read(u32 off){return *(volatile u32*)(0xfee00000u+off);}
static void apic_send(unsigned id,u32 lo){
    for(int i=0;i<100000 && (apic_read(0x300)&0x1000);i++);
    apic_write(0x310,id<<24);apic_write(0x300,lo);
    for(int i=0;i<100000 && (apic_read(0x300)&0x1000);i++);
}
static void cpu_delay(unsigned n){for(volatile unsigned i=0;i<n;i++)asm volatile("pause");}
static void smp_refresh(void){
    unsigned n=0;
    for(unsigned i=0;i<SMP_MAX;i++){
        CpuLocal *c=CPU_PTR(i);
        if(c->online){n++;c->kind=0;stats.cpuKind[i]=0;}
        else stats.coreLoad[i]=0;
    }
    if(n){cpuCount=n;stats.cpuCount=n;}
}
static void smp_init(void){
    for(unsigned a=0x7000;a<0x8000;a+=4)*(volatile u32*)a=0;
    copy((void*)0x7000,ap_tramp_start,(unsigned)(ap_tramp_end-ap_tramp_start));
    *(volatile u32*)0x77e0=0x7000u+(u32)(ap_pm32-ap_tramp_start);
    *(volatile u16*)0x77e4=0x08;
    *(volatile u32*)0x77e8=0x7000u+(u32)(ap_lm64-ap_tramp_start);
    *(volatile u16*)0x77ec=0x18;
    *(volatile u16*)0x77f0=39;*(volatile u32*)0x77f2=0x7800;
    volatile u64 *g=(volatile u64*)0x7800;
    g[0]=0;g[1]=0x00cf9a000000ffffULL;g[2]=0x00cf92000000ffffULL;
    g[3]=0x00af9a000000ffffULL;g[4]=0x00cf92000000ffffULL;
    u32 lo,hi;asm volatile("rdmsr":"=a"(lo),"=d"(hi):"c"(0x1b));
    lo=(lo&0xfff00000u)|0xfee00000u|0x800u;
    asm volatile("wrmsr"::"c"(0x1b),"a"(lo),"d"(hi));
    apic_write(0xf0,0x1ff);
    cpuBspApic=(apic_read(0x20)>>24)&0xff;
    CpuLocal *m0=CPU_PTR(0);m0->online=1;m0->apic_id=cpuBspApic;m0->kind=0;
    cpuCount=1;
    for(unsigned id=1;id<SMP_MAX;id++){
        CpuLocal *m=CPU_PTR(id);m->online=0;
        apic_send(id,0x00004500u);cpu_delay(300000);
        apic_send(id,0x00008500u);cpu_delay(300000);
        apic_send(id,0x00004607u);cpu_delay(200000);
        apic_send(id,0x00004607u);
        int ok=0;
        for(unsigned t=0;t<2000000;t++){if(CPU_PTR(id)->online){ok=1;break;}asm volatile("pause");}
        if(ok){CPU_PTR(id)->online=1;CPU_PTR(id)->kind=0;cpuCount++;}
    }
    for(unsigned i=0;i<SMP_MAX;i++){
        CpuLocal *c=CPU_PTR(i);
        c->kind=0;
        stats.cpuKind[i]=0;
        stats.coreLoad[i]=0;
    }
    smp_refresh();
    loghex("SMP online/requested",cpuCount,SMP_MAX,0);
    logline(cpuCount<=1?"SMP: single core":"SMP: symmetric cores online");
}
static void sample(void){
    smp_refresh();
    unsigned now=clock_now(),dt=now-period;
    if(!dt)return;
    unsigned load_sum=0,load_n=0;
    for(unsigned id=0;id<SMP_MAX;id++){
        CpuLocal *c=CPU_PTR(id);
        if(!c->online)continue;
        u64 used=c->busy_acc+(c->run_start?now-(u32)c->run_start:0);
        u64 du=c->last_used&&used>c->last_used?used-c->last_used:0;
        u64 ds=c->last_sample&&now>(u32)c->last_sample?now-(u32)c->last_sample:dt;
        unsigned load=ds?(unsigned)(du*100/ds):0;
        if(load>100)load=100;
        c->last_used=used;c->last_sample=now;stats.coreLoad[id]=load;
        load_sum+=load;load_n++;
    }
    stats.cpu=load_n?load_sum/load_n:0;
    stats.idleCPU=100-stats.cpu;
    stats.cpuCount=cpuCount;
    for(int i=0;i<COUNT;i++){
        stats.proc[i].cpu=elapsed[i]*100u/dt;
        elapsed[i]=0;
    }
    period=now;idle=0;
}
// Reserve room for loader errors even when clients fill their quota.
// Never retain client pointers or let a caller choose recovery actions.
enum { MSG_CAP=16 };
static MessageEvent messages[MSG_CAP];
static unsigned msgHead,msgCount,msgSerial;
static int message_string(char *out,const char *in,unsigned size){
    unsigned i=0;
    while(i<size && in[i]){
        unsigned c=(u8)in[i],n=c<128?1:c>=194&&c<=223?2:c>=224&&c<=239?3:0;
        if(!n || i+n>=size)return 0;
        if(n==3 && ((c==224 && (u8)in[i+1]<160) || (c==237 && (u8)in[i+1]>=160)))return 0;
        for(unsigned j=1;j<n;j++)if((in[i+j]&192)!=128)return 0;
        for(unsigned j=0;j<n;j++){out[i]=(u8)in[i]<32?' ':in[i];i++;}
    }
    if(i>=size)return 0;
    out[i]=0;return 1;
}
static int post_box(unsigned owner,unsigned kind,const char *title,const char *text){
    if(kind>MSG_ERROR || !text[0])return -1;
    if(msgCount>=MSG_CAP || (owner && msgCount>=MSG_CAP-4))return -2;
    if(owner){
        unsigned outstanding=0;
        for(unsigned i=0;i<msgCount;i++)if(messages[(msgHead+i)%MSG_CAP].owner==owner)outstanding++;
        if(outstanding>=3)return -2;
    }
    MessageEvent *e=&messages[(msgHead+msgCount)%MSG_CAP];
    if(!message_string(e->box.title,title,sizeof e->box.title) ||
       !message_string(e->box.text,text,sizeof e->box.text))return -1;
    e->owner=owner;e->box.kind=kind;e->seq=++msgSerial;
    msgCount++;tasks[0].sleeping=0;
    return 0;
}
static const char *const systemImages[PKG_SLOT0]={"/System/Apps/Prism.stx","/System/Apps/Pulse.stx","/System/Apps/Memo.stx","/System/Apps/Atlas.stx","/System/Apps/Beacon.stx","/System/Apps/Settings.stx","/System/Apps/Tools.stx","/System/Apps/Viewer.stx","/System/Apps/Desktop.stx","/System/Apps/Unused.stx","/System/Apps/Terminal.stx","/System/Apps/Package.stx"};
static void client_size(unsigned i,unsigned *w,unsigned *h){
    if(i>=APP_FIRST){
        if(i>=COUNT){*w=0;*h=0;return;}
        *w=apps.slot[i].window.w;*h=apps.slot[i].window.h;
        if(!*w||!*h){*w=PKGW;*h=PKGH;}return;
    }
    if(i<COUNT && clientW[i] && clientH[i]){*w=clientW[i];*h=clientH[i];return;}
    client_defaults(i,w,h);
}
static struct {unsigned vol,debVol,debNode;char path[128],args[160];} images[COUNT];
static struct {unsigned valid;SigViewReq req;SigQuery query;} sigViews[COUNT];
extern unsigned loaded_linux;
#include "linux.h"
#include "win32.h"
static void create(unsigned i,unsigned caps,const u8 *image,unsigned bytes){
    if(i>=LINUX_OWNERS)panic("Task slot has no slab");
    Task *p=tasks+i;
    if(i<COUNT){cursorMaps[i].count=0;cursorMaps[i].override=0;gotW[i]=0;gotH[i]=0;surfPacked[i]=0;}
    elapsed[i]=0;
    if(i<COUNT){slot_clear_sig(i);uacQueue&=~(1ULL<<i);slotUacKeep[i]=0;}
    linux_release(i);
    mm_owner[i]=i;linux_fs[i]=0;wait_kind[i]=0;wait_deadline[i]=0;
    clear_tid[i]=0;robust_head[i]=0;linux_tid[i]=0;
    for(unsigned j=0;j<sizeof(LinuxState);j++)((volatile u8*)&linux_state[i])[j]=0;
    for(unsigned j=0;j<sizeof(WinState);j++)((volatile u8*)&win_state[i])[j]=0;
    p->pd[0][2]=p->pd[0][3]=0;
    for(unsigned j=0;j<sizeof p->fx;j++)((volatile u8*)p->fx)[j]=0;
    *(u16*)p->fx=0x37f;
    *(u32*)(p->fx+24)=0x1f80;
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
    // Task tables and interrupt stacks occupy a separate supervisor-only page.
    p->pml4[0]=(u64)p->pdpt|7;
    for(int k=0;k<4;k++)p->pdpt[k]=(u64)p->pd[k]|7;
    map_page2m(p,0x1000000,0x1000000,0x83);
    for(unsigned addr=0x1200000;addr<0x1c00000;addr+=0x200000)
        map_page2m(p,addr,addr,0x83);
    // Large kernel tables (dynamic frame pool + 128 MiB VM windows) live in
    // .bigmem at 8..16 MiB and must stay visible under every task CR3.
    for(unsigned addr=0x800000;addr<0x1000000;addr+=0x200000)
        map_page2m(p,addr,addr,0x83);
    map_page2m(p,0,0,0x83);
    map_page2m(p,0x200000,0x200000,0x83);
    map_page2m(p,0x600000,0x600000,0x83); // AP mailboxes/stacks (SMP)
    for(unsigned a=SK_LIB_PHYS;a<SK_PRIV_DATA+0x1000000u;a+=0x200000u)
        map_page2m(p,a,a,0x83); // supervisor window for SDK library + private data pool
    // Supervisor identity window for the five high slots (slabs, surfaces,
    // private SDK copies and their page tables).  ISO boot keeps its 64 MiB
    // volume window at 0x10000000..0x14000000, so high_base shifts above it.
    for(unsigned addr=high_base;addr<high_base+0x2400000u;addr+=0x200000)
        map_page2m(p,addr,addr,0x83);
    map_page2m(p,0xfee00000u,0xfee00000u,0x9b); // local APIC MMIO (IPI/EOI)
    if(fontReady){
        map_page2m(p,FONTMAP,FONT_PHYS,0x85);
        map_page2m(p,FONTMAP+0x200000,FONT_PHYS+0x200000,0x85);
    }
    // The 4 MiB user region spans two 2 MiB PDEs; pt[0..511] and pt[512..1023]
    // are the two page tables behind them.
    p->pd[0][BASE>>21]=(u64)&p->pt[0]|7;
    p->pd[0][(BASE>>21)+1]=(u64)&p->pt[512]|7;
    for(unsigned j=0;j<1024;j++)p->pt[j]=j==992?0:((u64)phys+j*4096)|7;
    if(sdkReady){
        // SDK writable data is private per dynamic app process (like a DLL's
        // private data). Keep the pool in the free physical gap below the
        // framebuffer scratch area; every task identity-maps it supervisor-only
        // so creates performed from a running task can fill the copy too.
        if(i>=APP_FIRST && i<LINUX_OWNERS){
            unsigned k=(unsigned)i-(unsigned)APP_FIRST;
            unsigned dp=SK_PRIV_DATA+k*0x100000u;
            unsigned tp=SK_PRIV_PT+k*0x1000u;
            if(k>=12){
                unsigned e=k-12;
                dp=high_base+0x01E00000u+e*0x100000u;
                tp=high_base+0x02300000u+e*0x1000u;
            }
            copy((void*)dp,(const void*)(SK_LIB_PHYS+0x100000u),0x100000u);
            u64 *spt=(u64*)tp;
            for(unsigned j=0;j<256;j++){
                spt[j]=(u64)(SK_LIB_PHYS+j*4096u)|5;
                spt[256+j]=(u64)(dp+j*4096u)|7;
            }
            p->pd[0][SK_LIB_BASE>>21]=(u64)tp|7;
        }else{
            p->pd[0][SK_LIB_BASE>>21]=(u64)&sdk_libpt[0]|7;
        }
    }
    if(gpu_mmio)map_page2m(p,gpu_mmio,gpu_mmio,0x9b);
    if(net.mmio)map_page2m(p,net.mmio,net.mmio,0x9b);
    map_page2m(p,video.base,video.base,video.wc?0x83:0x9b); // MTRR WC 写合并，失败则回退未缓存
    map_page2m(p,video.base+0x200000,video.base+0x200000,video.wc?0x83:0x9b);
    if(video.fifoPhys){u32 fp=video.fifoPhys&~0x1fffffu;map_page2m(p,fp,fp,0x9b);}
    if(*(volatile u32*)0x500==0x314f5349u){
        // ISO boot: the El Torito loader leaves the disk 0 image (vol.img) at
        // payload_base. Map 64 MiB at 0x10000000 in every address space; fs.c
        // reads ISO sectors straight from this window. Keep this window clear
        // of APPBUF (0x7800000..0x9A00000) or the compositor's app surfaces
        // overwrite the volume mapping and dynamically launched apps fail.
        unsigned pb=payload_base();
        for(unsigned k=0;k<32;k++)
            map_page2m(p,0x10000000u+k*0x200000u,pb+(u64)k*0x200000u,0x83);
    }else{
        unsigned pb=payload_base();
        for(unsigned k=0;k<4;k++)
            map_page2m(p,0x3800000u+k*0x200000u,pb+(u64)k*0x200000u,0x83); // ISO 引导时的模块镜像区
    }
    if(!i){
        // Physical 56..60 MiB between the terminal and the second screenshot.
        map_page2m(p,UNDERLAY,0x3800000,0x87);
        map_page2m(p,UNDERLAY+0x200000,0x3a00000,0x87);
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
        map_page2m(p,0x6800000,0x3800000,0x87); // GPU 3D 暂存区（4MB 空闲物理区）
        map_page2m(p,0x6a00000,0x3a00000,0x87);
        map_page2m(p,TERMBUF,TERMPHYS,0x87); // 终端窗口缓冲区（48MB 空闲区）
        map_page2m(p,TERMBUF+0x200000,TERMPHYS+0x200000,0x87);
        // Compositor window-frame scratch (4 MiB) lives in the free physical
        // window just below the font pack, so resized windows are never limited
        // by Prism's module BSS budget.
        map_page2m(p,FRAMEBUF,0x0e800000u,0x87);
        map_page2m(p,FRAMEBUF+0x200000,0x0ea00000u,0x87);
        // Package windows: the compositor reads the tail of each package slab,
        // where the package process drew at PKGSURF inside its own address space.
        for(unsigned j=PACK_SLOT;j<LINUX_OWNERS;j++){
            unsigned buf=j==PACK_SLOT?PACKBUF:j<APP_FIRST?PKGBUF0+(j-PKG_SLOT0)*0x200000:APPBUF(j);
            map_page2m(p,buf,pkgwin_phys(j),0x85);
        }
    }else if(i>=1 && i<=3){
        map_page2m(p,(8+i)*SIZE,(8+i)*SIZE,0x83);
        map_page2m(p,(8+i)*SIZE+0x200000,(8+i)*SIZE+0x200000,0x83);
    }else if(i==5 || i==6){
        unsigned addr=(4+i)*SIZE;
        map_page2m(p,addr,addr,0x83);
        map_page2m(p,addr+0x200000,addr+0x200000,0x83);
    }else if(i==7){
        map_page2m(p,ATLAS,0x2c00000,0x83);
        map_page2m(p,ATLAS+0x200000,0x2e00000,0x83);
    }else if(i==8){
        map_page2m(p,BACK,0x2000000,0x87);
        map_page2m(p,BACK+0x200000,0x2200000,0x87);
    }else if(i==10){
        map_page2m(p,TERMPHYS,TERMPHYS,0x83);  // 终端输出缓冲区（COMMIT 目标）
        map_page2m(p,TERMPHYS+0x200000,TERMPHYS+0x200000,0x83);
    }
    // Every dynamic/package slot owns a private 2 MiB window surface at PKGSURF.
    if(i>=PACK_SLOT)map_page2m(p,PKGSURF,pkgwin_phys(i),0x87);
    Frame *f=(Frame*)(p->stack+sizeof p->stack)-1;
    for(unsigned j=0;j<sizeof *f;j++)((u8*)f)[j]=0;
    if(image){copy((void*)dst,image,bytes);p->pt[0]&=~2ULL;f->ip=BASE;}
    else{
        char pkgPath[64];
        unsigned vol=0;
        const char *path=0;
        if(i==SVC_SLOT)path="/System/Apps/NetSvc.stx";
        else if(i<PKG_SLOT0)path=systemImages[i];
        else if(i>=APP_FIRST){
            path=images[i].path;vol=images[i].vol;
            apps.slot[i].window=(WindowSpec){PKGW,PKGH,5,{0}};
        }else{
            // A package process always runs the main module inside its fixed
            // install directory /Apps/<id> (the APK-style install location).
            int idx=i-PKG_SLOT0;
            const char *pid=pkg_id(idx);
            const char *pmain=pkg_main(idx);
            if(!pid[0] || !pkg_load(idx)){if(paging)unmap_scratch();p->caps=caps;p->alive=0;p->sleeping=0;p->saved=0;stats.proc[i]=(Process){0,0,0,0,0,0,0,0};return;}
            pkgGrant[idx]=pkg_perms(idx);
            unsigned n=0;
            const char *pre="/Apps/";
            while(pre[n]){pkgPath[n]=pre[n];n++;}
            for(unsigned k=0;pid[k] && n<40;k++){pkgPath[n]=pid[k];n++;}
            pkgPath[n++]='/';
            for(unsigned k=0;pmain[k] && n<63;k++){pkgPath[n]=pmain[k];n++;}
            pkgPath[n]=0;
            path=pkgPath;
        }
        if(i<APP_FIRST || i==SVC_SLOT || i==BROWSER_SLOT){
            const char *name=path;
            for(unsigned j=0;path[j];j++)if(path[j]=='/')name=path+j+1;
            message_string(apps.slot[i].name,name,sizeof apps.slot[i].name);
        }
        linux_build_slot=i;
        f->ip=load_volume(vol,path,dst,BASE,0x3e0000,p->pt);
        if(loaded_linux && (i==SVC_SLOT || i<APP_FIRST))f->ip=0;
        if(win_load.active && f->ip)win32_init_process(i,(u8*)(u64)dst);
        linux_image_finish(i,f->ip!=0);
        if(!f->ip){
            const char *why=load_error==4?"未找到此程序需要的 Linux 动态链接器。":load_error==3?"无法加载 Linux x86-64 ELF。请检查地址、映像大小和动态库依赖。":load_error==1?"找不到该文件。它可能已被移动、重命名或删除。":"无法加载此程序。请检查 Statky 应用格式和映像大小。";
            if(!exec_args.active && post_box(0,MSG_ERROR,path,why))post_box(0,MSG_ERROR,"加载失败",why);
            if(paging)unmap_scratch();
            p->caps=caps;p->alive=0;p->sleeping=0;p->saved=0;
            stats.proc[i]=(Process){0,0,0,0,0,0,++instance,0};
            if(load_error!=4)logline("Bad module image");
            logline(path);
            logline(load_error==4?"Missing Linux interpreter":load_error==1?"Module path not found":load_error==3?"Invalid ELF":"Invalid module or read failure");
            return;
        }
        if(!image)slot_capture_sig(i);
        if(i<4 || i>=5)head[i]=tail[i]=0;
        if(i==10){termCmdBusy=0;termApiActive=0;termReplyLen=termReplyDone=0;}
        heartbeat[i]=ticks;pending[i]=0;wakeAt[i]=0;
        {
            // Report the module's own mapped size: PE image + stack + private
            // framebuffer regions that only this process owns.
            unsigned kb=loaded_kb+(sizeof p->stack>>10);
            if(i==0)kb+=4*SIZE/1024;      // compositor: canvas, back buffer, window slots
            stats.proc[i]=(Process){1,0,0,0,kb,0,++instance,loaded_pe32?1u:0u};
        }
    }
    apps.slot[i].instance=stats.proc[i].instance;
    f->cs=loaded_x64?0x3b:27;f->ss=35;f->usp=loaded_x64?BASE+SIZE-8:BASE+SIZE-4;f->flags=0x202;
    if(!image && loaded_linux)linux_start(i,p,f,dst);
    if(!image && win_load.active && f->ip)win32_enter(i,(u8*)(u64)dst,f);
            if(paging)unmap_scratch();
            // Statky CA-trusted native programs may use the filesystem;
            // unsigned/unknown dynamic programs stay on the temp scratch.
            if(!image && i>=APP_FIRST && slotSigStatus[i]==STS_TRUSTED)caps|=FILES;
            p->saved=f;p->caps=caps;p->alive=1;p->sleeping=0;task_owner[i]=0xffu;
            task_pref[i]=(i==4 || i==9 || i==SVC_SLOT)?1u:0u;task_slice[i]=0;
            p->priv=default_priv(i);
            if(!image && !core_service_slot(i) && slotReqPriv[i]==PRIV_ADMIN && systemBooted){
                // User-initiated launch of an administrator program: wait in
                // the scheduler until the compositor obtains explicit consent.
                p->sleeping=1;slotUacKeep[i]=0;uacQueue|=(1ULL<<i);
                tasks[0].sleeping=0;
            }
            if(i==SVC_SLOT)stats.netSvcAlive=1;
        if(i<COUNT){stats.styleFlags[i]=0;stats.styleColor[i]=0;}
        if(i>=1 && i<8 && !wm.init)wm.visible[i]=0;
}
#include "linux_exec.h"
static Frame *activate(unsigned i){
    CpuLocal *c=cpu_self();
    current=i;
    task_owner[i]=c->apic_id;
    Task *p=tasks+i;
    stats.proc[i].runs++;
    c->fs_base=linux_fs[i];
    set_msr(0xc0000100,linux_fs[i]);
    asm volatile("fxrstor64 %0"::"m"(p->fx):"memory");
    c->rsp0=c->tss.rsp0=(u64)(p->stack+sizeof p->stack);
    unsigned m=mm_owner[i]?mm_owner[i]:i;
    asm volatile("mov %0,%%cr3"::"r"((u64)tasks[m].pml4):"memory");
    u32 now=clock_now();c->stamp=now;c->run_start=now;
    return p->saved;
}
extern int rescue_poll(u32 *,int,int);
static void compositor_prompt(void){
    static int shown;
    static unsigned last;
    if(tasks[0].alive || !((stats.failed|stats.late)&1u))return;
    if(shown && ticks==last)return;
    last=ticks;
    if(!shown)logline("Prism awaiting confirmation");
    map_scratch(0x1c00000);
    int confirmed=rescue_poll((u32*)0x3000000,stats.failed&1u,!shown);
    unmap_scratch();
    shown=1;
    if(!confirmed)return;
    shown=0;
    logline("Prism restart confirmed");
    create(0,VIDEO|INPUT|MODE|POWER|FILES,0,0);
    if(tasks[0].alive){stats.failed&=~1u;stats.late&=~1u;}
}
static int pick_scan(unsigned start,unsigned want){
    for(unsigned d=1;d<=COUNT;d++){
        unsigned i=(start+d)%COUNT;
        if(tasks[i].alive && !tasks[i].sleeping && task_owner[i]==0xffu &&
           (i>=5 || !stats.proc[i].paused) &&
           (want==2u || task_pref[i]==want))return (int)i;
    }
    return -1;
}
// All online cores are symmetric: any runnable task can run on any idle core.
// The old big.LITTLE placement pinned UI work to cores 0/1 and left the rest
// idle even when they had nothing else to do.
static int pick_task(unsigned me,unsigned start){
    (void)me;
    return pick_scan(start,2u);
}
static Frame *schedule(void);
extern void sched_idle_switch(u64 sp,unsigned me) __attribute__((noreturn));
void sched_idle_main(unsigned me) __attribute__((noreturn));
static Frame *resume_task(Frame *f){
    unsigned i=current;
    if(cpuCount>1 && ++task_slice[i]>=6){
        task_slice[i]=0;
        return schedule();
    }
    return f;
}
static Frame *schedule(void){
    unsigned me=cpu_id(),old=current;
    CpuLocal *c=cpu_self();
    unsigned now=clock_now();
    asm volatile("fxsave64 %0":"=m"(tasks[old].fx)::"memory");
    if(c->run_start){c->busy_acc+=(u32)(now-(u32)c->run_start);c->run_start=0;}
    charge();
    if(me==0 && !tasks[0].alive)compositor_prompt();
    int pick=pick_task(me,old);
    if(old<COUNT && tasks[old].alive && !tasks[old].sleeping &&
       (old>=5 || !stats.proc[old].paused)){
        if(pick<0){
            // Nothing else wants this core: keep running the current task
            // without reloading CR3 or restoring its FPU state every tick.
            c->run_start=clock_now();
            return tasks[old].saved;
        }
        c->retired=(unsigned)pick==old?0xffu:old;
        task_owner[pick]=me;
        return activate((unsigned)pick);
    }
    // Keep the old task owned until the stack pointer leaves its kernel stack.
    // A per-CPU idle stack lets another core safely pick up the retired task.
    c->retired=old;
    sched_idle_switch(CPU_IDLE_TOP(me),me);
}
void sched_idle_main(unsigned me){
    CpuLocal *c=CPU_PTR(me);
    static u8 idled[8];
    if(me<8 && !idled[me]){u64 sp;asm volatile("mov %%rsp,%0":"=r"(sp));idled[me]=1;loghex("IDLECPU",me,(u64)c,sp);}
    unsigned last=c->retired;
    c->retired=0xffu;
    if(last<COUNT && task_owner[last]==me)
        __atomic_store_n(&task_owner[last],0xffu,__ATOMIC_RELEASE);
    bkl_release();
    for(;;){
        unsigned before=clock_now();
        asm volatile("sti; hlt; cli":::"memory");
        idle+=clock_now()-before;stats.idleRuns++;
        bkl_acquire();
        int pick=pick_task(me,last);
        if(pick>=0){
            task_owner[pick]=me;
            Frame *f=activate((unsigned)pick);
            bkl_release();
            launch(f);
        }
        bkl_release();
    }
}
void sched_retire_old(void){
    CpuLocal *c=cpu_self();
    unsigned old=c->retired;
    if(old==0xffu)return;
    c->retired=0xffu;
    if(old<COUNT && old!=current)
        __atomic_store_n(&task_owner[old],0xffu,__ATOMIC_RELEASE);
}
void ap_main(unsigned id){
    if(id>=SMP_MAX)id=SMP_MAX-1;
    CpuLocal *c=CPU_PTR(id);
    u32 lo,hi;asm volatile("rdmsr":"=a"(lo),"=d"(hi):"c"(0x1b));
    lo|=0x800u;asm volatile("wrmsr"::"c"(0x1b),"a"(lo),"d"(hi));
    *(volatile u32*)0xfee000f0=0x1ff;
    cpu_init_ap_arch(id);
    c->online=1;
    ap_sched_loop(id);
}
static void ap_sched_loop(unsigned id){
    while(!smp_go)asm volatile("pause");
    for(;;){
        bkl_acquire();
        int pick=pick_task(id,id*7+3);
        if(pick>=0){
            task_owner[pick]=id;
            Frame *f=activate((unsigned)pick);
            bkl_release();
            launch(f);
        }
        bkl_release();
        for(volatile unsigned k=0;k<50000;k++)asm volatile("pause");
    }
}
static int valid(unsigned a,unsigned n,int write){
    // Dynamic/package slots draw into a private 2 MiB window mapped at PKGSURF.
    if(a>=PKGSURF && n<=0x200000 && a<=PKGSURF+0x200000-n)return current>=PACK_SLOT;
    // statky.slib is mapped into every process: RO code/rodata in the first
    // 1 MiB, RW data/BSS in the second. SDK wrappers keep syscall mailboxes
    // (FsReq, SpawnReq, ...) and helper buffers in the library data segment.
    if(sdkReady && a>=SK_LIB_BASE && n<=SK_LIB_SIZE && a<=SK_LIB_BASE+SK_LIB_SIZE-n){
        unsigned off=a-SK_LIB_BASE;
        if(write && off<0x100000u)return 0;
        return 1;
    }
    if(a<BASE || n>SIZE || a>BASE+SIZE-n)return 0;
    for(unsigned j=(a-BASE)>>12;j<=(a-BASE+n-1)>>12;j++){
        unsigned mask=write?7:5;
        if((tasks[current].pt[j]&mask)!=mask)return 0;
    }
    return 1;
}
// Permission gate for package processes: an installed package only gets what
// its manifest asked for AND the user approved at install time. System
// applications (slots 0..11) are unrestricted.
static int perm_ok(unsigned bit){
    int idx=pkg_slot_index(current);
    if(idx<0)return 1;
    return (pkgGrant[idx]&bit)!=0;
}
// A package process may only touch files inside its own install directory
// /Apps/<id> and its private data directory /Data/<id>.
static int fs_ok(int vol,int inode){
    if(!perm_ok(PERM_FILES))return 0;
    return pkg_path_allowed((int)current,vol,inode);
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
static unsigned gpuPrevPixels,gpuStamp,pointerTick;
// Compositor wakeup throttle: Prism only needs timer-driven frames while an
// animation/input interaction is in flight, on pointer changes, or once per
// second for the clock. Without this, waking it at 100 Hz on every PIT tick
// burned nearly half a core just polling QUERY/APPINFO while idle.
static unsigned uiAwakeUntil,lastPointer;
static unsigned busy_percent(unsigned busy,unsigned span){
    if(!span || !busy)return 0;
    return busy>=span?100u:(unsigned)(((u64)busy*100+span/2)/span);
}
static void gpu_sample(void){
    unsigned now=clock_now(),span=now-gpuStamp;
    // Driver service time, not physical engine counters. Transfer waits can
    // include synchronization with a previous asynchronous draw.
    stats.drawActive=gpu_draw_time!=0;
    stats.copyActive=gpu_copy_time!=0;
    stats.gpu3d=busy_percent(gpu_draw_time,span);
    stats.gpuCopy=busy_percent(gpu_copy_time,span);
    gpu_draw_time=gpu_copy_time=0;gpuStamp=now;
    stats.displayMiB=(video.rawPixels-gpuPrevPixels)>>18;
    gpuPrevPixels=video.rawPixels;
    video.commands=video.rawCommands;
    video.sharedTotalKB=video.sharedUsedKB=0;
}
static int spawn_file(const SpawnReq *r,const char *args){
    char path[128],name[28]={0};
    if(fs_image_path(r->vol,r->inode,path,name)){
        post_box(0,MSG_ERROR,"启动失败","找不到可执行文件，或路径过长。");return -1;
    }
    // Only the canonical system image may activate a privileged singleton.
    if(!r->vol)for(unsigned i=0;i<PKG_SLOT0;i++){
        unsigned j=0;
        while(path[j] && path[j]==systemImages[i][j])j++;
        if(path[j] || systemImages[i][j])continue;
        if(!i || i==4 || i==8 || i==9){
            post_box(0,MSG_ERROR,name,"这是系统服务，无法直接启动。");return -1;
        }
        request=i;tasks[0].sleeping=0;return 0;
    }
    for(unsigned i=APP_FIRST;i<LINUX_OWNERS;i++){
        if(i==SVC_SLOT)continue; // reserved for the network service host
        if(slab_base(i)/1024+SIZE/1024>mem_total_kb)break;
        if(tasks[i].alive || ((stats.ask|stats.failed|stats.late)&taskbit(i)))continue;
        images[i].vol=r->vol;
        images[i].debNode=0;
        sigViews[i].valid=0;
        images[i].args[0]=0;
        if(args)for(unsigned j=0;j<159 && args[j];j++){images[i].args[j]=args[j];images[i].args[j+1]=0;}
        for(unsigned j=0;(images[i].path[j]=path[j]);j++){}
        if(!message_string(apps.slot[i].name,name,sizeof name)){
            post_box(0,MSG_ERROR,"启动失败","文件名编码无效。");return -1;
        }
        int isbrowser=0;
        {
            const char *bn="Browser.stx";int bl=0,wl=0;
            while(bn[bl])bl++;while(path[wl])wl++;
            if(wl>=bl){isbrowser=1;for(int t=0;t<bl;t++)if(path[wl-bl+t]!=bn[t]){isbrowser=0;break;}}
        }
        create(i,isbrowser?CLIENT|FILES:CLIENT,0,0);
        return tasks[i].alive?(int)stats.proc[i].instance:-1;
    }
    post_box(0,MSG_ERROR,name,"进程表或可用内存已满，请先关闭一个程序。");
    return -1;
}
// Preserve the original Stats wire layout without writing past an old client buffer.
#define LEGACY_SIZE (__builtin_offsetof(Stats,displayMiB)-(COUNT-LEGACY_SLOTS)*(sizeof(Process)+5*sizeof(unsigned)))
static void legacy_stats(u8 *dst){
    const u8 *base=(const u8*)&stats,*src=base;
    const u8 *skip[]={ (const u8*)(stats.proc+LEGACY_SLOTS),
        (const u8*)(stats.styleFlags+LEGACY_SLOTS),(const u8*)(stats.styleColor+LEGACY_SLOTS),
        (const u8*)(stats.wm.x+LEGACY_SLOTS),(const u8*)(stats.wm.y+LEGACY_SLOTS),
        (const u8*)(stats.wm.visible+LEGACY_SLOTS),(const u8*)&stats.displayMiB };
    for(unsigned i=0;i<7;i++){
        unsigned len=skip[i]-src;
        copy(dst,src,len);dst+=len;
        if(i<6)src=skip[i]+(COUNT-LEGACY_SLOTS)*(i?sizeof(unsigned):sizeof(Process));
    }
}
#include "store.h"

static void sig_fill_query(unsigned vol,unsigned inode,SigQuery *q){
    q->vol=vol;q->inode=inode;
    q->result=-1;q->count=0;q->overall=SIGSTATUS_NONE;q->requiredPriv=0;
    q->hasManifest=0;q->unsignedManifest=0;q->coreSize=0;
    for(unsigned k=0;k<SIG_MAX;k++){
        q->sig[k].algorithm=q->sig[k].status=q->sig[k].signedTime=0;
        q->sig[k].timestampTime=q->sig[k].timestampOk=q->sig[k].flags=0;
        q->sig[k].signer[0]=q->sig[k].issuer[0]=0;
    }
    if(vol>=IDE_SLOTS || !fs_ok((int)vol,(int)inode)){q->result=-7;return;}
    if(!can_perm(vol,inode,FM_READ)){q->result=-5;return;}
    {
        unsigned ids[2]={vol,inode};
        static StsResult sr;
        for(unsigned k=0;k<sizeof sr;k++)((u8*)&sr)[k]=0;
        sts_inspect(sig_kread_kernel,ids,fs_size(vol,inode),&sr);
        q->result=0;
        q->hasManifest=sr.hasManifest;q->requiredPriv=sr.requiredPriv;
        q->coreSize=sr.coreSize;q->unsignedManifest=sr.unsignedManifest;
        q->count=sr.count>SIG_MAX?SIG_MAX:sr.count;
        q->overall = sr.status==STS_TRUSTED?SIGSTATUS_TRUSTED:
                     sr.status==STS_UNKNOWN?SIGSTATUS_UNKNOWN:
                     sr.status==STS_INVALID?SIGSTATUS_INVALID:SIGSTATUS_NONE;
        for(unsigned k=0;k<q->count;k++){
            q->sig[k].algorithm=sr.sig[k].algorithm;
            q->sig[k].status = sr.sig[k].status==STS_TRUSTED?SIGSTATUS_TRUSTED:
                               sr.sig[k].status==STS_UNKNOWN?SIGSTATUS_UNKNOWN:
                               sr.sig[k].status==STS_INVALID?SIGSTATUS_INVALID:SIGSTATUS_NONE;
            q->sig[k].signedTime=sr.sig[k].signedTime;
            q->sig[k].flags=sr.sig[k].flags;
            q->sig[k].timestampTime=sr.sig[k].timestampTime;
            q->sig[k].timestampOk=sr.sig[k].timestampOk;
            for(unsigned c=0;c<16;c++){q->sig[k].serial[c]=sr.sig[k].serial[c];q->sig[k].thumb[c]=sr.sig[k].thumb[c];}
            for(unsigned c=0;c<64;c++){q->sig[k].signer[c]=sr.sig[k].signer[c];q->sig[k].issuer[c]=sr.sig[k].issuer[c];}
        }
    }
}

static int syscall(Task *p,unsigned op,u32 a,Frame *f){
    unsigned caps=p->caps;
    if(current>=APP_FIRST){
        switch(op){
        case TIME:case EVENT:case COMMIT:case QUERY_V1:case QUERY:case DRAW3D:case WAIT:case EXIT:
        case CREATEWINDOW:case DIALOG:case CLOCK:case STYLE:case WIN32CALL:case SIGVIEWGET:case SIGVIEW:break;
        case NETREQ:case NETPOLL:case NETREPLY:case NETSETTIME:case NETINFO:case NETTX:case PRIVQUERY:break;
        case APP_ART:break;
        case POINTER:
            if(!(caps&CLIENT))return -1;
            break;
        case SPAWN:
            if(!(caps&CLIENT))return -1;
            break;
        case STORE_ACTION:
            if(images[current].vol || !device_path(images[current].path,"/System/Apps/Store.stx") ||
               !valid(a,sizeof(FsReq),1))return -1;
            return store_action((FsReq*)a);
        case CONSOLE_WRITE:{
            if(!(caps&CLIENT) || !valid(a,1,0))return -1;
            unsigned n=0;
            while(n<1024 && valid(a+n,1,0)){
                char ch=*(const char*)(u64)(a+n);
                if(!ch)break;
                console[in_pos++%sizeof console]=ch;
                if(ch=='\n' || in_pos-ready_pos>=511)ready_pos=in_pos;
                n++;
            }
            if(ready_pos!=out_pos && tasks[10].alive)tasks[10].sleeping=0;
            return (int)n;
        }
        case FSTABLE:case FSATTR:case CURSORMAP:case WINSIZE_GET:break;
        case GETOPEN:
            if(current!=BROWSER_SLOT)return -1;
            break;
        case TEMP_CREATE:
        case FSMKDIR:case FSREAD:case FSWRITE:case FSDELETE:{
            // Trusted native programs (FILES capability) use the real
            // volumes; unsigned dynamic programs stay on the temp mailbox.
            if(op!=TEMP_CREATE && (caps&FILES))break;
            if(!valid(a,sizeof(FsReq),1)){
                static unsigned badLog;
                if(!badLog++)logline("temp io buffer rejected");
                return -1;
            }
            FsReq *r=(FsReq*)a;
            r->result=temp_io(current,op,r);
            if(op==FSREAD && r->result>=0)r->size=r->result;
            return r->result<0?-1:0;
        }
        default:return -1;
        }
    }
    switch(op){
    case WIN32CALL:
        if(!win_state[current].active)break;
        return (int)win32_call(f,a);
    case DRAW3D:{
        if(!(caps&CLIENT) || !gpu_ready || !valid(a,sizeof(Scene3D),0))break;
        const Scene3D *s=(const Scene3D*)a;
        if(!s->count || s->count>G3MAX || s->count%3 || !valid(s->dest,G3W*G3H*4,1))break;
        int result=gpu_draw(s,(u32*)s->dest);
        return result;
    }
    case GPU_COMP:{
        if(current!=0 || !gpu_comp_ready() || !valid(a,sizeof(GpuComp),0))break;
        return gpu_comp((const GpuComp*)a);
    }
    case CONSOLE_READ:
        if(current==10 && valid(a,sizeof(ConsoleChunk),1))return console_read((ConsoleChunk*)a);
        break;
    case STORE_ACTION:{
        SpawnReq file={0,0};
        if(current==3 && valid(a,sizeof file,0)){
            file=*(SpawnReq*)a;
            if(!file.inode || !can_perm(file.vol,file.inode,FM_READ))return -1;
        }else if(current)return -1;
        SpawnReq app={0,0};
        if(fs_lookup(0,"/System/Apps/Store.stx",&app.inode)<0)return -1;
        int instance=spawn_file(&app,"");
        if(file.inode && instance>0)for(unsigned i=APP_FIRST;i<LINUX_OWNERS;i++){
            if(stats.proc[i].instance==(unsigned)instance){
                images[i].debVol=file.vol;images[i].debNode=file.inode;break;
            }
        }
        return instance;
    }
    case SPAWN_ARGS:
        if(current==10 && valid(a,sizeof(SpawnArgs),0)){
            SpawnArgs *r=(void*)a;
            return spawn_file(&r->file,r->args);
        }
        break;
    case SPAWN:
        if((current==3 || current==10 || (current>=APP_FIRST && (caps&CLIENT))) && valid(a,sizeof(SpawnReq),0))return spawn_file((SpawnReq*)a,0);
        break;
    case APP_ART:{
        if(!valid(a,sizeof(ArtQuery),1))return -1;
        ArtQuery *r=(ArtQuery*)a;
        if(current==0 && r->instance){
            unsigned i=r->inode;
            if(i<APP_FIRST || i>=LINUX_OWNERS || stats.proc[i].instance!=r->instance ||
               runningArt[i-APP_FIRST].magic!=ART_MAGIC)return -1;
            copy(&r->art,&runningArt[i-APP_FIRST],sizeof(AppArt));return 0;
        }
        if(current!=3 && !(current>=APP_FIRST && !images[current].vol &&
           device_path(images[current].path,"/System/Apps/Store.stx")))return -1;
        if(!can_perm(r->vol,r->inode,FM_READ))return -1;
        if(!read_art(r->vol,r->inode,&r->art))return 0;
        return package_art(r->vol,r->inode,&r->art,0);
    }
    case APPINFO_V1:
        if(current>=PKG_SLOT0 || !valid(a,LEGACY_SLOTS*sizeof(AppInfo),1))break;
        copy((void*)a,&apps,LEGACY_SLOTS*sizeof(AppInfo));return 0;
    case APPINFO:
        if(current>=PKG_SLOT0 || !valid(a,sizeof apps,1))break;
        copy((void*)a,&apps,sizeof apps);return 0;
    case CREATEWINDOW:{
        if(current<APP_FIRST || stats.proc[current].updates || !valid(a,sizeof(WindowSpec),0))break;
        WindowSpec *w=(WindowSpec*)a;
        if(w->w<180 || w->w>WIN_MAX_W || !w->h || w->h>APP_MAX_H || w->icon>23 || w->title[39])break;
        WindowSpec spec={w->w,w->h,w->icon,{0}};
        if(!message_string(spec.title,w->title,sizeof spec.title))break;
        copy(&apps.slot[current].window,&spec,sizeof spec);return 0;
    }
    case TIME:return ticks;
    case POINTER:
        if(caps&INPUT){
            if(!current)pointerTick=ticks;
            return input.pointer();
        }
        if(caps&CLIENT){
            unsigned raw=input.pointer();
            if(current<COUNT && current<PKG_SLOTS && wm.init){
                int x=(int)(raw&4095)-(int)wm.x[current];
                int y=(int)((raw>>12)&4095)-(int)wm.y[current]-46;
                if(x<0)x=0;if(x>4095)x=4095;
                if(y<0)y=0;if(y>4095)y=4095;
                return (int)((raw&0xff000000u)|((unsigned)x&4095u)|(((unsigned)y&4095u)<<12));
            }
            return (int)raw;
        }
        break;
    case KEY:if(caps&INPUT)return input.key();break;
    case PRESENT_CURSOR:case PRESENT:{
        if(!(caps&VIDEO) || !valid(a,sizeof(Rect),0))break;
        Rect *r=(Rect*)a;
        if(r->x>=video.width || r->y>=video.height || r->w>video.width-r->x || r->h>video.height-r->y)break;
        if(op==PRESENT)boot_splash_stop();
        unsigned copyStart=clock_now();
        video.paint((void*)CANVAS,r);
        gpu_copy_time+=clock_now()-copyStart;
        stats.blits+=r->w*r->h/1024;
        if(op==PRESENT && !stats.frames++)logline("Desktop frame");
        stats.proc[0].updates++;
        if(current==0)uiAwakeUntil=ticks+80;
        return 0;
    }
    case POST_EVENT:
    case POST:{
        unsigned i,ev;
        if(op==POST_EVENT){
            if(current || !valid(a,sizeof(PostedEvent),0))break;
            const PostedEvent *e=(const PostedEvent*)a;
            i=e->slot;ev=e->event;
            if(i>=COUNT || stats.proc[i].instance!=e->instance)break;
        }else{
            unsigned n=a>>28;
            i=(a&XSLOT)?8+(n&7):n==10?10:n&7;
            ev=a&0x0effffff;
            if((n&8) && ((a&XSLOT) || n!=10))ev|=CLICK;
        }
        if(!(caps&INPUT) || !i || i==4 || i==9 || i>=COUNT || !tasks[i].alive || stats.proc[i].paused)break;
        if(((tail[i]+1)&63)==head[i])break;
        if(!pending[i]){pending[i]=1;heartbeat[i]=ticks;}
        events[i][tail[i]]=ev;tail[i]=(tail[i]+1)&63;
        stats.events++;
        if(linux_state[i].brk && linux_state[i].input_win){
            linux_input_wake(i);
        }else tasks[i].sleeping=0;
        return 0;
    }
    case EVENT:
        if(!(caps&CLIENT))break;
        if(head[current]==tail[current])return 0;
        {unsigned e=events[current][head[current]];head[current]=(head[current]+1)&63;return e;}
    case COMMIT:{
        if(!(caps&CLIENT))break;
        unsigned cw,chh;
        if(current==8){
            unsigned n=video.width*video.height*4;
            if(!valid(a,n,0))break;
            copy((void*)BACK,(void*)a,n);
            heartbeat[current]=ticks;pending[current]=0;stats.late&=~taskbit(current);stats.ask&=~taskbit(current);
            stats.proc[current].updates++;tasks[0].sleeping=0;
            return 0;
        }
        if(current>=PKG_SLOT0 && current<APP_FIRST){cw=PKGW;chh=PKGH;}
        else if(current>=APP_FIRST)client_size(current,&cw,&chh);
        else client_size(current,&cw,&chh);
        unsigned n=cw*chh*4;
        if(!n || n>0x200000u || !valid(a,n,0))break;
        // A package slot draws at PKGSURF, which is already the tail of its own
        // task slab: the compositor reads those very pages, so nothing to copy.
        if(current>=PACK_SLOT){
            if(a!=PKGSURF)break;
            {unsigned ow=gotW[current]?gotW[current]:cw,oh=gotH[current]?gotH[current]:chh;
             surfPacked[current]=(ow&4095)|((oh&4095)<<12);}
            heartbeat[current]=ticks;pending[current]=0;stats.late&=~(1u<<current);stats.ask&=~(1u<<current);
            stats.proc[current].updates++;tasks[0].sleeping=0;
            return 0;
        }
        {
            u32 dst=current==5?0x2600000u:current==6?0x2a00000u:current==7?VIEWBUF:current==10?TERMPHYS:(8+current)*SIZE;
            copy((void*)dst,(void*)a,n);
        }
        {unsigned ow=gotW[current]?gotW[current]:cw,oh=gotH[current]?gotH[current]:chh;
         surfPacked[current]=(ow&4095)|((oh&4095)<<12);}
        if(current==2 && stats.proc[2].updates==1)logline("Notes IPC");
        heartbeat[current]=ticks;pending[current]=0;stats.late&=~taskbit(current);stats.ask&=~taskbit(current);
        stats.proc[current].updates++;tasks[0].sleeping=0;
        return 0;
    }
    case RECOVER:break; // Reserved legacy ABI. No unattended restart.
    case DECIDE:{
        unsigned i=a&255,choice=a>>8;
        if(current || !i || i>=COUNT || i==9 || choice>1)break;
        unsigned bit=taskbit(i);
        if(!(stats.ask&bit) || !((stats.failed|stats.late)&bit))break;
        stats.ask&=~bit;stats.failed&=~bit;stats.late&=~bit;
        pending[i]=0;
        if(request==i)request=0;
        if(i>=APP_FIRST)drop_temp(i);
        if(choice){
            logline("Application restarted by user");
            create(i,tasks[i].caps,0,0);
            if(!tasks[i].alive)return -1;
        }else{
            if(linux_state[i].brk)child_finish(i,9);
            linux_release(i);
            logline("Process closed by user");
            tasks[i].alive=stats.proc[i].alive=stats.proc[i].paused=0;
        }
        return 0;
    }
    case QUERY_V1:
    case QUERY:
        if(!current){heartbeat[0]=ticks;stats.late&=~1u;}
        if(current>=COUNT || !valid(a,op==QUERY_V1?LEGACY_SIZE:sizeof stats,1))break;
        stats.sectors=sectors;stats.uptime=ticks;stats.checks=tests;stats.absolute=input.absolute;
        stats.gpuVendor=video.vendor;stats.gpuDevice=video.device;
        stats.gpuVramKB=video.vramKB;stats.gpuAccel=video.accel;
        stats.gpuResize=video.setmode?1:0;stats.screenW=video.width;stats.screenH=video.height;
        stats.gpuMaxW=video.maxWidth;stats.gpuMaxH=video.maxHeight;
        stats.has3d=gpu_ready;stats.frames3d=gpu_frames;stats.triangles3d=gpu_triangles;
        stats.gpuVramUsedKB=video.vramUsedKB;stats.gpuSharedTotalKB=video.sharedTotalKB;
        stats.gpuSharedUsedKB=video.sharedUsedKB;stats.gpuCmds=video.commands;
        stats.gpu3dCap=video.caps3d;
    if(gpu_comp_ready())stats.gpu3dCap|=8u;
        {
            static unsigned g3dLogged;
            if(!g3dLogged && (video.caps3d&4u)){g3dLogged=1;logline("GPU 3D active");}
        }
        stats.sessionRole=sessionRole;stats.acctCount=acctCount;stats.acctAdmins=acct_admins();
        for(unsigned k=0;k<16;k++)stats.sessionName[k]=sessionName[k];
        stats.memTotalKB=mem_total_kb;
        // QUERY is called on every pointer wake-up by several tasks, so the
        // expensive probes are throttled: one resident slab scan every 10
        // ticks, the disk census every 100 ticks.
        if(ticks-scanTick>=10){
            scanTick=ticks;
            memScan=memScan>=COUNT-1?0:memScan+1;
            stats.proc[memScan].privateKB=tasks[memScan].alive&&mm_owner[memScan]==memScan?(linux_state[memScan].brk?linux_private_kb(memScan):resident_kb(memScan)):0;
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
            // Installed package list lives in /Apps; report it as its own class.
            stats.pkgBytes=fs_dir_bytes(0,"/Apps");
            // Summary so the compositor can list installed packages in the
            // start menu without asking the store for them.
            stats.pkgCount=0;
            for(int k=0;k<PKG_MAX;k++){
                PkgReq q;q.mask=(unsigned)k;q.result=0;
                if(pkg_list(k,&q)<0)continue;
                stats.pkgCount++;
                for(int c=0;c<28;c++)stats.pkgName[stats.pkgCount-1][c]=q.name[c];
                stats.pkgSlot[stats.pkgCount-1]=q.slot;
            }
        }
        {
            unsigned used=(unsigned)(&bss_end-&bss_start+sizeof tasks)/1024+4*SIZE/1024;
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
        copy(&stats.wm,&wm,sizeof wm);stats.focusApp=wm.focus;stats.theme=wm.theme;
        // Service registry + privilege labels for the task manager.
        stats.svcCount=0;
        for(unsigned k=0;k<svcN && stats.svcCount<SVC_MAX;k++){
            ServiceInfo *si=&svcReg[k];
            if(si->kind==SVC_PROCESS)si->running=si->slot<COUNT && tasks[si->slot].alive;
            else si->running=si->slot==0?video.width?1u:0u:1u;
            svc_at(&stats.svc[stats.svcCount++],si);
        }
        stats.netSvcAlive=tasks[SVC_SLOT].alive;
        for(unsigned k=0;k<COUNT;k++)stats.priv[k]=tasks[k].priv;
        for(unsigned k=0;k<COUNT;k++){
            stats.privReq[k]=slotReqPriv[k];
            stats.sigStatus[k]=slotSigStatus[k];
        }
        for(unsigned k=0;k<COUNT;k++){
            const char *nm=apps.slot[k].name;
            unsigned c=0;for(;c+1<28 && nm[c];c++)stats.procTitle[k][c]=nm[c];
            for(;c<28;c++)stats.procTitle[k][c]=0;
        }
        if(op==QUERY_V1)legacy_stats((u8*)a);
        else copy((void*)a,&stats,sizeof stats);
        return 0;
    case CURSORMAP:{
        if(!(caps&CLIENT) || current>=COUNT || !valid(a,sizeof(CursorMap),0))break;
        CursorMap *in=(CursorMap*)a;
        if(in->count>CURSOR_ZONE_MAX)break;
        CursorMap *m=&cursorMaps[current];
        m->override=in->override;
        m->count=in->count;
        for(unsigned k=0;k<in->count;k++)m->zone[k]=in->zone[k];
        return 0;
    }
    case CURSORQUERY:{
        if(!(caps&VIDEO) || !valid(a,sizeof(CursorQuery),1))break;
        CursorQuery *q=(CursorQuery*)a;
        q->role=-1;
        if(q->slot>=COUNT)return 0;
        CursorMap *m=&cursorMaps[q->slot];
        if(m->override){q->role=(int)(m->override-1);return 0;}
        for(int k=(int)m->count-1;k>=0;k--){
            CursorZone *z=&m->zone[k];
            if(z->w>0 && z->h>0 && q->x>=(unsigned)z->x && q->y>=(unsigned)z->y &&
               q->x<(unsigned)(z->x+z->w) && q->y<(unsigned)(z->y+z->h)){
                q->role=(int)z->role;break;
            }
        }
        return 0;
    }
    case WINSIZE_SET:{
        if(current || !(caps&VIDEO))break;
        unsigned slot=(a>>24)&63,w=a&4095,h=(a>>12)&4095;
        if(slot<1 || slot>=COUNT || w<1 || h<1 || w>WIDTH || h>HEIGHT || w*h>WIN_MAX_PIXELS)return -1;
        if(slot>=APP_FIRST)apps.slot[slot].window.w=w,apps.slot[slot].window.h=h;
        else clientW[slot]=w,clientH[slot]=h;
        return 0;
    }
    case WINSIZE_GET:{
        if(current>=COUNT)break;
        unsigned w=0,h=0;
        client_size((unsigned)current,&w,&h);
        gotW[current]=w;gotH[current]=h;
        return (int)((w&4095)|((h&4095)<<12));
    }
    case SURFSIZE_GET:{
        if(current || !(caps&VIDEO))break;
        if(a>=COUNT)return -1;
        return (int)surfPacked[a];
    }
    case DISK_LIST:
        if((current==3 || current==5 || current==10) && valid(a,sizeof(DiskList),1)){
            fs_disks((DiskList*)a);return 0;
        }
        break;
    case FSSTAT:{
        if(!(caps&FILES) || !perm_ok(PERM_FILES) || !valid(a,sizeof(FsReq),1))break;
        FsReq *r=(FsReq*)a;
        if(r->vol>=IDE_SLOTS)break;
        r->result=fs_stat(r->vol,&r->volume);
        return 0;
    }
    case FSTABLE:{
        if(!(caps&FILES) || !valid(a,sizeof(FsReq),1))break;
        FsReq *r=(FsReq*)a;
        if(r->vol>=IDE_SLOTS)break;
        if(!perm_ok(PERM_FILES)){r->result=-7;break;}
        {
            // A package may list a directory on the path to its own subtree,
            // but only sees the entries that belong to its own /Apps/<id> and
            // /Data/<id> (so it can find its private directory without being
            // able to browse the rest of the disk).
            int idx=pkg_slot_index(current);
            if(idx>=0){
                if(!pkg_list_allowed((int)current,(int)r->vol,r->parent)){r->result=-7;break;}
                r->result=fs_table(r->vol,r->parent,r);
                if(r->result==0){
                    unsigned n=0;
                    for(unsigned k=0;k<r->count;k++)
                        if(pkg_path_allowed((int)current,(int)r->vol,(int)r->entries[k].inode))r->entries[n++]=r->entries[k];
                    r->count=n;
                }
                return 0;
            }
        }
        if(!can_perm(r->vol,r->parent,FM_READ)){r->result=-5;logline("Permission denied: FS list");return 0;}
        r->result=fs_table(r->vol,r->parent,r);
        return 0;
    }
    case FSREAD:{
        if(!(caps&FILES) || !valid(a,sizeof(FsReq),1))break;
        FsReq *r=(FsReq*)a;
        if(r->vol>=IDE_SLOTS)break;
        if(!fs_ok((int)r->vol,(int)r->inode)){r->result=-7;break;}
        if(!can_perm(r->vol,r->inode,FM_READ)){r->result=-5;logline("Permission denied: FS read");return 0;}
        {
            // Optional offset/length (both zero means the legacy 4 KiB read).
            u32 want=(r->size && r->size<=sizeof r->data)?r->size:(u32)sizeof r->data;
            u32 off=r->offset;
            if(off){
                int rc=fs_read_at(r->vol,r->inode,off,(u8*)r->data,want);
                r->result=rc<0?rc:(int)want;
            }else{
                r->result=fs_read(r->vol,r->inode,r->data,want);
            }
        }
        if(r->result>0)r->size=r->result;
        return 0;
    }
    case FSWRITE:{
        if(!(caps&FILES) || !valid(a,sizeof(FsReq),0))break;
        FsReq *r=(FsReq*)a;
        if(r->vol>=IDE_SLOTS || r->size>sizeof r->data)break;
        if(!fs_ok((int)r->vol,(int)r->inode)){r->result=-7;break;}
        if(!can_write_vol(r->vol)){r->result=-5;logline("Permission denied: FS write");return 0;}
        if(!can_perm(r->vol,r->inode,FM_WRITE)){r->result=-5;logline("Permission denied: FS write");return 0;}
        if(r->offset)r->result=fs_write_at(r->vol,r->inode,r->offset,r->data,r->size);
        else r->result=fs_write(r->vol,r->inode,r->data,r->size);
        return 0;
    }
    case FSMKDIR:{
        if(!(caps&FILES) || !valid(a,sizeof(FsReq),0))break;
        FsReq *r=(FsReq*)a;
        if(r->vol>=IDE_SLOTS)break;
        if(!fs_ok((int)r->vol,(int)r->parent)){r->result=-7;break;}
        r->name[27]=0;
        if(!can_write_vol(r->vol)){r->result=-5;logline("Permission denied: FS mkdir");return 0;}
        if(!can_perm(r->vol,r->parent,FM_WRITE)){r->result=-5;logline("Permission denied: FS mkdir");return 0;}
        r->result=fs_create(r->vol,r->parent,r->name,r->type==FS_DIR?2:1,effective_uid());
        return 0;
    }
    case FSDELETE:{
        if(!(caps&FILES) || !valid(a,sizeof(FsReq),0))break;
        FsReq *r=(FsReq*)a;
        if(r->vol>=IDE_SLOTS)break;
        if(!fs_ok((int)r->vol,(int)r->inode)){r->result=-7;break;}
        if(!can_write_vol(r->vol)){r->result=-5;logline("Permission denied: FS delete");return 0;}
        if(!can_perm(r->vol,r->inode,FM_DELETE)){r->result=-5;logline("Permission denied: FS delete");return 0;}
        r->result=fs_delete(r->vol,r->inode);
        return 0;
    }
    case FSRENAME:{
        if(!(caps&FILES) || !valid(a,sizeof(FsReq),0))break;
        FsReq *r=(FsReq*)a;
        if(r->vol>=IDE_SLOTS)break;
        if(!fs_ok((int)r->vol,(int)r->inode) || !fs_ok((int)r->vol,(int)r->parent)){r->result=-7;break;}
        r->name[27]=0;
        if(!can_write_vol(r->vol)){r->result=-5;logline("Permission denied: FS rename");return 0;}
        if(!can_perm(r->vol,r->inode,FM_WRITE)){r->result=-5;logline("Permission denied: FS rename");return 0;}
        if(r->type==2 && !can_perm(r->vol,r->parent,FM_WRITE)){r->result=-5;logline("Permission denied: FS rename");return 0;}
        // type==2 asks for a move to req.parent (rename + reparent in one step).
        if(r->type==2)r->result=fs_move(r->vol,r->inode,r->parent,r->name);
        else r->result=fs_rename(r->vol,r->inode,r->name);
        return 0;
    }
    case FSATTR:{
        if(!(caps&FILES) || !valid(a,sizeof(FsReq),1))break;
        FsReq *r=(FsReq*)a;
        if(r->vol>=IDE_SLOTS)break;
        r->result=fs_attr(r->vol,r->inode,r);
        if(r->result==0){
            uid_name(r->ownerUid,r->ownerName,sizeof r->ownerName);
            r->ownerRole=uid_role(r->ownerUid);
        }
        return 0;
    }
    case FSCHMOD:{
        // Owner or SYSTEM may change the ACL; administrators must take
        // ownership first. Execute bits are preserved by fs_chmod.
        if(!(caps&FILES) || !valid(a,sizeof(FsReq),1))break;
        FsReq *r=(FsReq*)a;
        if(r->vol>=IDE_SLOTS)break;
        unsigned newMode=r->mode;
        r->result=fs_attr(r->vol,r->inode,r);
        if(r->result<0)break;
        unsigned uid=effective_uid(),role=effective_role();
        int allowed=(role==ROLE_SYSTEM) || (uid!=0 && r->ownerUid==uid && !(r->flags&IF_PROTECTED));
        if(!allowed){
            r->result=-5;logline("Permission denied: FS chmod");
        }else{
            int rc=fs_chmod(r->vol,r->inode,newMode);
            fs_attr(r->vol,r->inode,r);
            uid_name(r->ownerUid,r->ownerName,sizeof r->ownerName);
            r->ownerRole=uid_role(r->ownerUid);
            r->result=rc;
            if(rc==0)logcat("Permissions changed: ",r->name);
        }
        return 0;
    }
    case FSTAKEOVER:{
        // Take ownership: only administrators or SYSTEM. Protected system
        // entries reject direct writes until an administrator takes them over.
        if(!(caps&FILES) || !valid(a,sizeof(FsReq),1))break;
        FsReq *r=(FsReq*)a;
        if(r->vol>=IDE_SLOTS)break;
        unsigned uid=effective_uid(),role=effective_role();
        if(role<ROLE_ADMIN){
            r->result=-5;logline("Permission denied: take ownership");return 0;
        }
        if(fs_attr(r->vol,r->inode,r)<0){r->result=-1;return 0;}
        int rc=fs_takeover(r->vol,r->inode,uid);
        if(rc==0){
            logcat("Ownership taken: ",r->name);
            fs_attr(r->vol,r->inode,r);
            uid_name(r->ownerUid,r->ownerName,sizeof r->ownerName);
            r->ownerRole=uid_role(r->ownerUid);
            r->result=0;
        }else r->result=rc;
        return 0;
    }
    case STYLE:{
        // An application requests its own window chrome style from the compositor.
        // The WebDeck browser host also draws its own title strip.
        if((current>10 && current!=BROWSER_SLOT) || current==9)break;
        unsigned flags=0,color=0;
        if(a){
            if(!valid(a,sizeof(WinStyle),0))break;
            WinStyle *w=(WinStyle*)a;
            flags=w->flags&(STYLE_FUSED|STYLE_BORDERLESS);color=w->color&0xffffff;
            if(!(flags&STYLE_FUSED))color=0;
            stats.styleDrag[current]=w->dragFrom;
        }
        stats.styleFlags[current]=flags;stats.styleColor[current]=color;
        if(current)tasks[0].sleeping=0;
        return 0;
    }
    case LAUNCH:{
        // Launching asks the compositor to open a window. A package process may
        // only launch itself or the package manager.
        if(!(caps&FILES))break;
        if((a<1 || a>=APP_FIRST) && a!=BROWSER_SLOT)break;
        if(a==4 || a==8 || a==9)break;
        if(current>=PKG_SLOT0 && a!=current && a!=PACK_SLOT)break;
        if(a>=PKG_SLOT0 && a!=BROWSER_SLOT && !pkg_id(a-PKG_SLOT0)[0])break;
        request=a;return 0;
        break;
    }
    case DIALOG:{
        if(!(caps&CLIENT) || !valid(a,sizeof(MessageBox),0))break;
        const MessageBox *box=(const MessageBox*)a;
        return post_box(current,box->kind,box->title,box->text);
    }
    case MSGNEXT:
        if(current || !valid(a,sizeof(MessageEvent),1))break;
        if(!msgCount)return 0;
        copy((void*)a,&messages[msgHead],sizeof(MessageEvent));
        return 1;
    case MSGACK:
        if(current || !msgCount || a!=messages[msgHead].seq)break;
        msgHead=(msgHead+1)%MSG_CAP;msgCount--;return 0;
    case LOADERACK:break;
    case TERMSUBMIT:{
if(current==9)break;
        if(!(caps&CLIENT) || current==9)break;
        if(termCmdBusy || (stats.ask&(1u<<10)))break;
        if(!valid(a,1,0))break;
        unsigned n=0;
        while(n<TERM_CMD && valid(a+n,1,0) && *(const char*)(u64)(a+n)){termCmd[n]=*(const char*)(u64)(a+n);n++;}
        if(n>=TERM_CMD)break;
        termCmd[n]=0;
        termCmdBusy=1;termReplyLen=0;termReplyDone=0;termApiRole=sessionRole;termApiUid=sessionUid;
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
        termApiActive=1;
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
        termReplyDone=1;termApiActive=0;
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
        // Dwm may launch stopped desktop applications, the shell and packages.
        if(i>=COUNT || i==9)break;
        if(!(caps&MANAGE) && !(current==0 && action==STOP && i>=PKG_SLOT0) && !(current==0 && action==START && ((i>=1 && i<=3) || (i>=5 && i<=7) || i==8 || i==10 || i>=11)))break;
        Process *q=stats.proc+i;
        if(action==START){
            if(slab_base(i)/1024+SIZE/1024>mem_total_kb)break;
        if(tasks[i].alive || ((stats.ask|stats.failed|stats.late)&taskbit(i)))break;
            if(i>=APP_FIRST || (i>=PKG_SLOT0 && !pkg_id(i-PKG_SLOT0)[0]))break;
            stats.failed&=~taskbit(i);stats.late&=~taskbit(i);stats.ask&=~taskbit(i);
            unsigned rights=i==6?CLIENT:(i==7 || i>=PKG_SLOT0)?CLIENT|FILES:tasks[i].caps;
            create(i,rights,0,0);
            if(i==2)logline("Notes restarted");
            return 0;
        }
        if(!tasks[i].alive || expected!=(q->instance&65535))break;
        if(action==STOP){
            // A critical service cannot be brought back by the kernel alone,
            // so ending it is a system failure: show the blue screen.
            if(svc_critical(i)){
                logline("Critical service stopped");
                fatal("CRITICAL SERVICE STOPPED",0x43524954,0,0,0,i);
            }
            static const char *reason[COUNT]={"Prism stopped","Pulse stopped","Notes stopped","Atlas stopped","Beacon stopped","Settings stopped","Tools stopped","Viewer stopped","Desktop stopped","Peer stopped","Terminal stopped","Package stopped","Package stopped","Package stopped"};
            logline(i>=APP_FIRST?"Application stopped":reason[i]);
            if(i>=APP_FIRST)drop_temp(i);
            if(linux_state[i].brk)child_finish(i,9);
            linux_release(i);
            tasks[i].alive=q->alive=q->paused=pending[i]=0;
            tasks[i].sleeping=0;uacQueue&=~(1ULL<<i);slotUacKeep[i]=0;
            stats.late&=~taskbit(i);stats.failed&=~taskbit(i);stats.ask&=~taskbit(i);
            if(!i){stats.failed|=1;heartbeat[0]=ticks;}
            if(request==i)request=0;
            return 0;
        }
        if((action==PAUSE || action==RESUME) && (i==2 || i==3)){
            q->paused=action==PAUSE;heartbeat[i]=ticks;stats.late&=~taskbit(i);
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
        if(perm_ok(PERM_TIME) && valid(a,sizeof(Clock),1)){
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
        // A long composition can span the next wakeup. Don't lose that tick
        // by sleeping again after the scheduler already resumed Dwm.
        if(current==10 && ready_pos!=out_pos)return 0;
        if(!current && pointerTick!=ticks){pointerTick=ticks;return 0;}
        // An input IRQ can preempt a client between its last EVENT and WAIT.
        if(head[current]!=tail[current]){
            wakeAt[current]=0;
            p->sleeping=0;
        }else if(a && (caps&CLIENT)){
            // Optional timeout in ticks (10 ms units) for smooth animation pacing.
            unsigned delay=a>100?100:a;
            wakeAt[current]=ticks+delay;
            p->sleeping=1;
        }else{
            wakeAt[current]=0;
            p->sleeping=1;
        }
        if(current==4){heartbeat[4]=ticks;stats.late&=~(1u<<4);stats.ask&=~(1u<<4);}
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
    case EXIT:
        if(current>=APP_FIRST)drop_temp(current);
        if(current<COUNT)sigViews[current].valid=0;
        p->alive=stats.proc[current].alive=pending[current]=0;
        p->sleeping=0;uacQueue&=~(1ULL<<current);slotUacKeep[current]=0;
        stats.late&=~taskbit(current);stats.ask&=~taskbit(current);
        tasks[0].sleeping=0;
        return 0;
    case REGISTER:{
        // An application registers a file extension it can open.
        if(!current || !(caps&CLIENT) || !perm_ok(PERM_REGISTRY) || !valid(a,sizeof(RegReq),1))break;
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
        if(ext[0]=='.' && ext[1] && ((app>=1 && app<=3) || app==5 || app==6 || app==7 || app==10 || app==BROWSER_SLOT) && effective_role()>=ROLE_USER){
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
        if(o->vol>=IDE_SLOTS || o->app<1 || (o->app>=APP_FIRST && o->app!=BROWSER_SLOT) || o->app==4 || o->app==8 || o->app==9)break;
        openPending.valid=1;openPending.vol=o->vol;openPending.inode=o->inode;openPending.app=o->app;
        for(int i=0;i<27 && o->name[i];i++)openPending.name[i]=o->name[i];
        openPending.name[27]=0;
        if(o->app<COUNT && tasks[o->app].alive)tasks[o->app].sleeping=0;
        o->result=0;
        return 0;
    }
    case PKGLIST:{
        // Only system programs read the package store, and only inside their
        // own request block.
        if(!(caps&FILES) || current>=PKG_SLOT0 || !valid(a,sizeof(PkgReq),1))break;
        PkgReq *r=(PkgReq*)a;
        int idx=(int)r->mask;
        r->result=pkg_list(idx,r);
        r->running=idx>=0 && idx<PKG_MAX && tasks[PKG_SLOT0+idx].alive?1u:0u;
        if(r->result<0){r->id[0]=0;r->files=0;r->bytes=0;}
        return 0;
    }
    case PKGREAD:{
        // Read one file that an installed package shipped with itself.
        if(!(caps&FILES) || current>=PKG_SLOT0 || !valid(a,sizeof(PkgReq),1))break;
        PkgReq *r=(PkgReq*)a;
        int len=pkg_read((int)r->mask,r->name,r->data,sizeof r->data);
        r->result=len<0?-5:len;
        r->dataSize=len<0?0:(unsigned)len;
        return 0;
    }
    case PKGINSPECT:{
        // Look at a .pkg file before deciding to install it.
        if(!(caps&FILES) || current>=PKG_SLOT0 || !valid(a,sizeof(PkgReq),1))break;
        PkgReq *r=(PkgReq*)a;
        r->pkgPath[63]=0;
        r->result=pkg_inspect(r->pkgPath,r);
        logline(r->pkgPath);
        logline(r->result==0?"insp:ok":r->result==-1?"insp:-1":r->result==-2?"insp:-2":r->result==-6?"insp:-6":"insp:other");
        return 0;
    }
    case PKGINSTALL:{
        // Install a .pkg file into /Apps/<id>. r->perms is the permission
        // subset the user approved; the kernel records it and enforces it.
        if(!(caps&FILES) || current>=PKG_SLOT0 || !valid(a,sizeof(PkgReq),1))break;
        PkgReq *r=(PkgReq*)a;
        r->pkgPath[63]=0;
        if(!r->pkgPath[0]){r->result=-1;break;}
        int idx=-1;
        int res=pkg_install(r->pkgPath,r->perms,&idx);
        r->result=res;
        if(res==0){
            r->mask=(unsigned)idx;
            stats.pkgGen++;
            logline("Package store updated");
        }
        return 0;
    }
    case PKGUNINSTALL:{
        if(!(caps&FILES) || current>=PKG_SLOT0 || !valid(a,sizeof(PkgReq),0))break;
        PkgReq *r=(PkgReq*)a;
        int idx=(int)r->mask;
        if(idx>=0 && idx<PKG_MAX && tasks[PKG_SLOT0+idx].alive){r->result=-8;break;}
        r->result=pkg_uninstall(idx);
        if(r->result==0){stats.pkgGen++;logline("Package store updated");}
        return 0;
    }
    case PKGPERMS:{
        // Change what an installed package is allowed to do, live.
        if(!(caps&FILES) || current>=PKG_SLOT0 || !valid(a,sizeof(PkgReq),0))break;
        PkgReq *r=(PkgReq*)a;
        int idx=(int)r->mask;
        r->result=pkg_set_perms(idx,r->perms);
        if(r->result==0 && idx>=0 && idx<PKG_MAX)pkgGrant[idx]=pkg_perms(idx);
        if(r->result==0)stats.pkgGen++;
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
    case FILEDLGOPEN:{
        // 浏览窗口由调用方在自己的进程里用 create_window() 申请（见 user/filedlg.h）。
        // 这里只记录发起方，供合成器保持其窗口在前台；内核不另起进程。
        if(!(caps&FILES) || !valid(a,sizeof(FileDlg),1))break;
        FileDlg *r=(FileDlg*)a;
        r->owner=current;r->state=FILEDLG_IDLE;
        return 0;
    }
    case FILEDLGREQ:
        break;
    case FILEDLGREPLY:
        break;
    case FILEDLGRESULT:{
        if(!valid(a,sizeof(FileDlg),1))break;
        FileDlg *r=(FileDlg*)a;
        r->path[0]=0;r->owner=current;r->state=FILEDLG_IDLE;
        return 0;
    }
    case NETREQ:{
        // A client asks the user-mode network service (NetSvc.stx) for a job.
        // Only one request is in flight at a time, like the terminal mailbox.
        if(current==9 || current==SVC_SLOT || !perm_ok(PERM_NET))break;
        if(!valid(a,sizeof(NetReq),0))break;
        if(netReq.active)break;
        if(netDone)break;
        NetReq *r=(NetReq*)a;
        if(!r->op)break;
        netReq.req=*r;
        netReq.req.result=0;netReq.req.value=0;netReq.req.len=0;
        netReq.active=1;netReq.taken=0;netReq.owner=current;netDataLen=0;
        if(!tasks[SVC_SLOT].alive)create(SVC_SLOT,CLIENT|FILES,0,0);
        if(tasks[SVC_SLOT].alive)tasks[SVC_SLOT].sleeping=0;
        return 0;
    }
    case NETPOLL:{
        // NetSvc fetches the pending request (returns 1 + fields). The owner
        // polls for the finished reply (returns 1 + NetReq) and clears it.
        if(!valid(a,sizeof(NetReq),1))break;
        NetReq *r=(NetReq*)a;
        if(current==SVC_SLOT){
            if(!netReq.active || netReq.taken)return 0;
            *r=netReq.req;
            r->result=0;r->value=0;r->len=0;r->buf=0;r->cap=0;
            netReq.taken=1;
            return 1;
        }
        if(netDone && netReq.owner==current){
            unsigned out=r->buf,cap=r->cap;
            *r=netReply;r->buf=out;r->cap=cap;
            unsigned n=netDataLen;if(n>cap)n=cap;
            if(n && (!out || !valid(out,n,1)))n=0;
            if(n)copy((void*)out,netData,n);
            r->len=n;
            netDataLen=0;netDone=0;tasks[SVC_SLOT].sleeping=0;
            return 1;
        }
        return 0;
    }
    case NETREPLY:{
        // NetSvc answers the outstanding request. Large bodies are staged in
        // kernel memory and copied to the owner when it collects the reply.
        if(current!=SVC_SLOT || !valid(a,sizeof(NetReq),0))break;
        if(!netReq.active)break;

        NetReq *r=(NetReq*)a;
        unsigned n=r->len;if(n>NET_DATA_MAX)n=NET_DATA_MAX;
        if(n){
            if(!r->buf || !valid(r->buf,n,0))n=0;
            else copy(netData,(const void*)r->buf,n);
        }
        netDataLen=n;
        netReply=*r;netReply.op=netReq.req.op;netReply.len=n;
        netReply.buf=0;netReply.cap=0;
        netReq.active=0;netDone=1;
        if(netReq.owner<COUNT)tasks[netReq.owner].sleeping=0;
        return 0;
    }
    case NETSETTIME:{
        // Only the network service may publish the Internet clock.
        if(current!=SVC_SLOT)break;
        netSynced=1;netBase=a-ticks/100;
        logline("NTP time synced");
        return 0;
    }
    case NETINFO:{
        // Read-only adapter state for the user-mode network service.
        if(current!=SVC_SLOT || !valid(a,sizeof(NetInfo),1))break;
        NetInfo *ni=(NetInfo*)a;
        ni->present=net.present;ni->link=net.link;ni->speed=net.speed;
        ni->timeOk=netSynced;ni->localTime=netSynced?netBase+ticks/100+8u*3600u:0;
        ni->ip=0x0a00020fu;ni->gw=0x0a000202u;
        for(int k=0;k<6;k++)ni->mac[k]=net.mac[k];
        return 0;
    }
    case NETTX:{
        // The network service asks the kernel driver to run a privileged job
        // (NTP fetch). The driver call runs here, in the service's syscall.
        if(current!=SVC_SLOT || !valid(a,sizeof(NetReq),1))break;
        NetReq *r=(NetReq*)a;
        r->result=0;
        if(r->op==NET_OP_SEND && net.send){
            if(r->len>=14 && r->len<=1600 && r->buf && valid(r->buf,r->len,0)){
                r->result=net.send((const u8*)r->buf,r->len)?1:0;
                if(r->result)net.tx+=r->len;
            }
        }else if(r->op==NET_OP_RECV && net.recv){
            if(r->cap>=14 && r->cap<=1600 && r->buf && valid(r->buf,r->cap,1)){
                int n=ln_netrecv((u8*)r->buf,r->cap);
                if(n>0){net.rx+=(unsigned)n;r->len=(unsigned)n;r->result=1;}
                else r->len=0;
            }
        }else if(r->op==NET_OP_TIME && net.ntp && net.link){
            unsigned utc=0;
            if(net.ntp(&utc)){r->value=utc;r->result=1;logline("NetSvc NTP ok");}
            else logline("NetSvc NTP fail");
        }else if(r->op==NET_OP_TIME){
            logline("NetSvc link down");
        }else if(r->op==NET_OP_PING){
            r->result=net.link?1:0;
            r->value=net.speed;
        }else if(r->op==NET_OP_DNS){
            /* Resolve the hostname in text[] to an IPv4 address in value. */
            r->value=0;
            r->text[sizeof r->text-1]=0;
            if(net.dns && net.link){unsigned ip=0;if(net.dns(r->text,&ip)){r->value=ip;r->result=1;}}
            logline(r->result?"NetSvc DNS ok":"NetSvc DNS failed");
        }
        return 0;
    }
    case PRIVQUERY:{
        return tasks[current].priv;
    }
    case PRIVREQUEST:
        // Elevation is negotiated at launch from the signed manifest; a
        // process can never silently promote itself, and SYSTEM is reserved
        // for the kernel-pinned compositor and network service.
        return -1;
    case SIGQUERY:{
        if(!(caps&FILES) || !valid(a,sizeof(SigQuery),1))break;
        SigQuery *q=(SigQuery*)a;
        sig_fill_query(q->vol,q->inode,q);
        return 0;
    }
    case SIGVIEW:{
        if(!valid(a,sizeof(SigViewReq),0))break;
        int fromview=0;
        if(current==3)fromview=0;
        else if(current>=APP_FIRST && current<COUNT && sigViews[current].valid)fromview=1;
        else break;
        SigViewReq r=*(const SigViewReq*)a;
        if(r.kind>SIGVIEW_CERT)r.kind=SIGVIEW_DETAIL;
        if(r.sigIndex>=SIG_MAX)r.sigIndex=0;
        SigViewReq copy=r;static SigQuery q;
        if(fromview){
            if(r.vol!=sigViews[current].req.vol || r.inode!=sigViews[current].req.inode)return -1;
            q=sigViews[current].query;
            copy.sigIndex=sigViews[current].req.sigIndex;
        }else{
            sig_fill_query(r.vol,r.inode,&q);
            if(q.result<0 || q.count==0)return -1;
            if(r.sigIndex>=q.count)r.sigIndex=0;
            copy.sigIndex=r.sigIndex;
        }
        SpawnReq app={0,0};
        if(fs_lookup(0,"/System/Apps/SigView.stx",&app.inode)<0)return -1;
        int inst=spawn_file(&app,0);
        if(inst<=0)return -1;
        for(unsigned i=APP_FIRST;i<LINUX_OWNERS;i++){
            if(stats.proc[i].instance==(unsigned)inst){
                sigViews[i].valid=1;sigViews[i].req=copy;sigViews[i].query=q;
                return 0;
            }
        }
        return -1;
    }
    case SIGVIEWGET:{
        if(current<APP_FIRST || current>=COUNT || !sigViews[current].valid)break;
        if(!valid(a,sizeof(SigViewInfo),1))break;
        SigViewInfo *info=(SigViewInfo*)a;
        info->req=sigViews[current].req;info->query=sigViews[current].query;
        return 0;
    }
    case UACASK:{
        // The compositor asks whether opening this (already loaded) system app
        // requires explicit user consent. It never runs a consent UI for core
        // services or ordinary user programs.
        if(current || !(caps&VIDEO))break;
        if(a>=COUNT || !slot_admin_required(a) || !tasks[a].alive)return 0;
        // Consent is per launch: once this instance has been granted admin
        // rights, focusing, resizing or clicking inside its window must not
        // keep re-prompting. A restarted instance starts at USER again and is
        // gated by the launch path.
        if(tasks[a].priv==PRIV_ADMIN)return 0;
        tasks[a].priv=PRIV_USER; // revoke any previous launch's approval
        slotUacKeep[a]=1;
        uacQueue|=(1ULL<<a);
        tasks[0].sleeping=0;
        return 1;
    }
    case UACQUERY:{
        if(current || !valid(a,sizeof(UacRequest),1))break;
        UacRequest *q=(UacRequest*)a;
        q->active=0;
        for(unsigned i=0;i<COUNT;i++)if(uacQueue&(1ULL<<i)){
            q->active=1;q->slot=i;
            q->requiredPriv=slotReqPriv[i];
            q->signStatus = slotSigStatus[i]==STS_TRUSTED?SIGSTATUS_TRUSTED:
                            slotSigStatus[i]==STS_UNKNOWN?SIGSTATUS_UNKNOWN:
                            slotSigStatus[i]==STS_INVALID?SIGSTATUS_INVALID:SIGSTATUS_NONE;
            q->algorithm=slotAlg[i];
            q->signedTime=slotSignedTime[i];
            q->timestampTime=slotTsTime[i];
            q->timestampOk=slotTsOk[i];
            q->hasManifest=slotHasManifest[i];
            q->keepAlive=slotUacKeep[i];
            const char *nm=apps.slot[i].name;
            unsigned c=0;for(;c<27 && nm[c];c++)q->name[c]=nm[c];q->name[c]=0;
            for(c=0;c<64;c++){q->signer[c]=slotSigner[i][c];q->issuer[c]=slotIssuer[i][c];}
            return 1;
        }
        return 0;
    }
    case UACRESP:{
        if(current || !valid(a,sizeof(UacDecision),0))break;
        UacDecision *d=(UacDecision*)a;
        unsigned i=d->slot;
        if(i>=COUNT || !(uacQueue&(1ULL<<i)))break;
        uacQueue&=~(1ULL<<i);
        if(d->allow){
            if(slot_admin_required(i))tasks[i].priv=PRIV_ADMIN;
            tasks[i].sleeping=0;
            logcat("UAC allowed: ",apps.slot[i].name);
        }else{
            if(slotUacKeep[i]){
                // Existing preloaded app stays alive at USER level; the
                // compositor simply does not open its window.
                tasks[i].priv=PRIV_USER;
            }else{
                if(linux_state[i].brk)child_finish(i,9);
                linux_release(i);
                if(i>=APP_FIRST)drop_temp(i);
                tasks[i].alive=stats.proc[i].alive=stats.proc[i].paused=pending[i]=0;
                tasks[i].sleeping=0;
                stats.late&=~taskbit(i);stats.failed&=~taskbit(i);stats.ask&=~taskbit(i);
                if(request==i)request=0;
            }
            logcat("UAC denied: ",apps.slot[i].name);
        }
        slotUacKeep[i]=0;
        tasks[0].sleeping=0;
        return 0;
    }
    case PRIVSET:{
        // Only kernel-pinned SYSTEM processes may lower privileges, and no
        // caller can hand out SYSTEM: that tier is reserved for core services.
        if(tasks[current].priv!=PRIV_SYSTEM)break;
        unsigned i=a&0xffff,level=(a>>16)&0xff;
        if(i>=COUNT || i==9 || level>PRIV_ADMIN)break;
        if(core_service_slot(i) || i==4 || i==8)break; // core services are pinned
        if(level>=tasks[i].priv)break;                // lower-only; no self-promotion
        tasks[i].priv=level;
        return 0;
    }
    case WHOAMI:{
        if(!valid(a,sizeof(AccountInfo),1))break;
        AccountInfo *i=(AccountInfo*)a;
        for(int k=0;k<16;k++)i->name[k]=sessionName[k];
        i->role=sessionRole;i->flags=0;i->uid=sessionUid;
        return (int)sessionRole;
    }
    case AUTH:{
        // Starting a session is reserved to the compositor (lock screen),
        // Settings and Terminal's interactive prompt; a mailbox command served
        // by Terminal may not change the session.
        if(current!=0 && current!=5 && current!=10)break;
        if(termApiActive)break;
        if(!valid(a,sizeof(AccountReq),1))break;
        AccountReq r;copy(&r,(void*)a,sizeof r);
        r.name[15]=0;r.password[ACCT_MAX_PASS-1]=0;r.result=-1;
        if(authFails>=5 && ticks-authFailTick<3000){
            r.result=-3;
        }else{
            int k=acct_find(r.name);
            if(k>=0 && !(accts[k].flags&ACCT_DISABLED) && accts[k].hash==acct_hash((unsigned)k,r.password)){
                authFails=0;session_set((unsigned)k);r.result=(int)accts[k].role;
                logcat("Account session: ",sessionName);
            }else{
                authFails++;authFailTick=ticks;r.result=-1;
                logline("Account login failed");
            }
        }
        copy((void*)a,&r,sizeof r);
        return 0;
    }
    case USERS:{
        if(!valid(a,sizeof(AccountList),1))break;
        AccountList *l=(AccountList*)a;
        for(unsigned k=0;k<MAXACCT;k++){
            if(accts[k].used){
                scpy_n(l->item[k].name,accts[k].name,16);
                l->item[k].role=accts[k].role;l->item[k].flags=accts[k].flags;
                l->item[k].uid=accts[k].uid;
            }
            else{l->item[k].name[0]=0;l->item[k].role=0;l->item[k].flags=0;l->item[k].uid=0;}
        }
        l->count=(int)acctCount;
        return 0;
    }
    case USERADD:{
        if(!valid(a,sizeof(AccountReq),1))break;
        AccountReq r;copy(&r,(void*)a,sizeof r);
        r.name[15]=0;r.password[ACCT_MAX_PASS-1]=0;r.result=-1;
        unsigned actor=effective_role();
        int okrole = r.role<=ROLE_SYSTEM && (r.role<ROLE_SYSTEM || actor==ROLE_SYSTEM);
        if(actor>=ROLE_ADMIN && r.name[0] && okrole){
            unsigned role=r.role;
            int k=acct_add(r.name,r.password,role,0);
            r.result=k>=0?0:(k==-2?-2:-1);
            if(k>=0)logcat("Account added: ",r.name);
        }else logline("Permission denied: USERADD");
        copy((void*)a,&r,sizeof r);
        return 0;
    }
    case USERDEL:{
        if(!valid(a,sizeof(AccountReq),1))break;
        AccountReq r;copy(&r,(void*)a,sizeof r);
        r.name[15]=0;r.result=-1;
        int k=acct_find(r.name);
        if(effective_role()>=ROLE_ADMIN && k>=0 && !(accts[k].flags&ACCT_BUILTIN) &&
           (unsigned)k!=sessionAcct && !(accts[k].role>=ROLE_ADMIN && acct_admins()<=1)){
            accts[k].used=0;acctCount--;r.result=0;
            logcat("Account deleted: ",r.name);
        }else logline("Permission denied: USERDEL");
        copy((void*)a,&r,sizeof r);
        return 0;
    }
    case PASSWD:{
        if(!valid(a,sizeof(AccountReq),1))break;
        AccountReq r;copy(&r,(void*)a,sizeof r);
        r.name[15]=0;r.password[ACCT_MAX_PASS-1]=0;r.old[ACCT_MAX_PASS-1]=0;r.result=-1;
        int k=acct_find(r.name[0]?r.name:sessionName);
        if(k>=0 && !(accts[k].flags&ACCT_DISABLED)){
            unsigned role=effective_role();
            int self=(unsigned)k==sessionAcct && accts[k].hash==acct_hash((unsigned)k,r.old);
            if(role>=ROLE_ADMIN || self){
                accts[k].hash=acct_hash((unsigned)k,r.password);r.result=0;
                logcat("Account password changed: ",accts[k].name);
            }
        }
        if(r.result<0)logline("Permission denied: PASSWD");
        copy((void*)a,&r,sizeof r);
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
            stats.late|=taskbit(i);
            if((i>0 && i<8) || i==10 || i==11 || i>=PKG_SLOT0)stats.ask|=taskbit(i);
        }
    }
    // The compositor cannot process input once it has stalled.
    if(tasks[0].alive && ticks-heartbeat[0]>400){
        tasks[0].alive=stats.proc[0].alive=0;
        stats.late|=1u;
    }
    if(tasks[4].alive && ticks-heartbeat[4]>800){
        stats.late|=1u<<4;stats.ask|=1u<<4;
    }
}
static void fault_task(unsigned v,Frame *f){
    // Stop all users of the same mm before releasing its pages, even
    // when the fault was taken by the thread group leader.
    unsigned leader=MM(current);
    if(linux_state[leader].brk){
        child_finish(leader,v==6?4:11);
        for(unsigned u=0;u<COUNT;u++)if(MM(u)==leader){
            tasks[u].alive=tasks[u].sleeping=stats.proc[u].alive=0;
            wait_kind[u]=wait_deadline[u]=clear_tid[u]=robust_head[u]=0;
            MM(u)=u;
        }
        current=leader;
    }
    Task *p=tasks+current;
    u64 fault;
    asm volatile("mov %%cr2,%0":"=r"(fault));
    if(linux_state[MM(current)].brk){
        loghex("LinuxFault v/err/addr",v,f->error,fault);
        loghex("LinuxFault ip/usp/rbp",f->ip,f->usp,f->rbp);
        loghex("LinuxFault rax/rdi/rsi",f->rax,f->rdi,f->rsi);
        loghex("LinuxFault rdx/rcx/r8",f->rdx,f->rcx,f->r8);
        loghex("LinuxFault r13/r12/rbx",f->r13,f->r12,f->rbx);
        for(unsigned k=0;k<0x90;k+=16)if(linux_range(f->rax+k,16,0))loghex("LinuxFault shm q",*(u64*)(f->rax+k),*(u64*)(f->rax+k+8),k);
        if(linux_range(f->r13,0x40,0))loghex("LinuxFault r13 q0/q1",*(u64*)f->r13,*(u64*)(f->r13+8),0);
        for(unsigned k=0x10;k<0x120;k+=16)if(linux_range(f->r13+k,16,0))loghex("LinuxFault rdi q",*(u64*)(f->r13+k),*(u64*)(f->r13+k+8),k);
        if(linux_range(f->r13-0x88,0x90,0))for(unsigned k=0;k<0x90;k+=16)loghex("LinuxFault base q",*(u64*)(f->r13-0x88+k),*(u64*)(f->r13-0x88+k+8),k);
        if(linux_range(f->rdi,0x80,0))loghex("LinuxFault rdi48/50/58",*(u64*)(f->rdi+0x48),*(u64*)(f->rdi+0x50),*(u64*)(f->rdi+0x58));
        if(linux_range(f->rax,32,0))loghex("LinuxFault rax0/rax8",*(u64*)f->rax,*(u64*)(f->rax+8),0);
        if(linux_range(f->rax,32,0))loghex("LinuxFault rax16/rax24",*(u64*)(f->rax+16),*(u64*)(f->rax+24),0);
        for(unsigned k=0;k<high_count[MM(current)];k++){
            HighArea *r=&high_areas[MM(current)][k];
            if(fault>=r->lo && fault<r->hi)loghex("LinuxFault fault area",r->lo,r->hi,r->prot);
            if((f->rdi>=r->lo && f->rdi<r->hi) || (f->rax>=r->lo && f->rax<r->hi))
                loghex("LinuxFault obj area",r->lo,r->hi,r->prot);
        }
        for(unsigned k=0;k<high_count[MM(current)];k++){
            HighArea *r=&high_areas[MM(current)][k];
            if(f->ip>=r->lo && f->ip<r->hi)loghex("LinuxFault area lo/hi/prot",r->lo,r->hi,r->prot);
        }
        for(unsigned k=0;k<40;k++){
            unsigned j=(tr_pos+96-40+k)%96;
            loghex("LAST nr arg1 ret",tr_buf[j][0],tr_buf[j][1],tr_buf[j][2]);
        }
    }
    linux_release(current);
    p->alive=0;stats.proc[current].alive=stats.proc[current].paused=0;
    if(current==6 && !(tests&1) && v==13 && f->ip==BASE+14){
        tests|=1;logline("PASS denied input and port IO");
    }else if(current==7 && !(tests&2) && v==14 && fault==BASE && (f->error&7)==7){
        tests|=2;logline("PASS read-only code");
    }else if(current==9 && !(tests&4) && v==14 && fault==SIZE && (f->error&7)==4){
        tests|=4;logline("PASS peer RAM unmapped");
    }else if(current!=9){
        unsigned bit=taskbit(current);
        pending[current]=0;
        if(request==current)request=0;
        if(current>=APP_FIRST)drop_temp(current);
        stats.failed|=bit;stats.late&=~bit;
        if(current)stats.ask|=bit;
        tasks[0].sleeping=0;
        char trace[]="Fault 00 ip=00000000";
        const char *digits="0123456789ABCDEF";
        trace[6]=digits[(v>>4)&15];trace[7]=digits[v&15];
        for(int k=0;k<8;k++)trace[19-k]=digits[(f->ip>>(4*k))&15];
        logline(trace);
        char t2[]="addr=00000000 err=00";
        for(int k=0;k<8;k++)t2[12-k]=digits[(fault>>(4*k))&15];
        t2[18]=digits[(f->error>>4)&15];t2[19]=digits[f->error&15];
        logline(t2);
        logline("User exception awaiting confirmation");
        return;
    }else logline("Unexpected user fault");
    if(tests==7)logline("Isolation 3/3");
}
#ifdef LINUX_TRACE
static void trace_word(const char *label,u64 x){
    char buf[17];
    for(int i=0;i<16;i++)buf[15-i]="0123456789abcdef"[(x>>(i*4))&15];
    buf[16]=0;logcat(label,buf);
}
#endif
static Frame *dispatch_impl(Frame *f){
    unsigned v=f->vector;
    if(v==1 && (f->cs&3)){
        if(shm_watch_tid==current){
            f->flags&=~0x100ull;
            unsigned m=MM(current);u64 base=0,q0=0,q1=0;
            for(unsigned k=0;k<high_count[m];k++){
                HighArea *r=&high_areas[m][k];
                if(HP_SHM(r->prot)==3 && !HP_OFF(r->prot)){base=r->lo;q0=*(volatile u64*)base;q1=*(volatile u64*)(base+8);break;}
            }
            int hit=(q0==0xFFFFFFFF00000000ull);
            if(hit || shm_watch_count<80){
                loghex("SHM step ip/va/q0",shm_watch_fault_ip,shm_watch_fault_va,q0);
                loghex("SHM step q1/after/cnt",q1,f->ip,shm_watch_count);
            }
            shm_watch_count++;shm_watch_tid=0;
            if(hit){shm_watch_done=1;loghex("SHM target hit",f->ip,shm_watch_fault_ip,q0);}
            else if(shm_watch_count>4000)shm_watch_done=1;
            else high_watch_rearm(m);
            return f;
        }
        u64 dr6=0,dr0=0,dr7=0;asm volatile("mov %%dr0,%0; mov %%dr6,%1; mov %%dr7,%2":"=r"(dr0),"=r"(dr6),"=r"(dr7));
        loghex("DBG ip/dr6",f->ip,dr6,dr0);
        loghex("DBG dr7/flags/rsp",dr7,f->flags,f->usp);
        if(1){
            u64 fs=linux_fs[current],can=0,sav=0;
            if(fs && linux_range(fs+0x28,8,0))can=*(volatile u64*)(fs+0x28);
            if(f->rbp>=0x30 && linux_range(f->rbp-0x30,8,0))sav=*(volatile u64*)(f->rbp-0x30);
            loghex("DBGcanary fs/save/zf",can,sav,f->flags&0x40);
        }
        asm volatile("xor %%eax,%%eax; mov %%rax,%%dr7; mov %%rax,%%dr6":::"rax","memory");
        return f;
    }
    if(v==2 || v==18){
        loghex("NMI vec/cs/ip",f->vector,f->cs,f->ip);
        loghex("NMI err/fl/sp",f->error,f->flags,(u64)f);
        u64 *nq=(u64*)f;for(unsigned k=0;k<24;k+=3)loghex("NMI q",nq[k],nq[k+1],nq[k+2]);
        fatal(v==2?"NON-MASKABLE INTERRUPT":"MACHINE CHECK",v,(unsigned)f->error,(unsigned)f->ip,0,current);
    }
    if(v==65){
        // Reschedule IPI from the BSP tick: acknowledge the local APIC and
        // preempt the current user task into the SMP scheduler.
        apic_write(0xb0,0);
        if(!(f->cs&3))return f;
        tasks[current].saved=f;
        return schedule();
    }
    if(v>=32 && v<48){
        if(!systemBooted){boot_early_irq(v-32);return f;}
        irq(v-32);
        if(v==33 || v==44){
            uiAwakeUntil=ticks+80;
            tasks[0].sleeping=0;
        }
        if(v==32){
            if(f->cs&3)charge();
            if(ticks%100==0){sample();gpu_sample();}
            unsigned ptr=input.pointer();
            if(ptr!=lastPointer){
                lastPointer=ptr;uiAwakeUntil=ticks+80;tasks[0].sleeping=0;
            }
            if((int)(uiAwakeUntil-ticks)>=0 || ticks%100==0)tasks[0].sleeping=0;
            for(unsigned i=1;i<COUNT;i++)if(wakeAt[i] && (int)(ticks-wakeAt[i])>=0){
                wakeAt[i]=0;
                if(tasks[i].alive)tasks[i].sleeping=0;
            }
            linux_expire_waits();
            linux_poll_expire();
            if(ticks%100==0){tasks[1].sleeping=0;tasks[8].sleeping=0;}
            #ifdef LINUX_TRACE
            if(ticks%500==0 && wide_owner){loghex("TRNOW",ticks,current,tr_pos);for(unsigned k=0;k<24;k++){unsigned j=(tr_pos+96-24+k)%96;loghex("TR",tr_buf[j][0],tr_buf[j][1],tr_buf[j][2]);}}
            #endif
            if(ticks%25==0)tick_housekeeping();
            if(!(ticks%1000)){
                for(unsigned u=APP_FIRST;u<COUNT;u++){
                    if(tasks[u].alive && tasks[u].saved && linux_state[u].brk){
                        loghex("LIN run ip/rsp/pid",tasks[u].saved->ip,tasks[u].saved->usp,stats.proc[u].instance);
                        for(unsigned k=0;k<12;k++){
                            unsigned j=(tr_pos+96-12+k)%96;
                            loghex("LIN last nr/a/ret",tr_buf[j][0],tr_buf[j][1],tr_buf[j][2]);
                        }
                        break;
                    }
                }
            }
            if(cpuCount>1){
                apic_write(0x310,0);apic_write(0x300,0x000c4041u);
            }
        }
        if(!(f->cs&3))return f;
        // Ring-3 time slice expired: store the interrupted frame and pick a
        // runnable task.  Without this the BSP never preempted user code.
        if(v==32){
            tasks[current].saved=f;
            return schedule();
        }
        return f;
    } else if(!(f->cs&3)){
        u64 cr2;asm volatile("mov %%cr2,%0":"=r"(cr2));
        loghex("KEXC vec/cs/ip",f->vector,f->cs,f->ip);
        loghex("KEXC err/cr2/cpu",f->error,cr2,cpu_id());
        loghex("KEXC fl/sp/fp",f->flags,(u64)f+160,(u64)f);
        loghex("KEXC usp/ss/cur",f->usp,f->ss,current);
        u64 *q=(u64*)f;
        for(unsigned k=0;k<24;k+=3)loghex("KEXC q",q[k],q[k+1],q[k+2]);
        fatal("KERNEL EXCEPTION",v,(unsigned)f->error,(unsigned)f->ip,(unsigned)cr2,current);
    }
    Task *p=tasks+current;
    p->saved=f;
    if(v==14 && linux_page_fault(f->error,f->ip)){
        if(shm_watch_tf){f->flags|=0x100ull;shm_watch_tf=0;}
        return f;
    }
#ifdef LINUX_TRACE
    if(current==wide_owner && wide_owner && v==32 && !(ticks%100))trace_word("rip ",f->ip);
#endif
    if(v<32 && spawning()){child_finish(current,v==6?4:11);f->rax=spawn_return(f);return f;}
    if(v<32) fault_task(v,f);
    else if(v==49){
        if(!linux_state[MM(current)].brk)fault_task(6,f);
        else {
#ifdef LINUX_TRACE
            static unsigned count;
            unsigned nr=f->rax;
#endif
            unsigned __nr=f->rax,__a1=f->rdi;
            f->rax=linux_call(f);
#ifdef LINUX_TRACE
            if(((s64)f->rax<0 && __nr!=3) || __nr==56 || __nr==59 || __nr==61)loghex("ABI pid/nr/ret",stats.proc[MM(current)].instance,__nr,f->rax);
#endif
            if((current==wide_owner && wide_owner) || linux_state[MM(current)].brk){
                tr_buf[tr_pos][0]=__nr;tr_buf[tr_pos][1]=__a1;tr_buf[tr_pos][2]=f->rax;
                tr_pos=(tr_pos+1)%96;
                            }
#ifdef LINUX_TRACE
            if(current==wide_owner && count++<1800 && (nr==9 || nr==10 || nr==257 || nr==11 || nr==12 || (s64)f->rax<0)){
                trace_word("sys ",nr);
                trace_word("arg1 ",f->rdi);
                trace_word("arg2 ",f->rsi);trace_word("prot ",f->rdx);trace_word("flags ",f->r10);
                trace_word("out ",f->rax);
            }
#endif
            if(p->alive && !p->sleeping)return resume_task(f);
        }
    }
    else if(v==48 && linux_state[MM(current)].brk)fault_task(6,f);
    else if(v==48){
        unsigned op=(unsigned)f->rax;
        u32 arg=op==WIN32CALL?(u32)f->rcx:(u32)f->rbx;
        f->rax=(u64)(unsigned)syscall(p,op,arg,f);
        if(p->alive && !p->sleeping)return resume_task(f);
    }
    return schedule();
}
Frame *dispatch(Frame *f){
    bkl_acquire();
    Frame *r=dispatch_impl(f);
    bkl_release();
    return r;
}
void kmain(void){
    for(unsigned a=0x600000;a<0x630000;a+=4)*(volatile u32*)a=0;
    for(unsigned i=0;i<sizeof tasks;i++)((volatile u8*)tasks)[i]=0;
    for(unsigned i=0;i<COUNT;i++){mm_owner[i]=i;task_owner[i]=0xffu;}
    serial_init();logline("Statky 64-bit protected mode");
    tables();acct_init();devices_init();boot_splash_start();asm volatile("sti":::"memory");fonts_init();sdk_init();svc_init();linux_vm_init();
    video.map=kmap_phys;
    gpu_init();hw_init(&stats);gpuStamp=clock_now();
    smp_init();
    boot_splash_kernel_done();
    create(0,VIDEO|INPUT|MODE|POWER|FILES,0,0);
    create(1,CLIENT|MANAGE,0,0);create(2,CLIENT,0,0);
    // int 48(KEY), require -1, then attempt OUT. Unexpected success hits UD2.
    static const u8 io[]={0xb8,KEY,0,0,0,0xcd,48,0x83,0xf8,0xff,0x74,2,0x0f,0x0b,0xe6,0x80,0x0f,0x0b};
    static const u8 ro[]={0xc6,0x04,0x25,0,0,0,4,0,0x0f,0x0b};
    static const u8 peer[]={0x8b,0x04,0x25,0,0,0x40,0,0x0f,0x0b};
    create(3,CLIENT|FILES,0,0);
    create(4,SUPERVISE,0,0);
    create(5,CLIENT|MODE|FILES,0,0);
    create(6,0,io,sizeof io);create(7,0,ro,sizeof ro);create(9,0,peer,sizeof peer);
    create(8,CLIENT|FILES,0,0);
    create(10,CLIENT|FILES,0,0);
    // The package manager (store + installer) is a system application.
    create(PACK_SLOT,CLIENT|FILES,0,0);
    // Auto-start the user-mode network service host (SYSTEM level). It syncs
    // the Internet clock on startup and serves NETREQ clients afterwards.
    create(SVC_SLOT,CLIENT|FILES,0,0);
    // WebDeck Browser host: starts with the desktop so its dock entry is
    // available immediately. It is an ordinary user-mode app; the kernel adds
    // no WebDeck logic. Slot SVC_SLOT+1 is reserved for it.
    {
        const unsigned bs=SVC_SLOT+1;
        const char *bp="/System/Apps/Browser.stx";
        unsigned j=0;while(bp[j] && j<127){images[bs].path[j]=bp[j];j++;}
        images[bs].path[j]=0;images[bs].vol=0;
        create(bs,CLIENT|FILES,0,0);
        if(!tasks[bs].alive)logline("WebDeck Browser failed");
        else logline("WebDeck Browser ready");
    }
    // Read the installed package store from /Apps so a reboot restores every
    // installed program and its granted permissions.
    stats.pkgGen=(unsigned)pkg_scan();
    if(stats.pkgGen)logline("Packages restored");
    registry[0].ext[0]='.';registry[0].ext[1]='t';registry[0].ext[2]='x';registry[0].ext[3]='t';registry[0].ext[4]=0;
    registry[0].app=7;regChosen[0]=0; // 系统默认关联：.txt 由文件查看器打开
    registry[1].ext[0]='.';registry[1].ext[1]='c';registry[1].ext[2]='m';registry[1].ext[3]='d';registry[1].ext[4]=0;
    registry[1].app=10;regChosen[1]=1; // .cmd 脚本由终端直接运行
    registry[2].ext[0]='.';registry[2].ext[1]='s';registry[2].ext[2]='h';registry[2].ext[3]=0;
    registry[2].app=10;regChosen[2]=1; // .sh 脚本由终端直接运行
    registry[3].ext[0]='.';registry[3].ext[1]='p';registry[3].ext[2]='k';registry[3].ext[3]='g';registry[3].ext[4]=0;
    registry[3].app=PACK_SLOT;regChosen[3]=1; // .pkg 由包管理中心安装
    registry[4].ext[0]='.';registry[4].ext[1]='h';registry[4].ext[2]='t';registry[4].ext[3]='m';registry[4].ext[4]='l';registry[4].ext[5]=0;
    registry[4].app=BROWSER_SLOT;regChosen[4]=1; // .html 由 StatkyOS WebDeck 打开
    registry[5].ext[0]='.';registry[5].ext[1]='h';registry[5].ext[2]='t';registry[5].ext[3]='m';registry[5].ext[4]=0;
    registry[5].app=BROWSER_SLOT;regChosen[5]=1; // .htm 由 StatkyOS WebDeck 打开
    regCount=6;
    period=clock_now();
    systemBooted=1;
    asm volatile("cli":::"memory");
    Frame *f=activate(0);
    paging=1;
    // Fetch the internet clock before any task runs. The driver only touches
    // its own identity-mapped buffers, so the kernel page directory is fine.
    // The user-mode network service (NetSvc.stx, slot SVC_SLOT) performs the
    // NTP sync by calling NETTX; the kernel no longer fetches time on its own.
    if(net.present)logline(net.link?"Network service host ready":"Network link down");
    smp_refresh();
    smp_go=1;
    launch(f);
}




