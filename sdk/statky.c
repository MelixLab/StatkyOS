/* statky.slib — the single shared Statky system library. */
#include "../abi.h"
#define STATKY_TYPES
#define STATKY_EVENTS
#define STATKY_LIB_BUILD
#include "statky_api.h"
#include "../user/ui.h"
#include "../user/statdesign.h"

static int sl_len(const char *s){int n=0;while(s && s[n])n++;return n;}
static void sl_copy(char *d,const char *s,int max){
    int i=0;if(!d||max<1)return;
    if(s)for(;s[i] && i<max-1;i++)d[i]=s[i];
    d[i]=0;
}
static void sl_append(char *d,int *n,const char *s,int max){
    if(!s)return;
    for(int i=0;s[i] && *n<max-1;i++)d[(*n)++]=s[i];
    d[*n]=0;
}
static int sl_eq(const char *a,const char *b){
    while(*a && *b && *a==*b){a++;b++;}
    return *a==*b;
}

/* ---- window / raw syscall bridge -------------------------------------- */
static int sdk_window(const char *title,int w,int h,u32 icon){
    WindowSpec spec={0};
    if(w<64 || h<64)return -1;
    spec.w=(unsigned)w;spec.h=(unsigned)h;spec.icon=icon;
    sl_copy(spec.title,title,sizeof spec.title-1);
    int r=(int)call(CREATEWINDOW,(u32)&spec);
    if(r>=0)target((u32*)PKGSURF,w,h);
    return r;
}
static void sdk_commit(void){call(COMMIT,(u32)PKGSURF);}
static void sdk_exit_app(void){call(EXIT,0);}
static unsigned sdk_event_pop(void){return call(EVENT,0);}
static void sdk_wait(unsigned ticks){call(WAIT,ticks);}
static u32 sdk_syscall(unsigned op,u32 arg){return call(op,arg);}
static u32 sdk_ticks(void){return call(TIME,0);}
static int sdk_pointer(int *x,int *y,int *down){
    unsigned m=call(POINTER,0);
    if(x)*x=(int)(m&4095);
    if(y)*y=(int)((m>>12)&4095);
    if(down)*down=(int)((m>>24)&1);
    return (m&0x1000000u)?1:0;
}
static int sdk_dialog(const char *title,const char *text,unsigned kind){
    MessageBox m={0};
    m.kind=kind;
    sl_copy(m.title,title,sizeof m.title-1);
    sl_copy(m.text,text,sizeof m.text-1);
    return (int)call(DIALOG,(u32)&m);
}
static int sdk_print(const char *s){
    return s ? (int)call(CONSOLE_WRITE,(u32)s) : 0;
}
static int sdk_println(const char *s){
    char buf[512];int n=0;
    sl_copy(buf,s,sizeof buf-2);while(buf[n])n++;
    if(n<(int)sizeof buf-1){buf[n++]='\n';buf[n]=0;}
    return sdk_print(buf);
}

/* ---- drawing primitives ------------------------------------------------ */
static void sdk_fill(int x,int y,int w,int h,int r,u32 c){box(x,y,w,h,r,c);}
static void sdk_border(int x,int y,int w,int h,int r,u32 f,u32 b){ui_border_rect(x,y,w,h,r,f,b);}
static void sdk_glass(int x,int y,int w,int h,int r,u32 b){sk_glass_panel(x,y,w,h,r,236,b);}
static int sdk_text(int x,int y,const char *s,u32 c,int z){return label(x,y,s?s:"",c,z);}
static int sdk_text_w(const char *s,int z){return label_w(s?s:"",z);}
static void sdk_button_ui(int x,int y,int w,int h,const char *s,int z,int p,int hv,int dis){
    ui_button(x,y,w,h,s?s:"",z,p,hv,dis);
}
static void sdk_input_ui(int x,int y,int w,int h,const char *s,int f,const char *ph){
    ui_input(x,y,w,h,s?s:"",f,ph?ph:"");
}
static void sdk_icon_draw(int x,int y,int id,int size,u32 c){
    if(id>=0 && id<24){icon(x,y,id,size);(void)c;}
    else lib_icon(x,y,id,size,c);
}
static u32 sdk_mixc(u32 a,u32 b,unsigned t){return mix(a,b,t);}

