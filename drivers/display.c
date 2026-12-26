#include "../kernel/drivers.h"
#include "io.h"

static u32 *fb;
static unsigned vmware, iobase;
static u32 fifo_phys;
static const char *gpu_name;
static unsigned scrw=WIDTH, scrh=HEIGHT, stride=WIDTH*4;
static u32 vram_bytes=16*1024*1024;
// Display traffic and submitted FIFO commands, independent of VirtIO 3D.
static Display *gpuSelf;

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
static void svga_update(unsigned x,unsigned y,unsigned w,unsigned h){
    volatile u32 *f=fifo_view();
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
    f[2]=next;gpuSelf->rawCommands++;
}
static void SYSV paint(const u32 *buf, Rect *r) {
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
    gpuSelf->rawPixels+=r->w*r->h;
    gpuSelf->vramUsedKB=stride*scrh/1024;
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
static int vmware_mode(unsigned w, unsigned h) {
    svga_write(1, 0);
    svga_write(2, w);
    svga_write(3, h);
    svga_write(7, 32);
    svga_write(1, 1);
    if (svga_read(2) != w || svga_read(3) != h) return 0;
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
    unsigned maxw = svga_read(4), maxh = svga_read(5);
    if (maxw < WIDTH || maxh < HEIGHT) return 0;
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
    d->wc = (u32)set_wc(base, SIZE);
    d->name = gpu_name;
    d->width = scrw; d->height = scrh; d->stride = stride;
    d->setmode = setmode;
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
