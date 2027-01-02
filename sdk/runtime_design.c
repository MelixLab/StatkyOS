/* Statky Design GUI player: renders the design model with the system's
 * Statky Design widget renderer (statky.slib), so buttons, inputs, check
 * boxes, sliders and progress bars follow the native OS control style. */
#include "statky_api.h"
#define SK_BUNDLE_VADDR 0x04080000u

static int dhit(SkDesign *d,int x,int y){
    for(int i=(int)d->count-1;i>=0;i--){
        SkWidget *w=&d->w[i];
        if(w->type==SK_W_PANEL || w->type==SK_W_GROUP)continue;
        if(x>=w->x && y>=w->y && x<w->x+w->w && y<w->y+w->h)return i;
    }
    return -1;
}
static void dbump(SkDesign *d){
    for(unsigned i=0;i<d->count;i++){
        SkWidget *t=&d->w[i];
        if(t->type==SK_W_PROGRESS || t->type==SK_W_SLIDER){
            int span=t->maxv-t->minv;if(span<1)span=100;
            t->value+=span/10;if(t->value>t->maxv)t->value=t->minv;return;
        }
    }
}
static void dset_slider(SkWidget *w,int x){
    int span=w->maxv-w->minv;if(span<1)span=100;
    int rel=x-w->x-6,tw=w->w-12;if(tw<1)tw=1;
    if(rel<0)rel=0;if(rel>tw)rel=tw;
    w->value=w->minv+span*rel/tw;
}
void app(void){
    SkBundle *b=(SkBundle*)SK_BUNDLE_VADDR;
    if(!stk_api())for(;;)stk_wait(0);
    if(b->magic!=SK_BUNDLE_MAGIC || b->design.magic!=SK_DESIGN_MAGIC){
        stk_dialog("Statky Design","设计数据无效。",1);stk_exit();
    }
    SkDesign *d=&b->design;
    int w=(int)d->width,h=(int)d->height;
    if(w<180)w=180;if(h<64)h=64;
    unsigned app_ic=b->icon<=23u?b->icon:3u;
    if(stk_window(d->title[0]?d->title:"Statky Design 应用",w,h,app_ic)<0){
        stk_dialog("Statky Design","无法创建窗口。",1);stk_exit();
    }
    int prevDown=0,downIdx=-1,activeIdx=-1,hotIdx=-1,dirty=1;
    for(;;){
        int x=0,y=0,down=0;
        stk_pointer(&x,&y,&down);
        int hot=dhit(d,x,y);
        if(hot!=hotIdx){hotIdx=hot;dirty=1;}
        if(down && !prevDown){
            downIdx=hot;
            if(hot>=0){
                SkWidget *sw=&d->w[hot];
                if(sw->type==SK_W_INPUT)activeIdx=hot;
                else activeIdx=-1;
                if(sw->type==SK_W_SLIDER){dset_slider(sw,x);dirty=1;}
                activeIdx=sw->type==SK_W_INPUT?hot:activeIdx;
            }else activeIdx=-1;
            dirty=1;
        }
        if(down && prevDown && downIdx>=0){
            SkWidget *sw=&d->w[downIdx];
            if(sw->type==SK_W_SLIDER){dset_slider(sw,x);dirty=1;}
        }
        if(!down && prevDown && downIdx>=0){
            int idx=dhit(d,x,y);
            if(idx==downIdx){
                SkWidget *sw=&d->w[idx];
                if(sw->type==SK_W_CHECK){sw->flags^=SK_WF_CHECKED;sw->value=(sw->flags&SK_WF_CHECKED)?1:0;}
                else if(sw->type==SK_W_BUTTON){
                    if(sw->action==SK_ACT_MESSAGE)stk_dialog(d->title[0]?d->title:"提示",sw->text[0]?sw->text:"按钮事件已触发",0);
                    else if(sw->action==SK_ACT_INCREMENT)dbump(d);
                    else if(sw->action==SK_ACT_TOGGLE){sw->flags^=SK_WF_CHECKED;sw->value=sw->value?0:1;}
                    else if(sw->action==SK_ACT_CLOSE)stk_exit();
                }
                dirty=1;
            }
            downIdx=-1;
        }
        prevDown=down;
        if(dirty){
            stk_fill(0,0,w,h,0,d->bg?d->bg:0xf4f7fb);
            for(unsigned i=0;i<d->count;i++)
                stk_draw_widget(&d->w[i],d->w[i].x,d->w[i].y,d->w[i].w,d->w[i].h,(int)i==hotIdx,(int)i==activeIdx);
            stk_commit();dirty=0;
        }
        stk_wait(2);
    }
}
