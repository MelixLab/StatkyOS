#include "ui.h"
static u32 surface[NW*NH];
static char text[240];
void app(void){
    target(surface,NW,NH);
    unsigned n=0;
    for(;;){
        unsigned c;
        while((c=call(EVENT,0))){
            if(c==8 && n)n--;
            if((c==10 || (c>=32 && c<127)) && n<sizeof text-1)text[n++]=c;
            text[n]=0;
        }
        box(0,0,NW,NH,0,0xfffdf6);
        label(26,20,"快速便笺",INK,2);
        number(431,27,n," / 239",DIM,0);
        box(26,68,NW-52,1,0,0xeee8d8);
        int x=26,y=83;
        for(unsigned i=0;i<n;i++){
            if(x>NW-45 || text[i]==10){x=26;y+=25;}
            if(y>280)break;
            if(text[i]!=10){char s[]={text[i],0};x=label(x,y,s,INK,1);}
        }
        if(y<=280)box(x,y+3,2,20,0,0xd78b2d);
        label(26,320,"英文输入，内容仅保存在内存中",DIM,0);
        call(COMMIT,(u32)surface);call(WAIT,0);
    }
}
