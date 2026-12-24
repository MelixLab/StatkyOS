#include "../kernel/drivers.h"
#include "io.h"
static u32 *fb;
static void paint(const u32 *buf,Rect *r){
    for(unsigned j=0;j<r->h;j++){
        unsigned off=(r->y+j)*WIDTH+r->x,n=r->w;
        u32 *dst=fb+off;
        const u32 *src=buf+off;
        asm volatile("rep movsl":"+D"(dst),"+S"(src),"+c"(n)::"memory");
    }
}
static void vga(int i,int v){outw(0x1ce,i);outw(0x1cf,v);}
int DriverEntry(Display *d){
    for(unsigned i=0;i<32;i++){
        unsigned addr=0x80000000|(i<<11);
        outl(0xcf8,addr);
        if(inl(0xcfc)!=0x11111234)continue;
        outl(0xcf8,addr+16);
        unsigned base=inl(0xcfc)&~15u;
        if(base<0x10000000 || (base&0x3fffff))return 0;
        vga(4,0);vga(1,WIDTH);vga(2,HEIGHT);vga(3,32);vga(4,0x41);
        outw(0x1ce,1);if(inw(0x1cf)!=WIDTH)return 0;
        fb=(void*)base;d->base=base;d->paint=paint;return 1;
    }
    return 0;
}
