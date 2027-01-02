/* Pure native GUI player: draws every widget with raw statky.slib primitives.
 * It deliberately does not call the system widget style renderer. */
#include "statky_api.h"
#define SK_BUNDLE_VADDR 0x04080000u

static int hit(SkWidget *w,int x,int y){
    return x>=w->x && y>=w->y && x<w->x+w->w && y<w->y+w->h;
}
static void raw_widget(SkWidget *w,int hot){
    int x=w->x,y=w->y,ww=w->w,hh=w->h;
    u32 ink=0x1f2933,line=0x64748b,bg=0xffffff,accent=0x1d4ed8;
    switch(w->type){
    case SK_W_LABEL:
        stk_text(x,y+4,w->text,ink,0);break;
    case SK_W_BUTTON:{
        stk_border(x,y,ww,hh,0,hot?0xe5e7eb:bg,line);
        {int fs=hh>=36?1:0;int ty=y+(hh-(fs?21:17))/2;int tw=stk_text_w(w->text,fs);
         stk_text(x+(ww-tw)/2,ty,w->text,ink,fs);break;}}
    case SK_W_INPUT:
        stk_border(x,y,ww,hh,0,bg,line);
        {int fs=hh>=36?1:0;stk_text(x+6,y+(hh-(fs?21:17))/2,w->text,ink,fs);break;}
    case SK_W_CHECK:{
        int by=y+(hh-16)/2;
        stk_border(x,by,16,16,0,(w->flags&SK_WF_CHECKED)?accent:bg,line);
        if(w->flags&SK_WF_CHECKED)stk_fill(x+4,by+4,8,8,0,bg);
        stk_text(x+24,y+(hh-12)/2,w->text,ink,0);break;}
    case SK_W_SLIDER:{
        int cy=y+hh/2;int span=w->maxv-w->minv;if(span<1)span=100;
        int v=w->value;if(v<w->minv)v=w->minv;if(v>w->maxv)v=w->maxv;
        int tw=ww<24?1:ww-24;
        stk_fill(x+10,cy-2,ww-20,4,0,0xcfd6df);
        stk_fill(x+10,cy-2,10+(tw*(v-w->minv))/span,4,0,accent);
        stk_border(x+10+(tw*(v-w->minv))/span,cy-8,12,16,0,bg,line);break;}
    case SK_W_PROGRESS:{
        stk_border(x,y,ww,hh,0,bg,line);
        int span=w->maxv-w->minv;if(span<1)span=100;
        int v=w->value;if(v<w->minv)v=w->minv;if(v>w->maxv)v=w->maxv;
        int iw=ww-4;if(iw<1)iw=1;
        stk_fill(x+2,y+2,(iw*(v-w->minv))/span,hh-4,0,accent);break;}
    case SK_W_LIST:{
        stk_border(x,y,ww,hh,0,bg,line);
        int ly=y+8;const char *s=w->text;
        while(*s && ly<y+hh-12){
            const char *e=s;while(*e && *e!='\n' && e-s<40)e++;
            char ln[42];int n=(int)(e-s);for(int i=0;i<n;i++)ln[i]=s[i];ln[n]=0;
            stk_text(x+8,ly,ln,ink,0);
            s=*e?e+1:e;ly+=18;
        }break;}
    case SK_W_GROUP:{
        stk_border(x,y+8,ww,hh-8,0,0xf8fafc,line);
        int tw=stk_text_w(w->text,0);
        stk_fill(x+10,y,tw+8,16,0,0xf8fafc);
        stk_text(x+14,y+2,w->text,ink,0);break;}
    default:
        stk_border(x,y,ww,hh,0,0xf1f5f9,line);break;
    }
}
static int raw_hit(SkDesign *d,int x,int y){
    for(int i=(int)d->count-1;i>=0;i--){
        SkWidget *w=&d->w[i];
        if(w->type==SK_W_PANEL || w->type==SK_W_GROUP)continue;
        if(hit(w,x,y))return i;
    }
    return -1;
}
static void bump_progress(SkDesign *d){
    for(unsigned i=0;i<d->count;i++){
        SkWidget *t=&d->w[i];
        if(t->type==SK_W_PROGRESS || t->type==SK_W_SLIDER){
            int span=t->maxv-t->minv;if(span<1)span=100;
            t->value+=span/10;if(t->value>t->maxv)t->value=t->minv;return;
        }
    }
}
void app(void){
    SkBundle *b=(SkBundle*)SK_BUNDLE_VADDR;
    if(!stk_api())for(;;)stk_wait(0);
    if(b->magic!=SK_BUNDLE_MAGIC || b->design.magic!=SK_DESIGN_MAGIC){
        stk_dialog("原生运行时","设计数据无效。",1);stk_exit();
    }
    SkDesign *d=&b->design;
    int w=(int)d->width,h=(int)d->height;
    if(w<180)w=180;if(h<64)h=64;
    unsigned app_ic=b->icon<=23u?b->icon:3u;
    if(stk_window(d->title[0]?d->title:"原生应用",w,h,app_ic)<0){
        stk_dialog("原生运行时","无法创建窗口。",1);stk_exit();
    }
    int prevDown=0,downIdx=-1,lastX=-1,lastY=-1,lastDown=-1,dirty=1;
    for(;;){
        int x=0,y=0,down=0;
        stk_pointer(&x,&y,&down);
        if(x!=lastX || y!=lastY || down!=lastDown){dirty=1;lastX=x;lastY=y;lastDown=down;}
        if(down && !prevDown)downIdx=raw_hit(d,x,y);
        if(!down && prevDown && downIdx>=0){
            int idx=raw_hit(d,x,y);
            if(idx==downIdx){
                SkWidget *sw=&d->w[idx];
                if(sw->type==SK_W_CHECK){sw->flags^=SK_WF_CHECKED;sw->value=(sw->flags&SK_WF_CHECKED)?1:0;}
                else if(sw->type==SK_W_SLIDER){
                    int span=sw->maxv-sw->minv;if(span<1)span=100;
                    int rel=x-sw->x-10,tw=sw->w-20;if(tw<1)tw=1;
                    if(rel<0)rel=0;if(rel>tw)rel=tw;
                    sw->value=sw->minv+span*rel/tw;
                }else if(sw->type==SK_W_BUTTON){
                    if(sw->action==SK_ACT_MESSAGE)stk_dialog(d->title[0]?d->title:"提示",sw->text[0]?sw->text:"按钮事件已触发",0);
                    else if(sw->action==SK_ACT_INCREMENT)bump_progress(d);
                    else if(sw->action==SK_ACT_TOGGLE){sw->flags^=SK_WF_CHECKED;sw->value=sw->value?0:1;}
                    else if(sw->action==SK_ACT_CLOSE){stk_exit();}
                }
                dirty=1;
            }
            downIdx=-1;
        }
        prevDown=down;
        if(dirty){
            stk_fill(0,0,w,h,0,d->bg?d->bg:0xffffff);
            int hot=down?raw_hit(d,x,y):-1;
            for(unsigned i=0;i<d->count;i++)raw_widget(&d->w[i],(int)i==hot);
            stk_commit();dirty=0;
        }
        stk_wait(2);
    }
}
