// Orbit: freestanding x86-64 Linux fbdev + evdev fractal explorer.
// No Statky headers, native syscalls, or compositor code.
typedef unsigned U;
typedef unsigned char Byte;
typedef long I;
enum { W=800,H=464,VIEW=552,INK=0x162343,MUTED=0x526281,BLUE=0x3457dc };
static U pixels[H][W];
static unsigned short field[H][VIEW];
static int julia,palette,level;
static double cx=-.55,cy;
static I call(I nr,I a,I b,I c){
    asm volatile("syscall":"+a"(nr):"D"(a),"S"(b),"d"(c):"rcx","r11","memory");
    return nr;
}
asm(".pushsection .rodata\n.balign 4\natlas:\n.incbin \"build/font.bin\"\n.popsection");
extern const Byte atlas[];
static U mix(U a,U b,int t){
    U m=0xff00ff;
    return ((((a&m)*(256-t)+(b&m)*t)>>8)&m) |
        ((((a&0xff00)*(256-t)+(b&0xff00)*t)>>8)&0xff00);
}
static void box(int x,int y,int w,int h,int r,U color){
    for(int j=0;j<h;j++)for(int i=0;i<w;i++){
        int dx=i<r?r-i:i>=w-r?i-w+r+1:0,dy=j<r?r-j:j>=h-r?j-h+r+1:0;
        if(dx*dx+dy*dy<=r*r)pixels[y+j][x+i]=color;
    }
}
// The disk image's packed Noto Sans atlas is embedded in the binary.
static void text(int x,int y,const char *s,int size,U color){
    const int sizes[]={14,16,22,30};
    U count=*(const U*)atlas;
    const Byte *base=atlas+4+2*count;
    for(int k=0;k<size;k++)base+=count*(1+(sizes[k]+4)*(sizes[k]+8)/2);
    int w=sizes[size]+4,h=sizes[size]+8;
    while(*s){
        const Byte *p=base+(*s++-32)*(1+w*h/2);
        for(int j=0;j<h;j++)for(int i=0;i<w;i++){
            int alpha=(p[1+(j*w+i)/2]>>(i%2?0:4))&15;
            if(alpha && (U)(y+j)<H && (U)(x+i)<W){
                U *q=&pixels[y+j][x+i];*q=mix(*q,color,alpha*17);
            }
        }
        x+=*p;
    }
}
static const U ramps[][6]={
    {0x101435,0x3048af,0x509aef,0x84f3eb,0xfff2bd,0x7950cb},
    {0x271634,0x903366,0xed5365,0xffaa52,0xffefb4,0xbc3c65},
    {0x071f32,0x086372,0x1aba98,0xacf5bc,0xfff896,0x13818a}
};
static U shade(int v,int p){
    int i=(v>>8)%6;
    return mix(ramps[p][i],ramps[p][(i+1)%6],v&255);
}
static double step(void){return (julia?3.45:3.05)/VIEW/(1<<level);}
static void compute(void){
    double d=step();
    for(int j=0;j<H;j++)for(int i=0;i<VIEW;i++){
        double x=cx+(i-VIEW/2)*d,y=cy+(j-H/2)*d;
        double a=julia?-.745:x,b=julia?.113:y;
        int n=0,max=80+level*8;
        double xx=x*x,yy=y*y;
        while(xx+yy<4 && n<max){
            y=2*x*y+b;x=xx-yy+a;xx=x*x;yy=y*y;n++;
        }
        field[j][i]=n==max?0:1+n*85+(int)(340/(xx+yy));
    }
}
static void reset(void){cx=julia?0:-.55;cy=0;level=0;}
static void render(void){
    for(int j=0;j<H;j++)for(int i=0;i<VIEW;i++){
        int v=field[j][i];pixels[j][i]=v?shade(v,palette):0x090f26;
    }
    box(VIEW,0,W-VIEW,H,0,0xf7f9fe);
    text(576,16,"Orbit",3,INK);
    text(576,61,"Linux  /  Fractal explorer",0,MUTED);
    box(576,99,200,1,0,0xdde3ef);
    text(576,115,"Fractal",1,INK);
    box(576,148,200,40,9,0xe6ebf7);
    box(julia?697:579,151,julia?76:112,34,7,0xffffff);
    text(594,157,"Mandelbrot",0,julia?MUTED:BLUE);
    text(719,157,"Julia",0,julia?BLUE:MUTED);
    text(576,208,"Palette",1,INK);
    for(int p=0;p<3;p++){
        int x=576+p*69;
        if(p==palette)box(x,241,62,35,8,BLUE);
        box(x+2,243,58,31,6,0xffffff);
        for(int i=0;i<50;i++)box(x+6+i,247,1,23,0,shade(i*21,p));
    }
    char num[10]={0};int n=1<<level,k=8;num[k--]='x';
    do{num[k--]='0'+n%10;n/=10;}while(n);
    text(576,299,"Zoom",1,INK);text(772-(8-k)*9,301,num+k+1,0,BLUE);
    box(576,336,95,39,8,0xe5ebf8);box(681,336,95,39,8,BLUE);
    text(591,344,"Zoom out",0,INK);text(708,344,"Reset",0,0xffffff);
    text(576,400,"Click the image to zoom in.",0,MUTED);
    text(576,424,"800 x 464   /   RGB 32-bit",0,MUTED);
}
static int click(int x,int y){
    if(x<VIEW && level<18){
        double d=step();cx+=(x-VIEW/2)*d;cy+=(y-H/2)*d;level++;
    }else if(x>=576 && x<776 && y>=148 && y<188){
        julia=x>=694;reset();
    }else if(x>=576 && x<776 && y>=241 && y<276 && (x-576)%69<62){
        palette=(x-576)/69;return 1;
    }else if(y>=336 && y<375 && x>=576 && x<671 && level)level--;
    else if(y>=336 && y<375 && x>=681 && x<776)reset();
    else return 0;
    compute();return 1;
}
int main(void){
    I fb=call(2,(I)"/dev/fb0",2,0),input=call(2,(I)"/dev/input/event0",0,0);
    U v[40],fix[20];
    if(fb<0 || input<0 || call(16,fb,0x4600,(I)v) || call(16,fb,0x4602,(I)fix)
       || v[0]!=W || v[1]!=H || v[6]!=32 || fix[12]!=W*4)return 1;
    compute();
    int x=0,y=0,dirty=1;
    for(;;){
        if(dirty){
            render();
            if(call(8,fb,0,0) || call(1,fb,(I)pixels,sizeof pixels)!=sizeof pixels)return 2;
            dirty=0;
        }
        struct {I sec,usec;unsigned short type,code;int value;} events[12];
        I len=call(0,input,(I)events,sizeof events);
        if(len<=0)return 3;
        for(int i=0;i<len/(I)sizeof(events[0]);i++){
            if(events[i].type==3 && events[i].code==0)x=events[i].value;
            if(events[i].type==3 && events[i].code==1)y=events[i].value;
            if(events[i].type==1 && events[i].code==272 && events[i].value==1)
                dirty|=click(x,y);
        }
    }
}
