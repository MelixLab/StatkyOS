#include "../kernel/drivers.h"
#include "io.h"

// 调试：串口打印一行（带超时，不依赖中断/锁）
static void g3d_log(const char *s){ while(*s){ for(unsigned w=0;w<20000u;w++){ if(inb(0x3fd)&0x20u) break; } outb(0x3f8,(u8)*s++); } }

static u32 *fb;
static unsigned vmware, iobase;
static u32 fifo_phys;
static const char *gpu_name;
static unsigned scrw=WIDTH, scrh=HEIGHT, stride=WIDTH*4;
static unsigned max_w=2048, max_h=1280;
static u32 vram_bytes=16*1024*1024;
static Display *gpuSelf;
// GPU usage accounting: pixels pushed per interval give the 3D/copy load.

static void wrmsr(unsigned reg, u32 lo, u32 hi) {
    asm volatile("wrmsr" :: "c"(reg), "a"(lo), "d"(hi));
}
static void rdmsr(unsigned reg, u32 *lo, u32 *hi) {
    asm volatile("rdmsr" : "=a"(*lo), "=d"(*hi) : "c"(reg));
}
// 将帧缓冲物理区间设为 MTRR 写合并（WC），否则逐像素写 PCI 帧缓冲会非常慢
static int set_wc(u32 base, u32 bytes) {
    u32 a, b, c, d;
    asm volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1));
    if (!(d & (1u << 12))) return 0;
    u32 lo, hi;
    rdmsr(0xfe, &lo, &hi);
    if (!(lo & (1u << 8))) return 0;
    unsigned count = lo & 0xff;
    if (count > 8) count = 8;
    for (unsigned i = 0; i < count; i++) {
        u32 blo, bhi, mlo, mhi;
        rdmsr(0x200 + i * 2, &blo, &bhi);
        rdmsr(0x201 + i * 2, &mlo, &mhi);
        if (!(mlo & (1u << 11))) {
            u32 defl, defh;
            rdmsr(0x1f8, &defl, &defh);
            if (!(defl & (1u << 11))) {
                defl = (defl & ~0xffu) | 6u | (1u << 11);
                wrmsr(0x1f8, defl, defh);
            }
            wrmsr(0x200 + i * 2, (base & 0xfffff000u) | 1u, 0);
            wrmsr(0x201 + i * 2, (~(bytes - 1u) & 0xfffff000u) | (1u << 11), 0);
            return 1;
        }
    }
    return 0;
}

static u32 pci_read(unsigned dev, unsigned fn, unsigned off) {
    outl(0xcf8, 0x80000000u | (dev << 11) | (fn << 8) | (off & 0xfc));
    return inl(0xcfc);
}
static void pci_write(unsigned dev, unsigned fn, unsigned off, u32 value) {
    outl(0xcf8, 0x80000000u | (dev << 11) | (fn << 8) | (off & 0xfc));
    outl(0xcfc, value);
}

static u32 svga_read(unsigned index) {
    outl((u16)iobase, index);
    return inl((u16)(iobase + 1));
}
static void svga_write(unsigned index, u32 value) {
    outl((u16)iobase, index);
    outl((u16)(iobase + 1), value);
}

/* VMware SVGA 命令 FIFO：内核通过 map 回调把临时窗口指向 FIFO 所在物理页 */
static volatile u32 *fifo_view(void) {
    if (gpuSelf && gpuSelf->map) return (volatile u32 *)gpuSelf->map(fifo_phys);
    return (volatile u32 *)(u64)fifo_phys;
}
static void svga_update_to(volatile u32 *f,unsigned x,unsigned y,unsigned w,unsigned h){
    u32 min=f[0],max=f[1],next=f[2],stop=f[3];
    if(!min || max<=min+20 || next<min || next>=max || stop<min || stop>=max)return;
    // SVGA_CMD_UPDATE consists of five words. Wrap each word at FIFO_MAX.
    unsigned freeBytes=stop>next?stop-next:max-next+stop-min;
    if(freeBytes<=20){svga_write(21,1);return;}
    const u32 words[]={1,x,y,w,h};
    for(int i=0;i<5;i++){
        f[next/4]=words[i];
        next+=4;if(next==max)next=min;
    }
    asm volatile("sfence":::"memory");
    f[2]=next;if(gpuSelf)gpuSelf->rawCommands++;
}
static void svga_update(unsigned x,unsigned y,unsigned w,unsigned h){
    svga_update_to(fifo_view(),x,y,w,h);
}
static void SYSV display_boot_flush(unsigned x,unsigned y,unsigned w,unsigned h){
    // The boot page table identity-maps PCI MMIO, and every task page table
    // keeps the FIFO page identity-mapped by create(); this path avoids the
    // per-task scratch slot and is safe from the timer IRQ.
    if(vmware && fifo_phys && w && h)svga_update_to((volatile u32*)(u64)fifo_phys,x,y,w,h);
}
static unsigned gpuCmds,gpuPixels,copyPixels;
static void gpu_account(unsigned pixels,int copy){
    gpuCmds++;
    gpuPixels+=pixels;
    if(copy)copyPixels+=pixels;
    if(gpuSelf){
        gpuSelf->rawPixels=gpuPixels;
        gpuSelf->rawCopyPixels=copyPixels;
        gpuSelf->rawCommands=gpuCmds;
        unsigned used=scrw*scrh*4/1024;
        gpuSelf->vramUsedKB=used<vram_bytes/1024?used:vram_bytes/1024;
    }
}