/* ---- widgets ----------------------------------------------------------- */
static int sk_hit(int x,int y,int a,int b,int w,int h){
    return x>=a && y>=b && x<a+w && y<b+h;
}
static int sk_seg_d2(int px,int py,int ax,int ay,int bx,int by){
    int dx=bx-ax,dy=by-ay,l=dx*dx+dy*dy;
    int t=l?((px-ax)*dx+(py-ay)*dy)*256/l:0;
    if(t<0)t=0;if(t>256)t=256;
    int qx=ax+(dx*t>>8)-px,qy=ay+(dy*t>>8)-py;
    return qx*qx+qy*qy;
}
/* Antialiased vector checkmark (4x4 subpixel coverage) drawn as a thick
 * two-segment polyline. The previous version stamped a handful of 3px boxes,
 * which read as blocky dots instead of a check. */
static void sk_check_stroke(int ox,int oy,int bs,u32 col){
    int w8=bs*8;
    int ax=w8*25/100,ay=w8*52/100;
    int bx=w8*43/100,by=w8*72/100;
    int cx=w8*76/100,cy=w8*30/100;
    int r8=bs*48/100,r2=r8*r8;
    int i0=bs*18/100,i1=bs*84/100,j0=bs*22/100,j1=bs*80/100;
    for(int j=j0;j<=j1;j++)for(int i=i0;i<=i1;i++){
        int hit=0;
        for(int sy=0;sy<4;sy++)for(int sx=0;sx<4;sx++){
            int px=i*8+sx*2+1,py=j*8+sy*2+1;
            if(sk_seg_d2(px,py,ax,ay,bx,by)<=r2 || sk_seg_d2(px,py,bx,by,cx,cy)<=r2)hit++;
        }
        if(hit)blend(ox+i,oy+j,col,hit*16);
    }
}
void sk_draw_widget_impl(const SkWidget *w,int x,int y,int ww,int hh,int hot,int active){
    if(!w)return;
    if(ww<4 || hh<4)return;
    u32 accent=w->color?w->color:BLUE;
    switch(w->type){
    case SK_W_LABEL:
        label(x,y+((hh>22)?(hh-18)/2:0),w->text,INK,0);
        break;
    case SK_W_BUTTON:
        ui_button(x,y,ww,hh,w->text,1,(w->flags&SK_WF_PRIMARY)?1:0,hot,0);
        break;
    case SK_W_INPUT:
        ui_input(x,y,ww,hh,w->text,active,"请输入文本");
        break;
    case SK_W_CHECK:{
        int bs=hh<22?hh:22;int by=y+(hh-bs)/2;
        int on=(w->flags&SK_WF_CHECKED)||w->value;
        ui_border_rect(x,by,bs,bs,5,on?accent:WHITE,on?accent:UI_FIELD);
        if(on)sk_check_stroke(x,by,bs,WHITE);
        label(x+bs+10,y+(hh-18)/2,w->text,INK,0);
        break;
    }
    case SK_W_SLIDER:{
        int cy=y+hh/2;
        box(x,cy-3,ww,6,3,0xdfe5ee);
        int span=w->maxv-w->minv;if(span<1)span=1;
        int v=w->value;if(v<w->minv)v=w->minv;if(v>w->maxv)v=w->maxv;
        int fw=(ww-12)*(v-w->minv)/span;
        if(fw>0)box(x,cy-3,fw+6,6,3,accent);
        box(x+fw,cy-8,16,16,8,active?accent:WHITE);
        box(x+fw+3,cy-5,10,10,5,accent);
        break;
    }
    case SK_W_PROGRESS:{
        int v=w->value;int span=w->maxv-w->minv;if(span<1)span=100;
        if(v<w->minv)v=w->minv;if(v>w->maxv)v=w->maxv;
        box(x,y,ww,hh,hh/2,0xdfe5ee);
        int fw=ww*(v-w->minv)/span;
        if(fw>hh/2)box(x,y,fw,hh,hh/2,accent);
        char pc[8]="0%";int p=(v-w->minv)*100/span;int k=0;
        if(p>=100){pc[k++]='1';pc[k++]='0';pc[k++]='0';}
        else{pc[k++]=(char)('0'+p/10);pc[k++]=(char)('0'+p%10);}
        pc[k++]='%';pc[k]=0;
        label(x+(ww-label_w(pc,0))/2,y+(hh-18)/2,pc,v>(w->minv+span/2)?WHITE:INK,0);
        break;
    }
    case SK_W_LIST:{
        ui_border_rect(x,y,ww,hh,10,WHITE,UI_FIELD);
        if(hh>28)box(x+1,y+1,ww-2,28,9,0xeaf3fd);
        int row=0,off=0;
        char line[SK_TEXT_MAX];int ln=0;
        for(int i=0;w->text[i] && row<8;i++){
            if(w->text[i]=='\n' || ln>=SK_TEXT_MAX-1){
                line[ln]=0;
                label(x+12,y+7+off*24,line,row?INK:accent,0);
                ln=0;row++;off++;if(hh<=row*24)break;continue;
            }
            line[ln++]=w->text[i];
        }
        if(ln && row*24<hh-20){line[ln]=0;label(x+12,y+7+off*24,line,row?INK:accent,0);}
        break;
    }
    case SK_W_GROUP:
        ui_border_rect(x,y,ww,hh,12,0xf7f9fc,UI_BORDER);
        if(w->text[0])label(x+14,y+10,w->text,accent,0);
        break;
    case SK_W_PANEL:
    default:
        ui_border_rect(x,y,ww,hh,12,w->color?w->color:0xf4f7fb,UI_BORDER);
        break;
    }
}
static void sdk_draw_widget(const SkWidget *w,int x,int y,int ww,int hh,int hot,int active){
    sk_draw_widget_impl(w,x,y,ww,hh,hot,active);
}
static int sdk_hit_widget(SkDesign *d,int x,int y){
    if(!d)return -1;
    for(int i=(int)d->count-1;i>=0;i--){
        SkWidget *w=&d->w[i];
        if(w->type==SK_W_PANEL || w->type==SK_W_GROUP)continue;
        if(sk_hit(x,y,w->x,w->y,w->w,w->h))return i;
    }
    for(int i=(int)d->count-1;i>=0;i--){
        SkWidget *w=&d->w[i];
        if(sk_hit(x,y,w->x,w->y,w->w,w->h))return i;
    }
    return -1;
}
static int sdk_add_widget(SkDesign *d,u32 type,int x,int y,const char *text){
    if(!d || type>=SK_W_TYPES || d->count>=SK_MAX_WIDGETS)return -1;
    int idx=(int)d->count++;
    SkWidget *w=&d->w[idx];
    u8 *b=(u8*)w;for(unsigned i=0;i<sizeof *w;i++)b[i]=0;
    u32 maxid=0;for(unsigned i=0;i<d->count-1;i++)if(d->w[i].id>maxid)maxid=d->w[i].id;
    w->id=maxid+1;w->type=type;w->minv=0;w->maxv=100;w->value=0;
    const char *def="控件";int ww=120,hh=40;
    switch(type){
    case SK_W_LABEL:def=text?text:"标签";ww=100;hh=28;break;
    case SK_W_BUTTON:def=text?text:"按钮";ww=120;hh=40;w->action=SK_ACT_MESSAGE;break;
    case SK_W_INPUT:def=text?text:"输入文本";ww=170;hh=40;break;
    case SK_W_CHECK:def=text?text:"复选框";ww=150;hh=30;break;
    case SK_W_SLIDER:def=text?text:"";ww=190;hh=32;w->value=50;break;
    case SK_W_PROGRESS:def=text?text:"";ww=190;hh=24;w->value=35;break;
    case SK_W_LIST:def=text?text:"列表项一\n列表项二\n列表项三";ww=190;hh=110;break;
    case SK_W_GROUP:def=text?text:"分组";ww=230;hh=130;break;
    case SK_W_PANEL:def=text?text:"";ww=220;hh=120;break;
    default:break;
    }
    sl_copy(w->text,def,SK_TEXT_MAX);
    w->w=ww;w->h=hh;
    if(x<0)x=0;if(y<0)y=0;
    if(x+ww>(int)d->width)x=(int)d->width-ww;if(y+hh>(int)d->height)y=(int)d->height-hh;
    if(x<0)x=0;if(y<0)y=0;
    w->x=x;w->y=y;
    d->selected=(u32)idx;
    return idx;
}
static void sdk_delete_widget(SkDesign *d,int index){
    if(!d || index<0 || (u32)index>=d->count)return;
    for(unsigned i=(unsigned)index;i+1<d->count;i++)d->w[i]=d->w[i+1];
    d->count--;
    if(d->selected>(u32)index)d->selected--;
    if(d->selected>=d->count && d->count)d->selected=d->count-1;
    if(!d->count)d->selected=0;
}

