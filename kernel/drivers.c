#include "drivers.h"
#include "../drivers/io.h"
Display video;
Input input;
Net net;
unsigned ticks;
unsigned mem_total_kb=64*1024;
void mem_init(void){
    unsigned cnt=*(volatile u32*)0x600;
    if(!cnt || cnt>64){mem_total_kb=64*1024;return;}
    unsigned long long total=0;
    unsigned base_addr=0x610;
    volatile u32 *p=(volatile u32*)base_addr;
    for(unsigned i=0;i<cnt;i++,p+=6){
        if(p[4]!=1)continue;
        unsigned long long base=((unsigned long long)p[1]<<32)|p[0];
        unsigned long long len=((unsigned long long)p[3]<<32)|p[2];
        if(base>=0x100000000ull)continue;
        unsigned long long end=base+len;
        if(end>0x100000000ull)end=0x100000000ull;
        if(end>base)total+=end-base;
    }
    if(total<32ull*1024*1024){mem_total_kb=64*1024;return;}
    unsigned long long kb=total>>10;
    if(kb>0xffffffffull)kb=0xffffffffull;
    mem_total_kb=(unsigned)kb;
}
void serial_init(void){
    outb(0x3f9,0); outb(0x3fb,128); outb(0x3f8,1);
    outb(0x3f9,0); outb(0x3fb,3); outb(0x3fa,7); outb(0x3fc,11);
}
void logline(const char *s){
    do {
        for(int i=0;i<50000 && !(inb(0x3fd)&32);i++);
        outb(0x3f8,*s?*s:10);
    } while(*s++);
}


void boot_splash_irq(void);
void boot_early_irq(unsigned i){
    if(i==0){ticks++;boot_splash_irq();}
    if(i>=8)outb(0xa0,32);
    outb(0x20,32);
}
void irq(unsigned i){
    if(i==0){ticks++;boot_splash_irq();}
    if(i==1 || i==12)input.irq();
    if(i>=8)outb(0xa0,32);
    outb(0x20,32);
}
static u8 cmos_read(u8 reg){
    outb(0x70,reg);
    return inb(0x71);
}
static unsigned bcd(unsigned v){return (v&15)+((v>>4)&15)*10;}
void read_rtc(Clock *c){
    for(int i=0;i<100000 && (cmos_read(0x0a)&0x80);i++);
    unsigned sec=cmos_read(0x00),min=cmos_read(0x02),hour=cmos_read(0x04);
    unsigned wd=cmos_read(0x06),day=cmos_read(0x07),mon=cmos_read(0x08),year=cmos_read(0x09);
    u8 b=cmos_read(0x0b);
    if(!(b&4)){sec=bcd(sec);min=bcd(min);hour=bcd(hour);day=bcd(day);mon=bcd(mon);year=bcd(year);wd=bcd(wd);}
    if(!(b&2) && (hour&0x80)){hour=(hour&0x7f);hour=bcd(hour);hour=(hour==12?12:(hour+12)%24);}
    c->year=2000+year;c->month=mon;c->day=day;c->hour=hour;c->minute=min;c->second=sec;c->weekday=wd;
}
void devices_init(void){
    mem_init();
    outb(32,17);outb(160,17);outb(33,32);outb(161,40);
    outb(33,4);outb(161,2);outb(33,1);outb(161,1);
    outb(33,255);outb(161,255);
    fs_init();
    int (SYSV *display_entry)(Display*)=(void*)load_module("/System/Drivers/Canvas.skd",0x300000,0x300000,0x40000,0);
    int (SYSV *input_entry)(Input*)=(void*)load_module("/System/Drivers/Pointer.skd",0x340000,0x340000,0x40000,0);
    int (SYSV *net_entry)(Net*)=(void*)load_module("/System/Drivers/Net.skd",0x380000,0x380000,0x40000,0);
    if(!display_entry(&video) || !input_entry(&input))panic("Device init failed");
    net.present=0;
    if(net_entry(&net))logline(net.name);
    else logline("No network adapter");
    input.width=video.width;input.height=video.height;
    logline(input.absolute?"Absolute pointer":"Relative pointer");
    outb(0x43,0x36);outb(0x40,11932&255);outb(0x40,11932>>8);
    outb(33,0xf8);outb(161,0xef);
}