/* ---- SVGA3D guest-backed (GB) 路径 ---------------------------------------
 * 专职暂存区：物理 0x3800000..0x3c00000（Dwm 页表映射到虚拟 0x6800000）。
 * 低端约 3.3MiB 用作「呈现缓冲」：Dwm 继续在 CANVAS 合成；PRESENT 时先把
 * 脏矩形拷进呈现缓冲，再用 UPDATE_GB_IMAGE + UPDATE_GB_SCREENTARGET 让
 * GPU/屏目标扫描输出。屏目标永远只看到画完的帧，不会扫到半成品 CANVAS，
 * 同时 CPU 写的是普通内存而不是 PCI 显存。高端页面存放 OTable/MOB 页表。
 * 3D 命令失败、同步卡死或分辨率变化时，销毁 3D 屏目标并立即把当前 CANVAS
 * 全屏刷回 2D FIFO（软件合成），这样不会出现“屏目标还挂着、2D 更新全进
 * 显存却看不见”的假死画面。 */
#define G3D_VA   0x6800000u
#define G3D_PA   0x3800000u
#define G3D_END  0x3c00000u
#define G3D_TBL_RESERVE 0x10000u
static unsigned g3d_state;      // 0 未尝试，1 已启用，2 已回退
static unsigned g3d_w,g3d_h;
static u32 g3d_bytes,g3d_tbl_next;
static unsigned g3d_frames,syncWarned,need_full_2d;

typedef struct { u8 b[512]; unsigned n; } G3dCmd;
static void gc_reset(G3dCmd *c){ c->n=0; }
static void gc_u32(G3dCmd *c,u32 v){ *(u32*)(c->b+c->n)=v; c->n+=4; }
static void gc_hdr(G3dCmd *c,u32 id,u32 size){ gc_u32(c,id); gc_u32(c,size); }

