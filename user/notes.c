#include "ui.h"
static u32 surface[WIN_MAX_PIXELS];
static char text[240];
void app(void){
    int AW=NW,AH=NH;
    static CursorZone cz[2];
    for(;;){
        int changed=client_sync(&AW,&AH);
        target(surface,AW,AH);
        if(changed || !cz[0].w){
            cz[0].x=0;cz[0].y=62;cz[0].w=AW;cz[0].h=AH-110;cz[0].role=CF_TEXT;
            cz[1].x=26;cz[1].y=AH-50;cz[1].w=AW-52;cz[1].h=30;cz[1].role=CF_HELP;
            cursor_map(cz,2,0);
        }
        unsigned n=0;
        while(n<sizeof text-1 && text[n])n++;
        unsigned c;
        while((c=call(EVENT,0))){
            if(c&RESIZED){client_sync(&AW,&AH);target(surface,AW,AH);continue;}
            if(c==8 || c==127){
                if(n){do{n--;}while(n>0 && (((u8)text[n]&0xC0)==0x80));}
            }else if(((c>=32 && c<127) || (c>=0x80 && c<0x100)) && n<sizeof text-2){
                text[n++]=(char)c;
            }
            text[n]=0;
        }
        box(0,0,AW,AH,0,0xfffdf6);
        label(26,20,"快速便笺",INK,2);
        unsigned chars=0;
        for(unsigned i=0;i<n;i++)if(((u8)text[i]&0xC0)!=0x80)chars++;
        number(AW-93,27,chars," / 239",DIM,0);
        box(26,68,AW-52,1,0,0xeee8d8);
        int x=26,y=83,bottom=AH-82;
        for(unsigned i=0;i<n;i++){
            if(text[i]==10){x=26;y+=25;continue;}
            if(x>AW-45){x=26;y+=25;}
            if(y>bottom)break;
            int l=1;u8 b=(u8)text[i];
            if((b&0xE0)==0xC0)l=2;else if((b&0xF0)==0xE0)l=3;else if((b&0xF8)==0xF0)l=4;
            if(i+(unsigned)l>n)l=1;
            char s[5];int k=0;for(;k<l;k++)s[k]=text[i+k];s[k]=0;
            x=label(x,y,s,INK,1);
            i+=(unsigned)l-1;
        }
        if(y<=bottom)box(x,y+3,2,20,0,0xd78b2d);
        label(26,AH-42,"支持中英文输入，内容仅保存在内存中",DIM,0);
        call(COMMIT,(u32)surface);call(WAIT,0);
    }
}
