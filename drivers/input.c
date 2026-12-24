#include "../kernel/drivers.h"
#include "io.h"
static Input *self;
static unsigned sw=WIDTH, sh=HEIGHT;
static int x=WIDTH/2,y=HEIGHT/2,buttons,shift;
static u8 keys[64],head,tail;
static int absolute,last,alt,ctrl;
static void ready(void){
    for(int n=100000;n && (inb(0x64)&2);n--);
}
static int read_ps2(void){
    for(int n=100000;n;n--) if(inb(0x64)&1) return inb(0x60);
    return -1;
}
static void command(u8 v){ ready();outb(0x64,v); }
static void data(u8 v){ ready();outb(0x60,v); }
static void mouse(u8 b){
    static u8 p[3],n;
    if(self){sw=self->width?self->width:WIDTH;sh=self->height?self->height:HEIGHT;}
    if(!n && !(b&8)) return;
    p[n++]=b;
    if(n!=3)return;
    n=0; buttons=p[0]&7;
    if(p[0]&192)return;
    x+=p[1]-((p[0]&16)?256:0);
    y-=p[2]-((p[0]&32)?256:0);
    if(x<0)x=0;
    if(y<0)y=0;
    if(x>=(int)sw)x=sw-1;
    if(y>=(int)sh)y=sh-1;
}
static unsigned relative(void){return x|(y<<12)|(buttons<<24);}
static void keyboard(u8 b){
    static const char map[]="\0\0331234567890-=\b\tqwertyuiop[]\n\0asdfghjkl;'\x60\0\\zxcvbnm,./\0*\0 ";
    if((b&127)==42 || (b&127)==54){shift=!(b&128);return;}
    if((b&127)==0x38){alt=!(b&128);return;}
    if((b&127)==0x1d){ctrl=!(b&128);return;}
    if((b&127)==0x58){
        if(!(b&128) && ((tail+1)&63)!=head){keys[tail]=1;tail=(tail+1)&63;}
        return;
    }
    if((b&127)==0x5b){
        if(!(b&128) && ((tail+1)&63)!=head){keys[tail]=2;tail=(tail+1)&63;}
        return;
    }
    if(b>=sizeof map || !map[b])return;
    char c=map[b];
    if(c=='\t' && alt){
        if(((tail+1)&63)!=head){keys[tail]=3;tail=(tail+1)&63;}
        return;
    }
    if(ctrl && (c=='c' || c=='v' || c=='x')){
        if(((tail+1)&63)!=head){keys[tail]=c=='c'?4:c=='v'?5:6;tail=(tail+1)&63;}
        return;
    }
    if(shift && c>='a' && c<='z') c-=32;
    if(((tail+1)&63)!=head){keys[tail]=c;tail=(tail+1)&63;}
}
int key(void){
    if(head==tail)return 0;
    int c=keys[head]; head=(head+1)&63;return c;
}


static void interrupt(void){
    u8 status=inb(0x64);
    if(!(status&1))return;
    u8 b=inb(0x60);
    if(!(status&32))keyboard(b);
    else if(!absolute)mouse(b);
}
// VMware-compatible absolute pointing device on the QEMU vmport.
typedef struct {u32 ax,bx,cx,dx;} Packet;
static Packet vm(u32 cmd,u32 arg){
    Packet p={0x564d5868,arg,cmd,0x5658};
    asm volatile("inl %%dx,%%eax":"+a"(p.ax),"+b"(p.bx),"+c"(p.cx),"+d"(p.dx)::"memory");
    return p;
}
static unsigned pointer(void){
    if(self){sw=self->width?self->width:WIDTH;sh=self->height?self->height:HEIGHT;}
    if(!absolute)return relative();
    for(int i=0;i<64;i++){
        unsigned n=vm(40,0).ax;
        if(n>=0xffff0000 || (n&65535)<4)break;
        Packet p=vm(39,4);
        x=(p.bx&65535)*sw/65536;
        y=(p.cx&65535)*sh/65536;
        buttons=((p.ax&32)?1:0)|((p.ax&16)?2:0);
        if((int)(p.ax&32)!=last){last=p.ax&32;break;}
    }
    return relative();
}
int DriverEntry(Input *d){
    self=d;
    command(0xad); command(0xa7);
    for(int i=0;i<32 && (inb(0x64)&1);i++)inb(0x60);
    command(0x60);data(0x47);command(0xae);command(0xa8);
    command(0xd4);data(0xf4);read_ps2();
    vm(41,0x45414552);
    if((vm(40,0).ax&65535)==1 && vm(39,1).ax==0x3442554a){
        vm(41,0x53424152);absolute=1;
    }
    d->absolute=absolute;d->irq=interrupt;d->pointer=pointer;d->key=key;
    return 1;
}