static u32 g3d_page(void){
    if(g3d_tbl_next<G3D_PA+g3d_bytes+4096u) return 0;
    g3d_tbl_next-=4096u;
    u32 pa=g3d_tbl_next;
    u8 *p=(u8*)(G3D_VA+(pa-G3D_PA));
    for(unsigned i=0;i<4096;i++) p[i]=0;
    return pa;
}
// 构造一个指向连续物理区 data_pa 的 MOB：1 页用 PT64_0，≤512 页用
// PT64_1（一张页表页），再多用 PT64_2（根页 + 多张叶页）。
static int g3d_define_mob(G3dCmd *c,u32 mobid,u32 data_pa,u32 bytes){
    u32 np=(bytes+4095u)>>12;
    u32 root_pa=0, depth=4;
    if(np<=1u){
        root_pa=data_pa;
        depth=4;
    }else if(np<=512u){
        root_pa=g3d_page(); if(!root_pa) return 0;
        u64 *pt=(u64*)(G3D_VA+(root_pa-G3D_PA));
        for(u32 i=0;i<np;i++) pt[i]=((u64)data_pa>>12)+i;
        depth=5;
    }else{
        u32 nl=(np+511u)>>9;
        if(nl>512u) return 0;
        root_pa=g3d_page(); if(!root_pa) return 0;
        u64 *root=(u64*)(G3D_VA+(root_pa-G3D_PA));
        for(u32 l=0;l<nl;l++){
            u32 leaf_pa=g3d_page(); if(!leaf_pa) return 0;
            u64 *leaf=(u64*)(G3D_VA+(leaf_pa-G3D_PA));
            u32 first=l*512u, n=np-first; if(n>512u)n=512u;
            for(u32 i=0;i<n;i++) leaf[i]=((u64)data_pa>>12)+first+i;
            root[l]=(u64)leaf_pa>>12;
        }
        depth=6;
    }
    gc_hdr(c,1135 /*DEFINE_GB_MOB64*/,20);
    gc_u32(c,mobid); gc_u32(c,depth);
    gc_u32(c,(u32)((u64)root_pa>>12)); gc_u32(c,0);
    gc_u32(c,(np?np:1u)<<12);
    return 1;
}
static void g3d_set_otable(G3dCmd *c,u32 type,u32 table_pa){
    gc_hdr(c,1115 /*SET_OTABLE_BASE64*/,24);
    gc_u32(c,type);
    gc_u32(c,table_pa>>12); gc_u32(c,0);      // PPN64
    gc_u32(c,4096); gc_u32(c,0);              // size / validSize
    gc_u32(c,4 /*PT64_0*/);
}
static unsigned g3d_free(u32 nx,u32 st,u32 mn,u32 mx){
    if(nx<mn || nx>=mx || st<mn || st>mx) return 0;
    if(nx>=st) return (mx-nx)+(st-mn);
    return st-nx;
}
static int g3d_submit(G3dCmd *c){
    if(!gpuSelf||!gpuSelf->map) return 0;
    volatile u32 *f=(volatile u32*)gpuSelf->map(fifo_phys);
    u32 mn=f[0],mx=f[1];
    if(!mn||mx<=mn+64||c->n>=mx-mn) return 0;
    unsigned len=(c->n+3u)&~3u;
    for(;c->n<len;c->n++) c->b[c->n]=0;
    u32 nx=f[2],st=f[3];
    if(nx<mn||nx>=mx) return 0;
    u32 free_sp=g3d_free(nx,st,mn,mx);
    for(unsigned spin=0; free_sp<=len+8u && spin<200000u; spin++){
        asm volatile("pause":::"memory");
        st=f[3]; free_sp=g3d_free(nx,st,mn,mx);
    }
    if(free_sp<=len+8u) return 0;
    // 命令跨过 FIFO 末尾时按 dword 拆成两段：尾段写在 [nx,mx)，头段写在
    // [min,min+rest)。不使用 SVGA_FIFO_RESERVED（该字段的语义随版本不同，
    // 误用会让宿主停止解析整条 FIFO，表现为用一会儿后整屏冻住）。
    u32 tail=mx-nx;
    u32 first=tail<len?tail:len;
    volatile u32 *p=f+(nx>>2);
    const u32 *s=(const u32*)c->b;
    for(unsigned i=0;i<first/4;i++) p[i]=s[i];
    if(first<len){
        volatile u32 *q=f+(mn>>2);
        unsigned rest=(len-first)/4;
        for(unsigned i=0;i<rest;i++) q[i]=s[first/4+i];
    }
    asm volatile("sfence":::"memory");
    u32 nn;
    if(first<len) nn=mn+(len-first);
    else { nn=nx+len; if(nn>=mx) nn=mn; }
    if(nn>=mx) nn=mn;
    f[2]=nn;
    asm volatile("sfence":::"memory");
    gpuCmds++;
    return 1;
}
static int g3d_sync(void){
    svga_write(21 /*SYNC*/,1 /*GENERIC*/);
    for(unsigned i=0;i<400000u;i++){
        if(!svga_read(22 /*BUSY*/)) return 1;
        asm volatile("pause":::"memory");
    }
    return 0;
}
static void g3d_destroy_st(void){
    G3dCmd c; gc_reset(&c);
    gc_hdr(&c,1125 /*DESTROY_GB_SCREENTARGET*/,4);
    gc_u32(&c,0);
    if(!g3d_submit(&c)){ g3d_sync(); g3d_submit(&c); }
    g3d_sync();
}
static int g3d_try_init(const u32 *canvas){
    if(!gpuSelf || (gpuSelf->caps3d&3u)!=3u) return 0;
    svga_write(52 /*DEV_CAP*/,0 /*SVGA3D_DEVCAP_3D*/);
    if(!svga_read(52)) return 0;
    if(svga_read(55 /*ST_MAX_W*/)<scrw || svga_read(56 /*ST_MAX_H*/)<scrh) return 0;
    u32 bytes=(u32)scrw*(u32)scrh*4u;
    if(bytes>SIZE || bytes+G3D_TBL_RESERVE>G3D_END-G3D_PA) return 0;
    g3d_bytes=bytes; g3d_tbl_next=G3D_END;
    // 先和宿主协商 3D 硬件版本（不协商时部分宿主会按旧版 3D 处理命令）。
    volatile u32 *f=fifo_view();
    if(f && f[7] && f[288]!=f[7]) f[288]=f[7];
    // CANVAS -> 呈现缓冲（普通内存，后续只由 PRESENT 更新）。
    {
        u32 *dst=(u32*)G3D_VA; const u32 *src=canvas;
        unsigned n=bytes>>2;
        asm volatile("rep movsl":"+D"(dst),"+S"(src),"+c"(n)::"memory");
        asm volatile("mfence":::"memory");
    }
    G3dCmd c;
    u32 tables[5];
    for(int t=0;t<5;t++){ tables[t]=g3d_page(); if(!tables[t]) return 0; }
    for(int t=0;t<5;t++){
        gc_reset(&c); g3d_set_otable(&c,(u32)t,tables[t]);
        if(!g3d_submit(&c)){ g3d_sync(); if(!g3d_submit(&c)){ g3d_destroy_st(); return 0; } }
    }
    // GB MOB 0 -> 呈现缓冲物理页（PT64_2 页表，页表面板在暂存区高端）。
    gc_reset(&c);
    if(!g3d_define_mob(&c,0,G3D_PA,bytes)){ g3d_destroy_st(); return 0; }
    if(!g3d_submit(&c)){ g3d_sync(); if(!g3d_submit(&c)){ g3d_destroy_st(); return 0; } }
    // GB 表面 0：屏幕尺寸、X8R8G8B8（与 DWM 的 0x00RRGGBB 像素匹配）、单 mip。
    gc_reset(&c); gc_hdr(&c,1097,36);
    gc_u32(&c,0); gc_u32(&c,(1u<<5)|(1u<<6)|(1u<<16)); gc_u32(&c,1);
    gc_u32(&c,1); gc_u32(&c,0); gc_u32(&c,0);
    gc_u32(&c,(u32)scrw); gc_u32(&c,(u32)scrh); gc_u32(&c,1);
    if(!g3d_submit(&c)){ g3d_sync(); if(!g3d_submit(&c)){ g3d_destroy_st(); return 0; } }
    // BIND_GB_SURFACE(0, mob 0)
    gc_reset(&c); gc_hdr(&c,1099,8);
    gc_u32(&c,0); gc_u32(&c,0);
    if(!g3d_submit(&c)){ g3d_sync(); if(!g3d_submit(&c)){ g3d_destroy_st(); return 0; } }
    // UPDATE_GB_IMAGE：告知宿主表面初始内容来自呈现缓冲。
    gc_reset(&c); gc_hdr(&c,1101,36);
    gc_u32(&c,0); gc_u32(&c,0); gc_u32(&c,0);
    gc_u32(&c,0); gc_u32(&c,0); gc_u32(&c,0);
    gc_u32(&c,(u32)scrw); gc_u32(&c,(u32)scrh); gc_u32(&c,1);
    if(!g3d_submit(&c)){ g3d_sync(); if(!g3d_submit(&c)){ g3d_destroy_st(); return 0; } }
    // DEFINE_GB_SCREENTARGET(stid 0) 主屏
    gc_reset(&c); gc_hdr(&c,1124,28);
    gc_u32(&c,0); gc_u32(&c,(u32)scrw); gc_u32(&c,(u32)scrh);
    gc_u32(&c,0); gc_u32(&c,0);
    gc_u32(&c,1 /*PRIMARY*/); gc_u32(&c,96);
    if(!g3d_submit(&c)){ g3d_sync(); if(!g3d_submit(&c)){ g3d_destroy_st(); return 0; } }
    // BIND_GB_SCREENTARGET(0, image{sid 0, face 0, mip 0})
    gc_reset(&c); gc_hdr(&c,1126,16);
    gc_u32(&c,0); gc_u32(&c,0); gc_u32(&c,0); gc_u32(&c,0);
    if(!g3d_submit(&c)){ g3d_sync(); if(!g3d_submit(&c)){ g3d_destroy_st(); return 0; } }
    // UPDATE_GB_SCREENTARGET 全屏
    gc_reset(&c); gc_hdr(&c,1127,20);
    gc_u32(&c,0); gc_u32(&c,0); gc_u32(&c,0);
    gc_u32(&c,(u32)scrw); gc_u32(&c,(u32)scrh);
    if(!g3d_submit(&c)){ g3d_sync(); if(!g3d_submit(&c)){ g3d_destroy_st(); return 0; } }
    if(!g3d_sync()){ g3d_destroy_st(); return 0; }
    g3d_w=scrw; g3d_h=scrh; g3d_frames=0; syncWarned=0;
    return 1;
}
// GPU 3D 呈现一帧：把 CANVAS 中改动区域拷入呈现缓冲，再通告 GB 表面与屏目标。
static int g3d_present(Rect *r,const u32 *canvas){
    if(!canvas || !r || !r->w || !r->h) return 0;
    u32 *dst=(u32*)G3D_VA;
    for(unsigned j=0;j<r->h;j++){
        u32 *d=dst+(u64)(r->y+j)*scrw+r->x;
        const u32 *s=canvas+(u64)(r->y+j)*scrw+r->x;
        unsigned n=r->w;
        asm volatile("rep movsl":"+D"(d),"+S"(s),"+c"(n)::"memory");
    }
    asm volatile("mfence":::"memory");
    G3dCmd c; gc_reset(&c);
    gc_hdr(&c,1101,36);
    gc_u32(&c,0); gc_u32(&c,0); gc_u32(&c,0);
    gc_u32(&c,r->x); gc_u32(&c,r->y); gc_u32(&c,0);
    gc_u32(&c,r->w); gc_u32(&c,r->h); gc_u32(&c,1);
    gc_hdr(&c,1127,20);
    gc_u32(&c,0); gc_u32(&c,r->x); gc_u32(&c,r->y);
    gc_u32(&c,r->w); gc_u32(&c,r->h);
    if(!g3d_submit(&c)){
        if(!g3d_sync() || !g3d_submit(&c)) return 0;
    }
    g3d_frames++;
    if((g3d_frames%120u)==0u){
        if(!g3d_sync() && !syncWarned){ syncWarned=1; g3d_log("G3D:sync-slow\r\n"); }
    }
    return 1;
}
static void g3d_teardown(void){
    if(g3d_state==1){
        g3d_sync();
        g3d_destroy_st();
        g3d_log("G3D:off\r\n");
    }
    g3d_state=2;
    if(gpuSelf) gpuSelf->caps3d&=~4u;
}
static void SYSV gpu_panic_begin(void){
    if(vmware && g3d_state==1){
        g3d_teardown();
        need_full_2d=0; // panic 会在 fb 上重画整屏，不需要再拷 CANVAS
    }else if(g3d_state==0) g3d_state=2;
    if(gpuSelf) gpuSelf->caps3d&=~4u;
}
static void SYSV gpu_panic_flush(void){
    if(vmware && fb && scrw && scrh) svga_update(0,0,scrw,scrh);
}
static void copy_full_to_fb(const u32 *buf){
    for(unsigned j=0;j<scrh;j++){
        u32 *dst=(u32 *)((u8 *)fb + (u64)j * stride);
        const u32 *src=buf+(u64)j*scrw;
        unsigned n=scrw;
        asm volatile("rep movsl":"+D"(dst),"+S"(src),"+c"(n)::"memory");
    }
}