/* ---- filesystem helpers (real volumes, signed apps with FILES) --------- */
static FsReq g_fs;
static int fs_lookup_vol(const char *path,u32 *vol,u32 *ino,u8 *typ,u32 *sz){
    if(!path || path[0]!='/')return -1;
    u32 v=0;const char *p=path+1;
    if(p[0]=='h'&&p[1]=='o'&&p[2]=='m'&&p[3]=='e' && (p[4]=='/'||p[4]==0)){
        v=1;p+=4;while(*p=='/')p++;
    }else while(*p=='/')p++;
    u32 cur=0;u8 t=FS_DIR;u32 s=0;
    if(!*p){if(vol)*vol=v;if(ino)*ino=0;if(typ)*typ=FS_DIR;if(sz)*sz=0;return 0;}
    while(*p){
        char part[28];int n=0;
        while(*p && *p!='/' && n<27)part[n++]=*p++;
        part[n]=0;while(*p=='/')p++;
        if(!n)continue;
        g_fs.vol=v;g_fs.parent=cur;g_fs.count=0;g_fs.result=0;
        if(call(FSTABLE,(u32)&g_fs) || g_fs.result<0)return -1;
        int found=-1;
        for(unsigned i=0;i<g_fs.count;i++){
            const char *nm=g_fs.entries[i].name;int k=0;
            while(nm[k] && k<n && nm[k]==part[k])k++;
            if(k==n && !nm[k]){found=(int)i;break;}
        }
        if(found<0)return -1;
        FsEntry *e=&g_fs.entries[found];
        cur=e->inode;t=e->type;s=e->size;
        if(*p && t!=FS_DIR)return -1;
    }
    if(vol)*vol=v;if(ino)*ino=cur;if(typ)*typ=t;if(sz)*sz=s;
    return 0;
}
static int sdk_fs_exists(const char *path){
    u32 v,i,s;u8 t;
    return fs_lookup_vol(path,&v,&i,&t,&s)==0;
}
static int sdk_fs_read(const char *path,void *buf,u32 max,u32 *out_len){
    u32 v=0,ino=0,sz=0;u8 typ=0;
    if(fs_lookup_vol(path,&v,&ino,&typ,&sz)<0 || typ!=FS_FILE)return -1;
    if(sz>max)sz=max;
    u8 *dst=(u8*)buf;u32 done=0;
    while(done<sz){
        u32 chunk=sz-done;if(chunk>4096)chunk=4096;
        g_fs.vol=v;g_fs.inode=ino;g_fs.offset=done;g_fs.size=chunk;g_fs.result=0;
        if(call(FSREAD,(u32)&g_fs) || g_fs.result<0)return -1;
        u32 got=(u32)g_fs.result;if(got>chunk)got=chunk;if(!got)break;
        for(u32 i=0;i<got;i++)dst[done+i]=g_fs.data[i];
        done+=got;if(got<chunk)break;
    }
    if(out_len)*out_len=done;
    return 0;
}
static int sdk_fs_write(const char *path,const void *data,u32 len){
    u32 v=0,ino=0,sz=0;u8 typ=0;
    if(!path || path[0]!='/')return -1;
    int exists=fs_lookup_vol(path,&v,&ino,&typ,&sz)==0;
    if(exists && typ==FS_FILE){
        g_fs.vol=v;g_fs.inode=ino;g_fs.result=0;
        if(call(FSDELETE,(u32)&g_fs) || g_fs.result<0)return -2;
    }else if(exists && typ==FS_DIR)return -3;
    // Resolve/create parent directory.
    char parent[80];int slash=-1;
    for(int i=0;path[i];i++)if(path[i]=='/')slash=i;
    if(slash<=0)return -4;
    for(int i=0;i<slash && i<79;i++)parent[i]=path[i];
    parent[slash]=0;
    u32 pvol=0,pino=0,psz=0;u8 ptyp=0;
    if(fs_lookup_vol(parent,&pvol,&pino,&ptyp,&psz)<0 || ptyp!=FS_DIR)return -5;
    g_fs.vol=pvol;g_fs.parent=pino;g_fs.type=FS_FILE;g_fs.result=0;
    sl_copy(g_fs.name,path+slash+1,28);
    if(call(FSMKDIR,(u32)&g_fs) || g_fs.result<0)return -6;
    if(fs_lookup_vol(path,&v,&ino,&typ,&sz)<0 || typ!=FS_FILE)return -7;
    const u8 *src=(const u8*)data;u32 off=0;
    while(off<len){
        u32 chunk=len-off;if(chunk>4096)chunk=4096;
        g_fs.vol=v;g_fs.inode=ino;g_fs.offset=off;g_fs.size=chunk;g_fs.result=0;
        for(u32 i=0;i<chunk;i++)g_fs.data[i]=(char)src[off+i];
        if(call(FSWRITE,(u32)&g_fs) || g_fs.result<0)return -8;
        off+=chunk;
    }
    return 0;
}
static int sdk_spawn(const char *path,const char *args){
    (void)args;
    u32 v=0,ino=0,sz=0;u8 typ=0;
    if(fs_lookup_vol(path,&v,&ino,&typ,&sz)<0 || typ!=FS_FILE)return -1;
    SpawnReq r={v,ino};
    return (int)call(SPAWN,(u32)&r);
}

