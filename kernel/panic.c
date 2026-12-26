#include "drivers.h"
#include "../drivers/io.h"
extern const u8 emergency[];
static volatile u32 *screen;
static unsigned vw=WIDTH,vh=HEIGHT;
static void print(int x,int y,const char *s,int scale){
    while(*s && x+18*scale<(int)vw){
        unsigned c=(u8)*s++;
        if(c<32 || c>126)c='?';
        const u8 *p=emergency+(c-32)*199;
        int advance=*p++;
        for(int j=0;j<22;j++)for(int i=0;i<18;i++){
            u8 v=p[(j*18+i)/2];
            unsigned a=(i&1)?(v&15):(v>>4);
            if(!a)continue;
            u32 color=((22+a*15)<<16)|((60+a*13)<<8)|(130+a*8);
            for(int b=0;b<scale;b++)for(int d=0;d<scale;d++)
                if((unsigned)(y+j*scale+b)<vh && (unsigned)(x+i*scale+d)<vw)
                    screen[(y+j*scale+b)*vw+x+i*scale+d]=color;
        }
        x+=advance*scale;
    }
}
static void field(int y,const char *s,u32 value){
    char hex[]="0x00000000";
    for(int j=9;j>=2;j--){hex[j]="0123456789ABCDEF"[value&15];value>>=4;}
    logline(s);logline(hex);
    if(screen){print(104,y,s,2);print(490,y,hex,2);}
}
void fatal(const char *reason,unsigned v,unsigned error,unsigned ip,unsigned address,unsigned pid){
    asm volatile("cli; cld");
    if(video.panic_begin)video.panic_begin();
    logline("STATKY STOP");logline(reason);
    screen=(volatile u32*)video.base;
    vw=video.width?video.width:WIDTH;vh=video.height?video.height:HEIGHT;
    if(screen){
        for(unsigned j=0;j<vw*vh;j++)screen[j]=0x163c82;
        print(100,64,": ( ",5);
        print(104,177,reason,2);
        print(104,226,"Statky OS Panic ! The system stopped to protect your data.",2);
    }
    field(306,"Stop code",v);
    if(pid!=~0u){field(354,"Error",error);field(402,"Instruction",ip);}
    else if(screen && v==0x44534b01){
        print(104,365,"Prism.stx did not restart within 4 seconds.",2);
        print(104,425,"Desktop input and display are unavailable.",2);
    }
    if(v==14)field(450,"Fault address",address);
    if(pid!=~0u)field(498,"Active PID",pid);
    if(screen)print(104,604,"Press R to restart the virtual machine.",2);
    if(video.panic_flush)video.panic_flush();
    // The panels above wrote straight into VRAM, which does not refresh by
    // itself on VMware/QEMU SVGA. Flush the whole frame through the display
    // driver so the blue screen actually shows up.
    if(screen && video.paint){
        Rect full={0,0,vw,vh};
        video.paint((const u32*)screen,&full);
    }
    for(;;){
        unsigned s=inb(0x64);
        if(s&1){u8 k=inb(0x60);if(!(s&32) && k==0x13)outb(0x64,0xfe);}
        asm volatile("pause");
    }
}
void panic(const char *reason){fatal(reason,0x53544f50,0,0,0,~0u);}