static void SYSV paint(const u32 *buf, Rect *r) {
    // 3D 后端：仅当 VMware SVGA 硬件支持 SVGA_CAP_3D + GB Objects、且当前
    // 分辨率与初始化时一致才走 GPU 3D；否则（QEMU、旧显卡、模式改变或
    // 3D 初始化失败）回退到软件合成 + 2D FIFO。
    if(vmware && g3d_state!=2){
        if(g3d_state==0){
            if(g3d_try_init(buf)){
                g3d_state=1;
                if(gpuSelf)gpuSelf->caps3d|=4u; // bit2: GPU 3D GB 呈现已启用
                g3d_log("G3D:init-ok\r\n");
            }else{
                g3d_state=2;
                need_full_2d=1;
                g3d_log("G3D:init-fail\r\n");
            }
        }
        if(g3d_state==1 && (scrw!=g3d_w || scrh!=g3d_h)){
            g3d_teardown();
            need_full_2d=1;
        }
        if(g3d_state==1){
            asm volatile("mfence" ::: "memory");
            Rect rr=*r;
            if(g3d_present(&rr,buf)){
                gpu_account(rr.w*rr.h,0);
                return;
            }
            g3d_log("G3D:fallback\r\n");
            g3d_teardown();
            need_full_2d=1;
        }
    }
    if(need_full_2d && buf && fb){
        // 刚从 3D 屏目标切回 2D：把当前整帧 CANVAS 刷进线性显存并全屏通告，
        // 避免屏目标撤掉后屏幕停在旧画面上看起来像死机。
        copy_full_to_fb(buf);
        asm volatile("sfence" ::: "memory");
        if(vmware) svga_update(0,0,scrw,scrh);
        need_full_2d=0;
        gpu_account(scrw*scrh,vmware);
        return;
    }
    for (unsigned j = 0; j < r->h; j++) {
        unsigned srcOff = (r->y + j) * scrw + r->x;
        u32 *dst = (u32 *)((u8 *)fb + (u64)(r->y + j) * stride) + r->x;
        const u32 *src = buf + srcOff;
        // x86-64 permits unaligned pairs. Avoid one string-loop iteration
        // per 32-bit pixel when streaming a large damaged rectangle.
        unsigned n = r->w/2;
        asm volatile("rep movsq" : "+D"(dst), "+S"(src), "+c"(n) :: "memory");
        if(r->w&1)*dst=*src;
    }
    asm volatile("sfence" ::: "memory");
    if (vmware) svga_update(r->x, r->y, r->w, r->h);
    gpu_account(r->w*r->h,vmware);
}