/* ---- runtime design runner --------------------------------------------- */
static void bump_value(SkDesign *d,int idx){
    if(!d)return;
    for(unsigned pass=0;pass<2;pass++){
        for(unsigned i=0;i<d->count;i++){
            SkWidget *w=&d->w[i];
            if(pass==0 && !(w->type==SK_W_PROGRESS || w->type==SK_W_SLIDER))continue;
            if(pass==1 && (int)i!=idx)continue;
            int span=w->maxv-w->minv;if(span<1)span=100;
            int step=span/10;if(step<1)step=1;
            if(w->type==SK_W_CHECK){w->flags^=SK_WF_CHECKED;w->value=w->value?0:1;return;}
            w->value+=step;if(w->value>w->maxv)w->value=w->minv;
            return;
        }
    }
}
static void run_action(SkDesign *d,int idx,SkEventCb cb,void *user){
    if(!d || idx<0 || (u32)idx>=d->count)return;
    SkWidget *w=&d->w[idx];
    u32 act=w->action;
    if(w->type==SK_W_CHECK){
        w->flags^=SK_WF_CHECKED;w->value=(w->flags&SK_WF_CHECKED)?1:0;
        if(cb)cb(d,w->id,SK_EV_CHANGE,user);
    }
    if(cb)cb(d,w->id,SK_EV_CLICK,user);
    if(act==SK_ACT_MESSAGE) sdk_dialog(d->title,w->text,0);
    else if(act==SK_ACT_INCREMENT) bump_value(d,idx);
    else if(act==SK_ACT_TOGGLE){
        if(w->type!=SK_W_CHECK){w->flags^=SK_WF_CHECKED;w->value=w->value?0:1;}
    }else if(act==SK_ACT_CLOSE){
        sdk_exit_app();
        d->selected=0xffffffffu;
    }
}
static int sdk_run(SkDesign *d,SkEventCb cb,void *user){
    if(!d || d->magic!=SK_DESIGN_MAGIC)return -1;
    int w=(int)d->width,h=(int)d->height;
    if(w<64 || h<64 || w>1024 || h>600)return -2;
    if(sdk_window(d->title,w,h,3)<0)return -3;
    u32 *surface=(u32*)PKGSURF;
    target(surface,w,h);
    int focus=-1;
    for(;;){
        if(d->selected==0xfffffffdu)return 0;
        unsigned e;
        while((e=sdk_event_pop())){
            if(e&RESIZED)continue;
            if(e&WHEEL)continue;
            if(e&CLICK){
                int x=(int)(e&4095),y=(int)((e>>12)&4095);
                int idx=sdk_hit_widget(d,x,y);
                if(idx<0){focus=-1;continue;}
                SkWidget *cw=&d->w[idx];
                if(cw->type==SK_W_INPUT){focus=idx;if(cb)cb(d,cw->id,SK_EV_CLICK,user);continue;}
                if(cw->type==SK_W_SLIDER){
                    int span=cw->maxv-cw->minv;if(span<1)span=100;
                    int rel=x-cw->x-6;int tw=cw->w-12;if(tw<1)tw=1;
                    if(rel<0)rel=0;if(rel>tw)rel=tw;
                    cw->value=cw->minv+span*rel/tw;
                    if(cb)cb(d,cw->id,SK_EV_CHANGE,user);
                    if(cb)cb(d,cw->id,SK_EV_CLICK,user);
                    continue;
                }
                focus=-1;
                run_action(d,idx,cb,user);
                continue;
            }
            if(e<256){
                if(focus>=0 && (u32)focus<d->count){
                    SkWidget *fw=&d->w[focus];
                    int n=sl_len(fw->text);
                    if(e==8||e==127){if(n>0){n--;fw->text[n]=0;}}
                    else if(e==10||e==13){focus=-1;}
                    else if(e>=32 && e<256 && n<SK_TEXT_MAX-1){
                        fw->text[n++]=(char)e;fw->text[n]=0;
                    }
                    if(cb)cb(d,fw->id,SK_EV_KEY,user);
                }
            }
        }
        int hx=-1,hy=-1,hover=-1;
        {unsigned m=call(POINTER,0);hx=(int)(m&4095);hy=(int)((m>>12)&4095);}
        hover=sdk_hit_widget(d,hx,hy);
        box(0,0,w,h,0,d->bg?d->bg:0xf7f9fc);
        for(unsigned i=0;i<d->count;i++){
            SkWidget *cw=&d->w[i];
            int hot=(int)i==hover;
            sdk_draw_widget(cw,cw->x,cw->y,cw->w,cw->h,hot,(int)i==focus);
        }
        sdk_commit();
        sdk_wait(0);
    }
}

/* ---- exported API table ------------------------------------------------ */
static const SkApi sk_api __attribute__((section(".skapi"),used))={
    SK_API_MAGIC,1,(u32)sizeof(SkApi),
    sdk_run,
    sdk_window,
    sdk_commit,
    sdk_exit_app,
    sdk_event_pop,
    sdk_wait,
    sdk_pointer,
    sdk_fill,
    sdk_border,
    sdk_glass,
    sdk_text,
    sdk_text_w,
    sdk_button_ui,
    sdk_input_ui,
    sdk_icon_draw,
    sdk_mixc,
    sdk_draw_widget,
    sdk_hit_widget,
    sdk_add_widget,
    sdk_delete_widget,
    sdk_syscall,
    sdk_dialog,
    sdk_print,
    sdk_println,
    sdk_ticks,
    sdk_fs_read,
    sdk_fs_write,
    sdk_fs_exists,
    sdk_spawn
};
void _start(void){}
