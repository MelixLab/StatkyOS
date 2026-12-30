// An ordinary Linux XCB client. No framebuffer access or Statky calls.
typedef unsigned U;
typedef unsigned short H;
typedef unsigned char B;
typedef struct connection C;
typedef struct { U *data; int rem,index; } Screens;
extern C *xcb_connect(const char*,int*);
extern int xcb_connection_has_error(C*);
extern const void *xcb_get_setup(C*);
extern Screens xcb_setup_roots_iterator(const void*);
extern U xcb_generate_id(C*);
extern U xcb_create_window(C*,B,U,U,short,short,H,H,H,H,U,U,const U*);
extern U xcb_map_window(C*,U);
extern U xcb_change_window_attributes(C*,U,U,const U*);
extern U xcb_create_gc(C*,U,U,U,const U*);
extern U xcb_put_image(C*,B,U,U,H,H,short,short,B,B,U,const B*);
extern int xcb_flush(C*);
extern B *xcb_poll_for_event(C*);
extern void free(void*);
static U row[800];
static long call(long n,long a,long b,long c){
    asm volatile("syscall":"+a"(n):"D"(a),"S"(b),"d"(c):"rcx","r11","memory");
    return n;
}
int main(void){
    C *c=xcb_connect(0,0);
    if(!c || xcb_connection_has_error(c))return 10;
    Screens roots=xcb_setup_roots_iterator(xcb_get_setup(c));
    if(!roots.rem)return 11;
    U win=xcb_generate_id(c),gc=xcb_generate_id(c);
    U mask=4|(1u<<15)|(1u<<17); // ButtonPress, Exposure, StructureNotify
    xcb_create_window(c,24,win,roots.data[0],0,0,800,464,0,1,roots.data[8],0x800,&mask);
    xcb_create_gc(c,gc,win,0,0);
    xcb_map_window(c,win);
    // Wait for the server to map and expose the drawable before painting.
    if(xcb_flush(c)<=0)return 14;
    int mapped=0,exposed=0;
    for(int i=0;i<200 && !exposed;i++){
        B *ev=xcb_poll_for_event(c);
        if(!ev){
            long delay[2]={0,10000000};call(35,(long)delay,0,0);
            continue;
        }
        if((ev[0]&127)==19 && ((U*)ev)[2]==win)mapped=1;
        if((ev[0]&127)==12 && ((U*)ev)[1]==win && mapped &&
           ((unsigned short*)ev)[6]==800 && ((unsigned short*)ev)[7]==464)exposed=1;
        free(ev);
    }
    if(!exposed)return 15;
    // Chrome opens another connection to observe geometry. Its event
    // selection must leave the first connection's button subscription intact.
    C *observer=xcb_connect(0,0);
    if(!observer || xcb_connection_has_error(observer))return 16;
    U geometry=1u<<17;
    xcb_change_window_attributes(observer,win,0x800,&geometry);
    if(xcb_flush(observer)<=0)return 17;
    int night=0;
    for(;;){
        for(int y=0;y<464;y++){
            for(int x=0;x<800;x++){
                int dx=x-496,dy=y-180;
                U color=night?0x111632+(y/7)*256+y/4:0x39245a+(y*162/260)*65536+(y/4)*256+y/10;
                if(night && y<200 && (x*143+y*y*71+x*y*17)%953==3)color=0xedf7ff;
                if(y>260)color=night?0x103054:0x172642;
                if(dx*dx+dy*dy<94*94 && (y<185 || y%14>2))color=night?0xbfeaff:0xffdb82-(y/2)*256;
                if(y>260 && y%6<2 && dx*dx<((y*73)%13000))color=night?0x8ed4ff:0xff985f;
                int r=x<180?180-x:x-180;
                if(y>143+r/2 && y<290)color=0x342852;
                if(y>225+(x<80?80-x:x-80)/3)color=0x171935;
                if(y>195+(800-x)/2)color=0x10132b;
                row[x]=color;
            }
            xcb_put_image(c,2,win,gc,800,1,0,y,0,24,sizeof row,(const B*)row);
        }
        if(xcb_flush(c)<=0)return 12;
        for(;;){
            B *ev=xcb_poll_for_event(c);
            if(ev){
                int clicked=(ev[0]&127)==4;
                free(ev);
                if(clicked){night=!night;break;}
            }
            if(xcb_connection_has_error(c))return 13;
            long delay[2]={0,50000000};call(35,(long)delay,0,0);
        }
    }
}