static void SYSV display_flush(unsigned x,unsigned y,unsigned w,unsigned h){
    if(vmware && w && h)svga_update(x,y,w,h);
}
static int qemu_mode(unsigned w, unsigned h) {
    outw(0x1ce, 4); outw(0x1cf, 0);
    outw(0x1ce, 1); outw(0x1cf, w);
    outw(0x1ce, 2); outw(0x1cf, h);
    outw(0x1ce, 3); outw(0x1cf, 32);
    outw(0x1ce, 4); outw(0x1cf, 0x41);
    outw(0x1ce, 1); if (inw(0x1cf) != w) return 0;
    outw(0x1ce, 2); if (inw(0x1cf) != h) return 0;
    scrw = w; scrh = h; stride = w * 4;
    return 1;
}
static void svga_program_mode(unsigned w, unsigned h) {
    svga_write(1, 0);
    svga_write(2, w);
    svga_write(3, h);
    svga_write(7, 32);
    svga_write(1, 1);
}
static int vmware_mode(unsigned w, unsigned h) {
    // VMware clamps modes to svga.maxWidth/maxHeight. Reject out-of-range
    // requests before touching the registers, otherwise a failed switch can
    // leave the device in a half-applied mode while the OS believes the old one.
    if (w > max_w || h > max_h) return 0;
    unsigned oldw = scrw, oldh = scrh;
    svga_program_mode(w, h);
    if (svga_read(2) != w || svga_read(3) != h) {
        svga_program_mode(oldw, oldh);
        return 0;
    }
    u32 bpl = svga_read(12);
    scrw = w; scrh = h;
    stride = (bpl >= w * 4 && bpl <= w * 8) ? bpl : w * 4;
    return 1;
}
static int SYSV setmode(unsigned w, unsigned h) {
    if (w < 640 || h < 480 || w > 2048 || h > 1280) return 0;
    if ((u32)w * h * 4 > SIZE || (u32)w * h * 4 > vram_bytes) return 0;
    return vmware ? vmware_mode(w, h) : qemu_mode(w, h);
}

