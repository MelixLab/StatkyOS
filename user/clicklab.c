// Standalone window and input sample for the test volume.
#include "ui.h"
enum { W=480,H=284 };
static void center(int x,int y,const char *s,u32 color,int size){
    label(x-label_w(s,size)/2,y,s,color,size);
}
void app(void){
    u32 *screen=(void*)PKGSURF;
    target(screen,W,H);
    create_window("Click Lab",W,H,2);
    unsigned clicks=0;
    for(;;){
        unsigned e;
        while((e=call(EVENT,0))){
            if(!(e&CLICK))continue;
            int x=e&4095,y=(e>>12)&4095;
            if(hit(x,y,32,198,274,52))clicks++;
            if(hit(x,y,318,198,130,52))clicks=0;
        }
        const u32 accents[]={0x0067c0,0x007d77,0x6950bd,0xbc5624};
        u32 tone=accents[clicks%4];
        box(0,0,W,H,0,WHITE);
        label(32,20,"Statky",tone,2);
        label(336,26,"STX   /   INPUT",DIM,0);
        box(32,70,416,108,14,mix(WHITE,tone,20));
        label(52,87,"点击次数",DIM,1);
        number(52,111,clicks,"",tone,3);
        for(int i=0;i<8;i++)box(246+i*22,128-i*5,14,18+i*5,5,
            i<(int)(clicks%9)?tone:mix(WHITE,tone,55));
        box(32,198,274,52,10,tone);
        center(169,212,"点击测试",WHITE,1);
        box(318,198,130,52,10,0xeff2f6);
        center(383,212,"重置",INK,1);
        call(COMMIT,(u32)screen);
        call(WAIT,0);
    }
}
