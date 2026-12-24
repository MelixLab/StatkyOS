#include "drivers.h"
#include "../drivers/io.h"
Display video;
Input input;
unsigned ticks;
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


void irq(unsigned i){
    if(i==0)ticks++;
    if(i==1 || i==12)input.irq();
    if(i>=8)outb(0xa0,32);
    outb(0x20,32);
}
void devices_init(void){
    outb(32,17);outb(160,17);outb(33,32);outb(161,40);
    outb(33,4);outb(161,2);outb(33,1);outb(161,1);
    outb(33,255);outb(161,255);
    fs_init();
    int (*display_entry)(Display*)=(void*)load_pe("/System/Drivers/Canvas.sys",0x200000,0x200000,0x40000,0);
    int (*input_entry)(Input*)=(void*)load_pe("/System/Drivers/Pointer.sys",0x240000,0x240000,0x40000,0);
    if(!display_entry(&video) || !input_entry(&input))panic("Device init failed");
    logline(input.absolute?"Absolute pointer":"Relative pointer");
    outb(0x43,0x36);outb(0x40,11932&255);outb(0x40,11932>>8);
    outb(33,0xf8);outb(161,0xef);
}