static int qemu_vga(unsigned dev, unsigned fn, Display *d) {
    unsigned addr = 0x80000000u | (dev << 11) | (fn << 8);
    outl(0xcf8, addr);
    if (inl(0xcfc) != 0x11111234u) return 0;
    outl(0xcf8, addr + 16);
    unsigned base = inl(0xcfc) & ~15u;
    if (base < 0x10000000u || (base & 0x3fffffu)) return 0;
    outw(0x1ce, 0x0a);
    unsigned vram = inw(0x1cf) * 64u;
    if (!vram) vram = 16384;
    vram_bytes = vram * 1024u;
    if (!qemu_mode(WIDTH, HEIGHT)) return 0;
    fb = (u32 *)(u64)base;
    vmware = 0;
    gpu_name = "QEMU Standard VGA";
    d->base = base;
    d->pciSlot = (dev << 3) | fn;
    d->paint = paint;
    d->vendor = 0x1234;
    d->device = 0x1112;
    d->vramKB = vram;
    d->accel = 0;
    d->wc = (u32)set_wc(base, SIZE);
    d->name = gpu_name;
    d->width = scrw; d->height = scrh; d->stride = stride;
    d->setmode = setmode;
    d->maxWidth = max_w; d->maxHeight = max_h;
    d->flush = display_flush;
    d->bootFlush = display_boot_flush;
    return 1;
}

static int vmware_vga(unsigned dev, unsigned fn, Display *d) {
    u32 id = pci_read(dev, fn, 0);
    if ((id & 0xffffu) != 0x15adu) return 0;
    u32 devid = id >> 16;
    if (devid != 0x0405u && devid != 0x0710u) return 0;

    pci_write(dev, fn, 4, pci_read(dev, fn, 4) | 7u);
    u32 bar0 = pci_read(dev, fn, 0x10);
    if (!(bar0 & 1u)) return 0;
    iobase = bar0 & ~3u;

    svga_write(0, 0x90000002u);
    u32 ver = svga_read(0);
    if (ver != 0x90000002u && ver != 0x90000001u) return 0;

    svga_write(1, 0);
    // Probe the 3D engine while the device is disabled: capabilities live in
    // register 17. Bit 0x4000 is SVGA_CAP_3D, 0x08000000 guest-backed objects.
    u32 caps = svga_read(17);
    unsigned caps3d = (caps & 0x00004000u ? 1u : 0u) | (caps & 0x08000000u ? 2u : 0u);
    unsigned maxw = svga_read(4), maxh = svga_read(5);
    if (maxw < WIDTH || maxh < HEIGHT) return 0;
    max_w = maxw; max_h = maxh;
    u32 fb_start = svga_read(13), fb_off = svga_read(14);
    u32 mem_start = svga_read(18), mem_size = svga_read(19);
    if (!fb_start || (fb_start & 0x3fffffu) || mem_size < 0x4000u || !mem_start) return 0;
    u32 base = fb_start + fb_off;
    if (base & 0x3fffffu) return 0;
    u32 vram = svga_read(15);
    vram_bytes = vram ? vram : 16u * 1024u * 1024u;
    if ((u32)mem_size > 0x40000u) mem_size = 0x40000u;

    volatile u32 *f = (volatile u32 *)(u64)mem_start;
    u32 min = 0x400u, max = mem_size & ~3u;
    f[0] = min; f[1] = max; f[2] = min; f[3] = min;
    asm volatile("" ::: "memory");
    svga_write(20, 1);
    if (!vmware_mode(WIDTH, HEIGHT)) return 0;

    fifo_phys = mem_start;
    fb = (u32 *)(u64)base;
    vmware = 1;
    gpu_name = devid == 0x0710u ? "VMware SVGA 3" : "VMware SVGA II";
    d->base = base;
    d->pciSlot = (dev << 3) | fn;
    d->paint = paint;
    d->vendor = 0x15ad;
    d->device = devid;
    d->vramKB = vram_bytes >> 10;
    d->accel = 1;
    d->caps3d = caps3d;
    d->panic_begin = gpu_panic_begin;
    d->panic_flush = gpu_panic_flush;
    d->wc = (u32)set_wc(base, SIZE);
    d->name = gpu_name;
    d->width = scrw; d->height = scrh; d->stride = stride;
    d->setmode = setmode;
    d->maxWidth = max_w; d->maxHeight = max_h;
    d->flush = display_flush;
    d->bootFlush = display_boot_flush;
    d->fifoPhys = mem_start;
    return 1;
}

int SYSV DriverEntry(Display *d) {
    gpuSelf = d;
    for (unsigned dev = 0; dev < 32; dev++) {
        for (unsigned fn = 0; fn < 8; fn++) {
            if (qemu_vga(dev, fn, d)) return 1;
            if (vmware_vga(dev, fn, d)) return 1;
        }
    }
    return 0;
}
