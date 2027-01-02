/* Statky Studio — Visual Studio style native SDK IDE.
 * Screens: start page -> new project template picker -> workspace (designer/code).
 * Templates: 0 Native app (raw statky.slib drawing, no system widget style)
 *            1 Console app (terminal only)
 *            2 Empty project (no window, no console)
 */
#include "statky_api.h"
#define SW 960
#define SH 540
#define MENU_H 26
#define TOOL_H 34
#define MAIN_Y 64
#define BOT_Y 420
#define BOT_H 96
#define STAT_Y 516
#define DOC_X 12
#define RP_W 296
#define RP_X (SW-12-RP_W)
#define DOC_W (RP_X-10-DOC_X)
#define EXP_H 158
#define PROP_Y (MAIN_Y+EXP_H+8)
#define PROP_H (BOT_Y-8-PROP_Y)
#define CONTENT_Y (MAIN_Y+24)
#define CONTENT_B (BOT_Y-8)
#define CW 380
#define CH 300
#define CX 250
#define CY 100
#define TOOL_X 18
#define TOOL_Y 118
#define TOOL_W 200
#define TOOL_COLS 4
#define TOOL_TYPES 9
#define TOOL_TILE 50
#define TOOL_GAP 6
#define TOOL_STEP 56
#define TOOL_VIS_ROWS 5
#define PROP_X (RP_X+12)
#define PROP_IN (RP_W-24)
#define PROP_B1_Y (PROP_Y+146)
#define PROP_BW 50
#define PROP_BG 4
#define MF_W 440
#define MF_H 356
#define MF_X ((SW-MF_W)/2)
#define MF_Y 88

enum { C_BG=0xf3f6fa, C_CARD=0xffffff, C_SOFT=0xeef3f9, C_LINE=0xd8e2ec,
       C_INK=0x1b2736, C_MUT=0x627083, C_BLUE=0x2563eb, C_BLUE_S=0xe8f0ff,
       C_GREEN=0x15805a, C_GREEN_S=0xe6f5ee };

static int screen=0;          /* 0 start, 1 new project, 2 workspace */
static int tplSel=0, projTpl=0, hasProject=0;
static char projName[24];
static SkDesign ds;
static int mode=0;            /* 0 designer/info, 1 code, 2 preview */
static int bottomTab=1;       /* 0 errors, 1 output */
static int editTarget=0;      /* 1 widget text, 2 project name */
static int menuOpen=0;
static u32 appIcon=3;         /* application icon configured in manifest */
static int appAdmin=0;        /* manifest: require administrator consent */
static int manifestOpen=0;
static u32 mfCancelIcon=3;
static int mfCancelAdmin=0;
static int dropOpen=0;        /* 1 build config, 2 target platform */
static int cfgSel=0, archSel=0;
static int busy=0, busyPhase=0;
static int expSrc=1, expBuild=1, built=0;
static int toolScroll=0;
static int dragType=-1, dragOffX=0, dragOffY=0, dragX=0, dragY=0, moved=0;
static int dragW=-1;
static int prevDown=0;
static int mx=-1,my=-1,md=0;
static char statusMsg[96];
static int statusErr=0;
static char logl[3][112];
static int errActive=0;
static char errMsg[96];

static const char *tplName[4]={"原生应用","Statky Design","控制台应用","空项目"};
static const char *tplDefault[4]={"NativeApp","DesignApp","ConsoleApp","EmptyApp"};
static const char *cfgName[2]={"Debug","Release"};
static const char *archName[2]={"x86","x64"};
static const char *tplRuntime[4]={"/System/SDK/SkRawRuntime.stx","/System/SDK/SkDesignRuntime.stx","/System/SDK/SkConsole.stx","/System/SDK/SkProcess.stx"};
static const unsigned mfIcons[11]={0,1,2,3,4,5,6,7,8,9,21};
static const char *tplDesc[4][2]={
    {"纯原生窗口应用","不使用系统控件样式"},
    {"使用 Statky Design","控件自动套用系统样式"},
    {"只在终端中输出文本","不创建 GUI 窗口"},
    {"不创建窗口与控制台","只保留程序入口"}
};
static const char *leftDesc[4][3]={
    {"纯原生窗口应用","不使用系统控件样式","statky.slib 原始绘制"},
    {"使用 Statky Design 控件","自动套用系统控件样式","可拖拽控件并实时预览"},
    {"只在终端中显示输出","不创建 GUI 窗口","适合命令行工具"},
    {"无窗口、无控制台","只保留程序入口","适合从零开始"}
};
static const char *tplTag[4][3]={
    {"C","statky.slib","无系统控件"},
    {"C","Statky Design","系统控件样式"},
    {"C","终端","无窗口"},
    {"C","无界面","空项目"}
};
static const char *tplUse[4][3]={
    {"使用 statky.slib 原始绘制 API","不套用任何系统控件样式","画布 380 × 300 · 可拖拽控件"},
    {"使用 Statky Design 原生控件样式","按钮、输入框等自动匹配系统","画布 380 × 300 · 可拖拽控件"},
    {"运行时只在终端输出文本","不创建窗口与控件","适合命令行工具与批处理"},
    {"只生成程序入口","不创建窗口与控制台","适合从零开始编写逻辑"}
};
static int is_gui_tpl(int t){return t==0 || t==1;}

static int slen(const char *s){int n=0;while(s && s[n])n++;return n;}
static void scopy(char *d,const char *s,int max){int i=0;if(max<1)return;while(s && s[i] && i<max-1){d[i]=s[i];i++;}d[i]=0;}
static int seq(const char *a,const char *b){int i=0;while(a[i] && a[i]==b[i])i++;return a[i]==b[i];}
static void sapp(char *d,int *p,const char *s,int max){int i=*p;while(s && *s && i<max-1)d[i++]=*s++;d[i]=0;*p=i;}
static void snum(char *d,int *p,unsigned v,int max){
    char b[12];int n=0;do{b[n++]=(char)('0'+v%10u);v/=10u;}while(v && n<11);
    while(n>0 && *p<max-1)d[(*p)++]=b[--n];d[*p]=0;
}
static void set_status(const char *s,int err){scopy(statusMsg,s,sizeof statusMsg);statusErr=err;}
static void set_logs(const char *a,const char *b,const char *c){
    scopy(logl[0],a,sizeof logl[0]);scopy(logl[1],b,sizeof logl[1]);scopy(logl[2],c,sizeof logl[2]);
}
static void make_out(char *out,int max){
    int n=0;out[0]=0;sapp(out,&n,"/home/",max);sapp(out,&n,projName[0]?projName:"App",max);sapp(out,&n,".stx",max);
}
static int inr(int x,int y,int xx,int yy,int w,int h){return x>=xx && y>=yy && x<xx+w && y<yy+h;}

static void design_blank(void){
    unsigned char *b=(unsigned char*)&ds;for(unsigned i=0;i<sizeof ds;i++)b[i]=0;
    ds.magic=SK_DESIGN_MAGIC;ds.version=1;ds.width=CW;ds.height=CH;ds.bg=0xffffff;
    ds.count=0;ds.selected=0xffffffffu;
    scopy(ds.title,projName,sizeof ds.title);
}
static void sync_title(void){scopy(ds.title,projName,sizeof ds.title);}
static void create_project(int tpl){
    projTpl=tpl;
    scopy(projName,tplDefault[tpl],sizeof projName);
    hasProject=1;screen=2;mode=(is_gui_tpl(tpl)?0:1);editTarget=0;menuOpen=0;
    bottomTab=1;errActive=0;busy=0;expSrc=1;expBuild=1;built=0;
    appIcon=3;appAdmin=0;manifestOpen=0;
    design_blank();
    if(tpl==1){
        /* Statky Design starter layout: native system-styled controls. */
        int i=stk_add_widget(&ds,SK_W_LABEL,28,22,"Statky Design");if(i>=0){ds.w[i].w=300;ds.w[i].h=34;}
        i=stk_add_widget(&ds,SK_W_INPUT,28,74,"请输入内容");if(i>=0)ds.w[i].w=324;
        i=stk_add_widget(&ds,SK_W_CHECK,28,130,"记住此选项");if(i>=0){ds.w[i].flags=SK_WF_CHECKED;ds.w[i].value=1;}
        i=stk_add_widget(&ds,SK_W_PROGRESS,28,176,"");if(i>=0){ds.w[i].w=324;ds.w[i].value=40;}
        i=stk_add_widget(&ds,SK_W_BUTTON,28,226,"确定");if(i>=0){ds.w[i].w=132;ds.w[i].flags=SK_WF_PRIMARY;ds.w[i].action=SK_ACT_MESSAGE;}
        ds.selected=0xffffffffu;
    }
    set_logs("","","");
    set_status("项目已创建",0);
}

/* ------------------------------------------------------------------ icons */
static void tpl_icon(int x,int y,int size,int tpl,int active){
    u32 bg=tpl==0?C_BLUE_S:tpl==1?0xf1ecfe:tpl==2?C_GREEN_S:0xf0f2f6;
    u32 ln=tpl==0?C_BLUE:tpl==1?0x6d4bd8:tpl==2?0x2d9a70:0x8a96a6;
    stk_border(x,y,size,size,8,bg,active?ln:C_LINE);
    int g=size/2;
    if(tpl==0){
        int bx=x+size/2-10,by=y+size/2-9;
        stk_border(bx,by,20,18,0,0xffffff,C_BLUE);
        stk_fill(bx+1,by+1,18,4,0,C_BLUE);
        stk_border(bx+4,by+9,8,4,0,C_BLUE_S,C_BLUE);
    }else if(tpl==1){
        /* Statky Design: rounded surface with native button + input glyphs. */
        int bx=x+g-13,by=y+g-11;
        stk_border(bx,by,26,22,5,0xffffff,0x6d4bd8);
        stk_fill(bx+4,by+4,10,4,2,0x6d4bd8);
        stk_border(bx+4,by+11,8,6,2,0xe9e2ff,0x8b6ee0);
        stk_fill(bx+15,by+11,7,6,2,0x7c5ce0);
    }else if(tpl==2){
        stk_text(x+g-12,y+g-7,">_",C_GREEN,0);
    }else{
        stk_border(x+g-8,y+g-10,16,20,0,0xffffff,0x8a96a6);
        stk_fill(x+g-4,y+g-5,8,1,0,0x8a96a6);
        stk_fill(x+g-4,y+g-1,8,1,0,0x8a96a6);
        stk_fill(x+g-4,y+g+3,5,1,0,0x8a96a6);
    }
}

/* ------------------------------------------------------ raw project render */
static void raw_widget_ui(const SkWidget *w,int ox,int oy,int hot){
    int x=ox+w->x,y=oy+w->y,ww=w->w,hh=w->h;
    u32 ink=0x1f2933,line=0x64748b,bg=0xffffff,accent=0x1d4ed8;
    switch(w->type){
    case SK_W_LABEL: stk_text(x,y+4,w->text,ink,0);break;
    case SK_W_BUTTON:{
        stk_border(x,y,ww,hh,0,hot?0xe5e7eb:bg,line);
        {int fs=hh>=36?1:0;int ty=y+(hh-(fs?21:17))/2;int tw=stk_text_w(w->text,fs);
         stk_text(x+(ww-tw)/2,ty,w->text,ink,fs);break;}}
    case SK_W_INPUT:
        stk_border(x,y,ww,hh,0,bg,line);{int fs=hh>=36?1:0;stk_text(x+6,y+(hh-(fs?21:17))/2,w->text,ink,fs);break;}
    case SK_W_CHECK:{
        int by=y+(hh-16)/2;
        stk_border(x,by,16,16,0,(w->flags&SK_WF_CHECKED)?accent:bg,line);
        if(w->flags&SK_WF_CHECKED)stk_fill(x+4,by+4,8,8,0,bg);
        stk_text(x+24,y+(hh-12)/2,w->text,ink,0);break;}
    case SK_W_SLIDER:{
        int cy=y+hh/2,span=w->maxv-w->minv;if(span<1)span=100;
        int v=w->value;if(v<w->minv)v=w->minv;if(v>w->maxv)v=w->maxv;
        int tw=ww<24?1:ww-24,px=x+10+(tw*(v-w->minv))/span;
        stk_fill(x+10,cy-2,ww-20,4,0,0xcfd6df);stk_fill(x+10,cy-2,10+(tw*(v-w->minv))/span,4,0,accent);
        stk_border(px,cy-8,12,16,0,bg,line);break;}
    case SK_W_PROGRESS:{
        stk_border(x,y,ww,hh,0,bg,line);
        int span=w->maxv-w->minv;if(span<1)span=100;
        int v=w->value;if(v<w->minv)v=w->minv;if(v>w->maxv)v=w->maxv;
        int iw=ww-4;if(iw<1)iw=1;stk_fill(x+2,y+2,(iw*(v-w->minv))/span,hh-4,0,accent);break;}
    case SK_W_LIST:{
        stk_border(x,y,ww,hh,0,bg,line);
        int ly=y+8;const char *s=w->text;
        while(*s && ly<y+hh-12){
            const char *e=s;while(*e && *e!='\n' && e-s<40)e++;
            char ln[42];int n=(int)(e-s);for(int i=0;i<n;i++)ln[i]=s[i];ln[n]=0;
            stk_text(x+8,ly,ln,ink,0);
            if(!*e)break;s=e+1;ly+=18;
        }break;}
    case SK_W_GROUP:{
        stk_border(x,y+8,ww,hh-8,0,0xf8fafc,line);
        int tw=stk_text_w(w->text,0);stk_fill(x+10,y,tw+8,16,0,0xf8fafc);
        stk_text(x+14,y+2,w->text,ink,0);break;}
    default:
        stk_border(x,y,ww,hh,0,0xf1f5f9,line);break;
    }
}

/* --------------------------------------------------------------- drawing */
static void draw_ide_button(int x,int y,int w,int h,const char *s,int primary){
    int hover=inr(mx,my,x,y,w,h);
    stk_button(x,y,w,h,s,1,primary,hover,0);
}
static void draw_card_label(int x,int y,const char *s){stk_text(x,y,s,C_MUT,0);}

static void draw_start(void){
    stk_fill(0,0,SW,SH,0,0xf7f9fc);
    stk_text(32,24,"Statky Studio",C_INK,2);
    stk_text(34,54,"原生 SDK 集成开发环境",C_MUT,0);
    stk_text(SW-94,36,"起始页",C_MUT,0);

    stk_border(32,92,576,424,14,C_CARD,C_LINE);
    stk_text(56,114,"你希望做什么？",C_INK,2);
    stk_text(56,152,"最近使用的项目",C_MUT,0);
    if(!hasProject){
        stk_border(56,178,528,88,12,0xf8fafc,0xe5ecf4);
        stk_text(76,200,"还没有最近项目",C_INK,1);
        stk_text(76,230,"点击右侧“创建新项目”，选择模板并打开工作区。",C_MUT,0);
    }else{
        int hov=inr(mx,my,56,178,528,88);
        stk_border(56,178,528,88,12,hov?C_BLUE_S:C_SOFT,hov?C_BLUE:C_LINE);
        stk_text(76,194,projName,C_INK,1);
        {char sub[96];int n=0;sub[0]=0;sapp(sub,&n,"D:/",96);sapp(sub,&n,projName,96);sapp(sub,&n,".stx",96);
         stk_text(76,222,sub,C_MUT,0);}
        stk_text(76,246,"最近使用 · 刚刚",C_MUT,0);
    }
    stk_border(56,286,528,1,0,0xe7edf4,0xe7edf4);
    stk_text(56,300,"SDK 与模板",C_MUT,0);
    stk_border(56,324,528,92,12,0xf8fafc,0xe5ecf4);
    stk_text(76,338,"statky.slib ABI 1.0 已就绪",C_INK,1);
    stk_text(76,364,"内置 4 个模板：原生应用 / Statky Design / 控制台应用 / 空项目",C_MUT,0);
    stk_text(76,388,"所有模板均可编译为 .stx 并直接运行。",C_MUT,0);
    stk_text(56,432,"提示：从“创建新项目”开始，选择模板后会打开工作区。",C_MUT,0);
    stk_border(56,452,528,50,12,0xf8fafc,0xe5ecf4);
    stk_text(76,461,"工作区输出",C_MUT,0);
    stk_text(76,480,"D:/<项目名>.stx  ·  编译产物保存在个人盘根目录",C_INK,0);

    stk_text(640,100,"开始",C_MUT,0);
    {int hov=inr(mx,my,640,118,288,108);
     stk_border(640,118,288,108,14,hov?0xdde9ff:C_BLUE_S,hov?C_BLUE:0xbcd1ff);
     stk_text(668,146,"创建新项目",C_INK,1);stk_text(668,176,"选择模板，打开工作区",C_MUT,0);}
    {int hov=hasProject && inr(mx,my,640,240,288,86);
     stk_border(640,240,288,86,14,hov?C_SOFT:C_CARD,C_LINE);
     stk_text(668,258,"打开当前工作区",hasProject?C_INK:C_MUT,1);
     stk_text(668,286,hasProject?"继续编辑当前项目":"请先创建新项目",C_MUT,0);}
    {int hov=inr(mx,my,640,340,288,64);
     stk_border(640,340,288,64,14,hov?C_SOFT:C_CARD,C_LINE);
     stk_text(668,360,"退出 Studio",C_INK,1);}
    stk_text(640,494,"Statky Studio 1.0 · 原生 SDK",C_MUT,0);
}

static void draw_newproj(void){
    stk_fill(0,0,SW,SH,0,0xf7f9fc);
    stk_text(32,20,"创建新项目",C_INK,2);
    stk_text(34,50,"为 Statky OS 选择项目模板",C_MUT,0);
    {int hov=inr(mx,my,SW-32-98,22,98,34);stk_button(SW-32-98,22,98,34,"返回",1,0,hov,0);}

    stk_border(32,92,284,416,14,C_CARD,C_LINE);
    draw_card_label(52,110,"所选模板");
    stk_text(52,134,tplName[tplSel],C_INK,2);
    stk_text(52,180,leftDesc[tplSel][0],C_MUT,0);
    stk_text(52,202,leftDesc[tplSel][1],C_MUT,0);
    stk_text(52,224,leftDesc[tplSel][2],C_MUT,0);
    stk_border(52,256,244,1,0,0xe7edf4,0xe7edf4);
    draw_card_label(52,270,"项目名称");
    stk_input(52,288,244,36,projName,editTarget==2,"项目名称");
    {char h[64];int n=0;h[0]=0;sapp(h,&n,"输出至 D:/",64);sapp(h,&n,projName[0]?projName:"App",64);sapp(h,&n,".stx",64);
     stk_text(52,336,h,C_MUT,0);}
    stk_border(52,362,244,112,12,0xf8fafc,0xe5ecf4);
    stk_text(68,376,"模板说明",C_MUT,0);
    stk_text(68,398,tplUse[tplSel][0],C_INK,0);
    stk_text(68,420,tplUse[tplSel][1],C_MUT,0);
    stk_text(68,442,tplUse[tplSel][2],C_MUT,0);

    stk_border(340,92,588,416,14,C_CARD,C_LINE);
    stk_text(364,110,"选择模板",C_INK,1);
    {const char *n="内置模板 · 4";int nw=stk_text_w(n,0);stk_text(908-nw,112,n,C_MUT,0);}
    for(int i=0;i<4;i++){
        int col=i%2,row=i/2;
        int tx=364+col*280,ty=148+row*154;
        int sel=(i==tplSel),hov=inr(mx,my,tx,ty,264,140);
        stk_border(tx,ty,264,140,14,sel?C_BLUE_S:hov?0xf8fafc:C_CARD,sel?C_BLUE:C_LINE);
        tpl_icon(tx+16,ty+14,44,i,sel);
        stk_text(tx+72,ty+18,tplName[i],C_INK,1);
        if(sel){const char *t="已选择";int sw=stk_text_w(t,0);stk_border(tx+264-14-sw-14,ty+16,sw+14,24,12,C_BLUE,C_BLUE);stk_text(tx+264-14-sw-7,ty+20,t,C_CARD,0);}
        else {stk_border(tx+264-14-22,ty+26,18,18,9,C_CARD,0xaebccd);}
        stk_fill(tx+16,ty+70,232,1,0,0xe8eef5);
        stk_text(tx+16,ty+81,tplDesc[i][0],C_INK,0);
        stk_text(tx+16,ty+105,tplDesc[i][1],C_MUT,0);
    }
    {int hov1=inr(mx,my,658,460,108,36);stk_button(658,460,108,36,"上一步",1,0,hov1,0);}
    {int hov2=inr(mx,my,780,460,128,36);stk_button(780,460,128,36,"创建",1,1,hov2,0);}
}

static void draw_code_line(int *y,int num,const char *s,u32 col){
    char nb[4];nb[0]=(char)('0'+(num/10)%10);nb[1]=(char)('0'+num%10);nb[2]=0;
    stk_text(DOC_X+16,*y,nb,C_MUT,0);
    stk_text(DOC_X+68,*y,s,col,1);
    *y+=19;
}
static void draw_code(void){
    stk_border(DOC_X,CONTENT_Y,DOC_W,CONTENT_B-CONTENT_Y,0,C_CARD,C_LINE);
    stk_fill(DOC_X+1,CONTENT_Y+1,48,CONTENT_B-CONTENT_Y-2,0,0xf6f8fb);
    int y=CONTENT_Y+16,n=1;
    if(projTpl==0){
        draw_code_line(&y,n++,"#include \"statky_api.h\"",0x1d4ed8);
        draw_code_line(&y,n++,"/* Statky 窗口应用入口 */",C_MUT);
        draw_code_line(&y,n++,"void app(void){",C_INK);
        draw_code_line(&y,n++,"    if(!stk_api()){ stk_exit(); return; }",C_INK);
        {char cl[80];int cn=0;cl[0]=0;sapp(cl,&cn,"    stk_window(\"",80);sapp(cl,&cn,projName,80);sapp(cl,&cn,"\", 440, 300, ",80);snum(cl,&cn,appIcon,80);sapp(cl,&cn,");",80);
         draw_code_line(&y,n++,cl,C_INK);}
        draw_code_line(&y,n++,"    for(;;){",C_INK);
        draw_code_line(&y,n++,"        stk_fill(0, 0, 440, 300, 0, 0xffffff);",C_INK);
        draw_code_line(&y,n++,"        /* 用原始绘制 API 自绘界面 */",C_MUT);
        draw_code_line(&y,n++,"        stk_border(24, 24, 180, 36, 0, 0xffffff, 0x64748b);",C_INK);
        draw_code_line(&y,n++,"        stk_text(38, 36, \"Hello Native\", 0x1f2933, 0);",C_INK);
        draw_code_line(&y,n++,"        stk_commit();",C_INK);
        draw_code_line(&y,n++,"        stk_wait(2);",C_INK);
        draw_code_line(&y,n++,"    }",C_INK);
        draw_code_line(&y,n++,"}",C_INK);
        draw_code_line(&y,n++,"",C_INK);
        draw_code_line(&y,n++,"/* 生成后输出到 D:/ 下的 .stx，可直接运行 */",C_MUT);
    }else if(projTpl==1){
        draw_code_line(&y,n++,"#include \"statky_api.h\"",0x1d4ed8);
        draw_code_line(&y,n++,"/* Statky Design 窗口应用入口 */",C_MUT);
        draw_code_line(&y,n++,"void app(void){",C_INK);
        draw_code_line(&y,n++,"    if(!stk_api()){ stk_exit(); return; }",C_INK);
        {char cl[80];int cn=0;cl[0]=0;sapp(cl,&cn,"    stk_window(\"",80);sapp(cl,&cn,projName,80);sapp(cl,&cn,"\", 380, 300, ",80);snum(cl,&cn,appIcon,80);sapp(cl,&cn,");",80);
         draw_code_line(&y,n++,cl,C_INK);}
        draw_code_line(&y,n++,"    for(;;){",C_INK);
        draw_code_line(&y,n++,"        stk_fill(0, 0, 380, 300, 0, 0xf4f7fb);",C_INK);
        draw_code_line(&y,n++,"        /* 系统控件：按钮、输入框自动套用设计样式 */",C_MUT);
        draw_code_line(&y,n++,"        stk_input(28, 74, 324, 40, \"请输入内容\", 0, \"\");",C_INK);
        draw_code_line(&y,n++,"        stk_button(28, 226, 132, 40, \"确定\", 1, 1, 0, 0);",C_INK);
        draw_code_line(&y,n++,"        stk_commit();",C_INK);
        draw_code_line(&y,n++,"        stk_wait(2);",C_INK);
        draw_code_line(&y,n++,"    }",C_INK);
        draw_code_line(&y,n++,"}",C_INK);
        draw_code_line(&y,n++,"",C_INK);
        draw_code_line(&y,n++,"/* 设计器中的控件会随模板一并打包进 .stx */",C_MUT);
    }else if(projTpl==2){
        draw_code_line(&y,n++,"#include \"statky_api.h\"",0x1d4ed8);
        draw_code_line(&y,n++,"/* 命令行程序入口 */",C_MUT);
        draw_code_line(&y,n++,"void app(void){",C_INK);
        draw_code_line(&y,n++,"    if(!stk_api()){ stk_exit(); return; }",C_INK);
        draw_code_line(&y,n++,"    stk_println(\"ConsoleApp\");",C_INK);
        draw_code_line(&y,n++,"    stk_print(\"statky.slib ABI 1.0 · tick = \");",C_INK);
        draw_code_line(&y,n++,"    stk_println(\"ready\");",C_INK);
        draw_code_line(&y,n++,"    stk_exit();",C_INK);
        draw_code_line(&y,n++,"}",C_INK);
        draw_code_line(&y,n++,"",C_INK);
        draw_code_line(&y,n++,"/* 输出完成后自动退出 */",C_MUT);
    }else{
        draw_code_line(&y,n++,"#include \"statky_api.h\"",0x1d4ed8);
        draw_code_line(&y,n++,"/* Statky 程序入口 */",C_MUT);
        draw_code_line(&y,n++,"void app(void){",C_INK);
        draw_code_line(&y,n++,"    if(!stk_api()){ stk_exit(); return; }",C_INK);
        draw_code_line(&y,n++,"",C_INK);
        draw_code_line(&y,n++,"    /* TODO: 在这里编写你的程序 */",C_MUT);
        draw_code_line(&y,n++,"",C_INK);
        draw_code_line(&y,n++,"    stk_exit();",C_INK);
        draw_code_line(&y,n++,"}",C_INK);
    }
}
static void draw_design_canvas(int interactive){
    stk_border(CX-1,CY-1,CW+2,CH+2,0,C_CARD,0xb9c6d5);
    stk_fill(CX,CY,CW,CH,0,ds.bg?ds.bg:0xffffff);
    int localHot=-1;
    if(interactive && md){int lx=mx-CX,ly=my-CY;localHot=stk_hit_widget(&ds,lx,ly);}
    for(unsigned i=0;i<ds.count;i++){
        if(projTpl==1)
            stk_draw_widget(&ds.w[i],CX+ds.w[i].x,CY+ds.w[i].y,ds.w[i].w,ds.w[i].h,(int)i==localHot,0);
        else
            raw_widget_ui(&ds.w[i],CX,CY,(int)i==localHot);
    }
    if(!interactive && ds.selected<ds.count){
        SkWidget *s=&ds.w[ds.selected];
        u32 blue=C_BLUE;
        for(int t=0;t<2;t++){
            int x=CX+s->x-1-t,y=CY+s->y-1-t,w=s->w+2+2*t,h=s->h+2+2*t;
            stk_fill(x,y,w,1,0,blue);stk_fill(x,y+h-1,w,1,0,blue);
            stk_fill(x,y,1,h,0,blue);stk_fill(x+w-1,y,1,h,0,blue);
        }
    }
    if(ds.count==0){
        const char *a=interactive?"点击控件可交互预览":"从左侧工具箱拖拽控件到画布";
        int aw=stk_text_w(a,1);stk_text(CX+(CW-aw)/2,CY+128,a,C_MUT,1);
        if(!interactive){
            const char *b="拖入控件后调整位置与样式，点击“生成”即可编译";
            int bw=stk_text_w(b,0);stk_text(CX+(CW-bw)/2,CY+156,b,C_MUT,0);
        }
    }
}
static void draw_info_page(int tpl){
    (void)tpl;
    int cx0=DOC_X+DOC_W/2;
    stk_border(DOC_X,CONTENT_Y,DOC_W,CONTENT_B-CONTENT_Y,0,C_CARD,C_LINE);
    {const char *tt="项目已就绪";int tw=stk_text_w(tt,2);
     stk_text(cx0-tw/2,168,tt,C_INK,2);}
    {const char *d1="打开 main.c 查看源码，点击“生成”即可编译。";
     int w1=stk_text_w(d1,0);stk_text(cx0-w1/2,220,d1,C_MUT,0);}
    {const char *d2="编译产物为 .stx，保存在个人盘根目录。";
     int w2=stk_text_w(d2,0);stk_text(cx0-w2/2,246,d2,C_MUT,0);}
    int hov=inr(mx,my,cx0-90,300,180,38);
    stk_button(cx0-90,300,180,38,"查看 main.c",1,0,hov,0);
}

static void draw_combo(int x,int y,int w,int h,const char *label,int open){
    int hov=open || inr(mx,my,x,y,w,h);
    stk_border(x,y,w,h,6,hov?0xf1f5fa:C_CARD,open?C_BLUE:C_LINE);
    stk_text(x+12,y+2,label,open?0x1d4ed8:C_INK,1);
    int ax=x+w-18;
    stk_fill(ax,y+11,7,1,0,C_MUT);stk_fill(ax+1,y+12,5,1,0,C_MUT);
    stk_fill(ax+2,y+13,3,1,0,C_MUT);stk_fill(ax+3,y+14,1,1,0,C_MUT);
}
static void draw_combo_menu(int x,int y,int w,const char **opts,int n,int sel){
    int h=n*30+8;
    stk_border(x,y,w,h,10,C_CARD,C_LINE);
    for(int i=0;i<n;i++){
        int ry=y+4+i*30;
        int hov=inr(mx,my,x+4,ry,w-8,28);
        if(i==sel)stk_fill(x+4,ry,w-8,28,6,C_BLUE_S);
        else if(hov)stk_fill(x+4,ry,w-8,28,6,0xf1f5fa);
        stk_text(x+16,ry+5,opts[i],i==sel?0x1d4ed8:C_INK,0);
    }
}

static void toolbox_icon(int kind,int cx,int cy,u32 col){
    u32 soft=0xeaf2ff;
    switch(kind){
    case 0:{int w=stk_text_w("T",1);stk_text(cx-w/2,cy-9,"T",col,1);break;}
    case 1:
        stk_border(cx-14,cy-9,28,18,9,soft,col);
        stk_fill(cx-6,cy-1,12,2,1,col);
        break;
    case 2:
        stk_border(cx-14,cy-9,28,18,4,0xffffff,col);
        stk_fill(cx-10,cy-5,2,10,1,col);
        stk_fill(cx-5,cy-3,11,2,1,0xb8c4d4);
        stk_fill(cx-5,cy+2,7,2,1,0xd8e0ea);
        break;
    case 3:
        stk_border(cx-9,cy-9,18,18,4,0xffffff,col);
        for(int i=0;i<5;i++)stk_fill(cx-5+i,cy+i,2,2,0,col);
        for(int i=0;i<8;i++)stk_fill(cx-1+i,cy+4-i,2,2,0,col);
        break;
    case 4:
        stk_fill(cx-14,cy-1,28,2,1,0xcfd8e3);
        stk_fill(cx-14,cy-1,15,2,1,col);
        stk_fill(cx-6,cy-6,12,12,6,col);
        stk_fill(cx-4,cy-4,8,8,4,0xffffff);
        stk_fill(cx-2,cy-2,4,4,2,col);
        break;
    case 5:
        stk_border(cx-14,cy-7,28,14,4,0xffffff,col);
        stk_fill(cx-11,cy-4,17,8,2,col);
        stk_fill(cx-10,cy-4,14,1,0,0x8ab6ff);
        break;
    case 6:
        for(int r=0;r<3;r++){
            int yy=cy-6+r*6;
            stk_fill(cx-13,yy,3,3,1,col);
            stk_fill(cx-7,yy+1,18,2,1,0xb8c4d4);
        }
        break;
    case 7:
        stk_border(cx-14,cy-8,28,20,4,0xffffff,col);
        stk_fill(cx-8,cy-9,12,4,2,col);
        stk_fill(cx-6,cy-8,8,1,0,0x9cc0ff);
        break;
    default:
        stk_border(cx-14,cy-8,28,20,4,0xffffff,col);
        stk_fill(cx-12,cy-6,24,6,2,soft);
        stk_fill(cx-9,cy-4,3,3,0,col);
        stk_fill(cx-4,cy-3,11,1,0,0x8ea2ba);
        stk_fill(cx-11,cy+3,18,2,1,0xd7e0ec);
        stk_fill(cx-11,cy+7,12,2,1,0xe3e9f1);
        break;
    }
}
static u32 mix_rgb(u32 fg,u32 bg,int c,int n){
    int r=(((fg>>16)&255)*c+((bg>>16)&255)*(n-c)+n/2)/n;
    int g=(((fg>>8)&255)*c+((bg>>8)&255)*(n-c)+n/2)/n;
    int b=((fg&255)*c+(bg&255)*(n-c)+n/2)/n;
    return ((u32)r<<16)|((u32)g<<8)|(u32)b;
}
static int near_seg4(int x,int y,int ax,int ay,int bx,int by,int rr){
    int dx=bx-ax,dy=by-ay,l2=dx*dx+dy*dy;
    int vx=x-ax,vy=y-ay;
    int tn=vx*dx+vy*dy;
    if(tn<=0)return vx*vx+vy*vy<=rr;
    if(tn>=l2){int ux=x-bx,uy=y-by;return ux*ux+uy*uy<=rr;}
    int cr=vx*dy-vy*dx;
    return cr*cr<=rr*l2;
}
static int in_play_tri4(int x,int y){
    if(x<-20||x>20)return 0;
    if(2*y<x-20)return 0;
    if(2*y>20-x)return 0;
    return 1;
}
static void draw_play_icon(int cx,int cy,u32 fg,u32 bg){
    for(int dy=-10;dy<=10;dy++)for(int dx=-10;dx<=10;dx++){
        int cov=0;
        for(int j=0;j<2;j++)for(int i=0;i<2;i++){
            int x=dx*4+(i?1:-1),y=dy*4+(j?1:-1);
            if(in_play_tri4(x,y)){cov++;continue;}
            if(near_seg4(x,y,-20,-20,-20,20,256) || near_seg4(x,y,-20,20,20,0,256) || near_seg4(x,y,20,0,-20,-20,256))cov++;
        }
        if(cov)stk_fill(cx+dx,cy+dy,1,1,0,mix_rgb(fg,bg,cov,4));
    }
}
static void draw_capsule4(int cx,int cy,u32 fg,u32 bg,int ax,int ay,int bx,int by,int rr){
    for(int dy=-12;dy<=12;dy++)for(int dx=-12;dx<=12;dx++){
        int cov=0;
        for(int j=0;j<2;j++)for(int i=0;i<2;i++){
            int x=dx*4+(i?1:-1),y=dy*4+(j?1:-1);
            if(near_seg4(x,y,ax,ay,bx,by,rr))cov++;
        }
        if(cov)stk_fill(cx+dx,cy+dy,1,1,0,mix_rgb(fg,bg,cov,4));
    }
}
static void draw_gear_icon(int x,int y,int size,u32 fg,u32 bg){
    /* 24-unit gear mask (six teeth + centre bore), 2x2 supersampled. */
    for(int j=0;j<size;j++)for(int i=0;i<size;i++){
        int cov=0;
        for(int sy=0;sy<2;sy++)for(int sx=0;sx<2;sx++){
            int px4=i*4+(sx?3:1),py4=j*4+(sy?3:1);
            int u=px4*96/(size*4),v=py4*96/(size*4);
            int dx=u-48,dy=v-48;if(dx<0)dx=-dx;if(dy<0)dy=-dy;
            int r2=dx*dx+dy*dy;
            if(r2>1832)continue;
            if(r2<229)continue;
            int recess=dy>(dx*866+dy*500)/1000?dy:(dx*866+dy*500)/1000;
            if(r2+2209-94*recess<248)continue;
            cov++;
        }
        if(cov)stk_fill(x+i,y+j,1,1,0,mix_rgb(fg,bg,cov,4));
    }
}
static void draw_cmd_btn(int x,int y,int kind,const char *label,int w){
    int hov=inr(mx,my,x,y,w,28);
    u32 bg=kind==1?(hov?0xd6f0e4:0xe6f5ee):(hov?0xeaf2ff:C_CARD);
    u32 bd=kind==1?(hov?0x15805a:0x9fd5be):(hov?0x2563eb:C_LINE);
    stk_border(x,y,w,28,8,bg,bd);
    if(kind==0){
        draw_gear_icon(x+6,y+4,20,hov?0x1d4ed8:0x2563eb,bg);
        stk_text(x+31,y+3,label,hov?0x1d4ed8:C_INK,1);
    }else{
        draw_play_icon(x+16,y+14,0x15805a,bg);
        stk_text(x+31,y+3,label,0x0f6b4a,1);
    }
}
typedef struct {int kind,depth,action,ftype;char name[48];} ExpRow;
static void exp_name_stx(char *buf,const char *name){
    int n=0;buf[0]=0;sapp(buf,&n,name,48);sapp(buf,&n,".stx",48);
}
static int explorer_build(ExpRow *r){
    int n=0;
    scopy(r[n].name,projName,sizeof r[n].name);r[n].kind=0;r[n].depth=0;r[n].action=0;r[n].ftype=0;n++;
    scopy(r[n].name,"src",sizeof r[n].name);r[n].kind=1;r[n].depth=1;r[n].action=1;r[n].ftype=0;n++;
    if(expSrc){scopy(r[n].name,"main.c",sizeof r[n].name);r[n].kind=2;r[n].depth=2;r[n].action=2;r[n].ftype=1;n++;}
    scopy(r[n].name,"build",sizeof r[n].name);r[n].kind=1;r[n].depth=1;r[n].action=3;r[n].ftype=0;n++;
    if(expBuild && built){exp_name_stx(r[n].name,projName);r[n].kind=2;r[n].depth=2;r[n].action=0;r[n].ftype=3;n++;}
    return n;
}
static void explorer_icon_folder(int x,int y){
    stk_fill(x+1,y,7,3,1,0xd89a2b);
    stk_fill(x,y+2,17,11,3,0xe3a52f);
    stk_fill(x+1,y+4,15,8,2,0xf7c04a);
    stk_fill(x+2,y+4,13,1,0,0xffd978);
}
static void explorer_icon_file(int x,int y,int ft){
    u32 c=ft==1?0x3b82f6:ft==2?0x8b5cf6:ft==3?0x10b981:0x94a3b8;
    stk_border(x,y,14,16,2,0xffffff,c);
    if(ft==1){
        stk_fill(x+4,y+6,1,1,0,c);stk_fill(x+3,y+7,1,2,0,c);stk_fill(x+4,y+9,1,1,0,c);
        stk_fill(x+9,y+6,1,1,0,c);stk_fill(x+10,y+7,1,2,0,c);stk_fill(x+9,y+9,1,1,0,c);
        stk_fill(x+7,y+6,1,1,0,c);stk_fill(x+6,y+7,1,1,0,c);stk_fill(x+6,y+8,1,1,0,c);stk_fill(x+7,y+9,1,1,0,c);
    }else if(ft==2){
        stk_fill(x+3,y+5,3,3,1,c);
        stk_fill(x+8,y+5,3,2,1,c);
        stk_fill(x+3,y+10,8,1,0,c);
        stk_fill(x+3,y+12,5,1,0,c);
    }else if(ft==3){
        stk_fill(x+3,y+5,8,7,1,c);
        stk_fill(x+6,y+7,1,3,0,0xffffff);
        stk_fill(x+7,y+8,1,1,0,0xffffff);
    }else{
        stk_fill(x+4,y+6,2,1,0,c);stk_fill(x+3,y+7,1,3,0,c);stk_fill(x+4,y+10,2,1,0,c);
        stk_fill(x+8,y+6,2,1,0,c);stk_fill(x+10,y+7,1,3,0,c);stk_fill(x+8,y+10,2,1,0,c);
    }
}
static void explorer_tri(int x,int y,int open,u32 c){
    if(open){stk_fill(x,y,5,1,0,c);stk_fill(x+1,y+1,3,1,0,c);stk_fill(x+2,y+2,1,1,0,c);}
    else{stk_fill(x,y,1,5,0,c);stk_fill(x+1,y+1,1,3,0,c);stk_fill(x+2,y+2,1,1,0,c);}
}

static void draw_busy_bar(int phase){
    int px=DOC_X+212,py=BOT_Y+13,pw=180,ph=5,seg=46;
    stk_fill(px,py,pw,ph,2,0xdce6f1);
    int k=phase&3,span=pw-seg;
    stk_fill(px+k*span/3,py,seg,ph,2,C_BLUE);
}

static void draw_check_mark(int x,int y,u32 c){
    for(int k=0;k<4;k++)stk_fill(x+4+k,y+9+k,2,2,0,c);
    for(int k=0;k<7;k++)stk_fill(x+8+k,y+12-k,2,2,0,c);
}
/* A compact signature of every hover-sensitive region currently under the
 * pointer. Studio only commits a new frame when this signature changes, so
 * resting or moving the pointer across empty space no longer repaints the
 * whole 960x540 window and wakes the compositor for every mouse packet. */
static unsigned hovsig(int x,int y){
    unsigned h=2166136261u;
#define HOV(a,b,w,hh,tag) do{ if(inr(x,y,(a),(b),(w),(hh))){h^=(unsigned)(tag);h*=16777619u;} }while(0)
    h^=(unsigned)(screen*4099+projTpl*257+mode*31+menuOpen*131+dropOpen*73+
                  manifestOpen*17+tplSel*11+expSrc*3+expBuild*5+toolScroll*7+1);
    h*=16777619u;
    if(screen==0){
        HOV(640,118,288,108,1);
        if(hasProject){HOV(56,178,528,88,2);HOV(640,240,288,86,3);}
        HOV(640,340,288,64,4);
    }else if(screen==1){
        HOV(SW-32-98,22,98,34,10);
        for(int i=0;i<4;i++){
            int col=i%2,row=i/2;
            HOV(364+col*280,148+row*154,264,140,20+i);
        }
        HOV(658,460,108,36,30);HOV(780,460,128,36,31);
    }else{
        HOV(14,30,100,26,40);HOV(122,30,82,26,41);
        HOV(402,29,74,28,42);HOV(484,29,74,28,43);
        HOV(DOC_X,MAIN_Y,106,24,50);HOV(118,MAIN_Y,94,24,51);HOV(212,MAIN_Y,80,24,52);
        HOV(DOC_X+8,BOT_Y+4,96,24,55);HOV(DOC_X+112,BOT_Y+4,68,24,56);
        {ExpRow rows[8];int rn=explorer_build(rows);int ry=MAIN_Y+31;
         for(int i=0;i<rn;i++){HOV(RP_X+4,ry-1,RP_W-8,24,60+i);ry+=24;}}
        if(manifestOpen){
            int gx=MF_X+24,gy=MF_Y+90;
            for(int i=0;i<11;i++){int col=i%6,row=i/6;HOV(gx+col*56,gy+row*54,48,48,200+i);}
            HOV(MF_X+24,MF_Y+244,MF_W-48,26,220);
            int doneX=MF_X+MF_W-24-80,cancelX=doneX-10-76;
            HOV(doneX,MF_Y+316,80,28,221);HOV(cancelX,MF_Y+316,76,28,222);
        }else{
            if(is_gui_tpl(projTpl) && mode==0 && ds.selected<ds.count){
                for(int i=0;i<3;i++)HOV(PROP_X+i*(PROP_BW+PROP_BG),PROP_B1_Y,PROP_BW,24,120+i);
                int ex=PROP_X+3*(PROP_BW+PROP_BG),dx=ex+56;
                HOV(ex,PROP_B1_Y,52,24,124);HOV(dx,PROP_B1_Y,52,24,125);
            }else HOV(PROP_X,PROP_Y+128,132,28,130);
            if(is_gui_tpl(projTpl) && mode==0){
                int vis=(CONTENT_B-TOOL_Y-4)/TOOL_STEP;
                for(int i=0;i<TOOL_TYPES;i++){
                    int col=i%TOOL_COLS,row=i/TOOL_COLS-toolScroll;
                    if(row<0 || row>=vis)continue;
                    HOV(TOOL_X+col*TOOL_STEP,TOOL_Y+row*TOOL_STEP,TOOL_TILE,TOOL_TILE,140+i);
                }
            }else if(mode!=1){int cx0=DOC_X+DOC_W/2;HOV(cx0-90,300,180,38,170);}
            if(menuOpen==1)for(int i=0;i<3;i++)HOV(12,MENU_H+6+i*32,192,28,180+i);
            if(menuOpen==2)HOV(180,MENU_H+6,188,28,184);
            if(dropOpen==1)for(int i=0;i<2;i++)HOV(18,66+i*30,92,28,190+i);
            if(dropOpen==2)for(int i=0;i<2;i++)HOV(126,66+i*30,74,28,192+i);
        }
    }
#undef HOV
    return h;
}
static void draw_manifest_dialog(void){
    stk_border(MF_X-2,MF_Y+2,MF_W+4,MF_H+2,15,0xeaf0f7,0xdde6f0);
    stk_border(MF_X,MF_Y,MF_W,MF_H,14,C_CARD,C_LINE);
    stk_text(MF_X+24,MF_Y+14,"应用清单",C_INK,2);
    {int nw=stk_text_w(projName,0);stk_text(MF_X+MF_W-24-nw,MF_Y+22,projName,C_MUT,0);}
    stk_fill(MF_X+1,MF_Y+50,MF_W-2,1,0,0xe8eef5);
    stk_text(MF_X+24,MF_Y+64,"应用图标",C_INK,1);
    {char ib[24];int n=0;ib[0]=0;sapp(ib,&n,"当前 #",24);snum(ib,&n,appIcon,24);
     int iw=stk_text_w(ib,0);stk_text(MF_X+MF_W-24-iw,MF_Y+68,ib,C_MUT,0);}
    int gx=MF_X+24,gy=MF_Y+90;
    for(int i=0;i<11;i++){
        int col=i%6,row=i/6,px=gx+col*56,py=gy+row*54;
        int sel=(mfIcons[i]==appIcon),hov=inr(mx,my,px,py,48,48);
        stk_border(px,py,48,48,10,sel?C_BLUE_S:hov?0xf1f5fa:C_CARD,sel?C_BLUE:C_LINE);
        stk_icon(px+6,py+6,(int)mfIcons[i],36,0);
    }
    stk_fill(MF_X+24,MF_Y+204,MF_W-48,1,0,0xe8eef5);
    stk_text(MF_X+24,MF_Y+216,"清单要求",C_INK,1);
    {int ry=MF_Y+244;int hov=inr(mx,my,MF_X+24,ry,MF_W-48,26);
     if(hov)stk_fill(MF_X+24,ry,MF_W-48,26,6,C_SOFT);
     int bx=MF_X+29,by=ry+4;
     if(appAdmin){stk_fill(bx,by,18,18,4,C_BLUE);draw_check_mark(bx,by,0xffffff);}
     else stk_border(bx,by,18,18,4,C_CARD,0xb9c7d8);
     stk_text(bx+30,ry+4,"需要管理员权限",C_INK,1);}
    stk_text(MF_X+24,MF_Y+279,appAdmin?"启动时将通过用户账户控制 (UAC) 请求管理员授权。":"以普通用户权限运行，启动时不会请求管理员授权。",appAdmin?0xb45309:C_MUT,0);
    stk_fill(MF_X+1,MF_Y+306,MF_W-2,1,0,0xe8eef5);
    {int doneX=MF_X+MF_W-24-80,cancelX=doneX-10-76;
     draw_ide_button(cancelX,MF_Y+316,76,28,"取消",0);
     draw_ide_button(doneX,MF_Y+316,80,28,"完成",1);}
}
static void draw_workspace(void){
    stk_fill(0,0,SW,SH,0,C_BG);
    /* menu bar */
    stk_fill(0,0,SW,MENU_H,0,C_CARD);stk_fill(0,MENU_H-1,SW,1,0,C_LINE);
    static const char *menus[7]={"文件(F)","编辑(E)","视图(V)","项目(P)","生成(B)","调试(D)","帮助(H)"};
    for(int i=0;i<7;i++){
        int x=14+i*58;
        if((i==0 && menuOpen==1)||(i==3 && menuOpen==2))stk_fill(x-4,3,54,20,4,C_BLUE_S);
        stk_text(x,4,menus[i],C_INK,0);
    }
    /* toolbar */
    stk_fill(0,MENU_H,SW,TOOL_H,0,C_CARD);stk_fill(0,MENU_H+TOOL_H-1,SW,1,0,C_LINE);
    draw_combo(14,30,100,26,cfgName[cfgSel],dropOpen==1);
    draw_combo(122,30,82,26,archName[archSel],dropOpen==2);
    stk_fill(216,34,1,18,0,C_LINE);
    draw_cmd_btn(402,29,0,"生成",74);   /* 生成 */
    draw_cmd_btn(484,29,1,"运行",74);   /* 运行 */
    stk_text(580,36,projName,C_MUT,0);

    /* document tabs */
    {const int tx[3]={DOC_X,118,212};const int tw[3]={106,94,80};
     const char *tn[3]={"设计器","main.c","预览"};
     stk_border(DOC_X,MAIN_Y,DOC_W,24,0,C_SOFT,C_LINE);
     for(int i=0;i<3;i++){
         int act=(mode==i);
         stk_border(tx[i],MAIN_Y,tw[i],24,0,act?C_CARD:C_SOFT,act?C_LINE:0xe3eaf2);
         int ww=stk_text_w(tn[i],1);
         stk_text(tx[i]+(tw[i]-ww)/2,MAIN_Y+2,tn[i],act?C_INK:C_MUT,1);
         if(act)stk_fill(tx[i],MAIN_Y+22,tw[i],2,0,C_BLUE);
     }}

    if(!is_gui_tpl(projTpl)){
        if(mode==1)draw_code();else draw_info_page(projTpl);
    }else if(mode==1){
        draw_code();
    }else{
        stk_border(DOC_X,CONTENT_Y,DOC_W,CONTENT_B-CONTENT_Y,0,C_CARD,C_LINE);
        if(mode==0){
            stk_text(TOOL_X,98,"工具箱",C_INK,1);
            stk_fill(242,96,1,CONTENT_B-104,0,0xe8eef5);
            static const char *wname[TOOL_TYPES]={"标签","按钮","输入框","复选框","滑块","进度条","列表框","分组框","面板"};
            int vis=(CONTENT_B-TOOL_Y-4)/TOOL_STEP;
            int rows=(TOOL_TYPES+TOOL_COLS-1)/TOOL_COLS;
            int maxs=rows-vis;if(maxs<0)maxs=0;
            if(toolScroll<0)toolScroll=0;if(toolScroll>maxs)toolScroll=maxs;
            for(int i=0;i<TOOL_TYPES;i++){
                int col=i%TOOL_COLS,row=i/TOOL_COLS-toolScroll;
                if(row<0 || row>=vis)continue;
                int px=TOOL_X+col*TOOL_STEP,py=TOOL_Y+row*TOOL_STEP;
                int hov=inr(mx,my,px,py,TOOL_TILE,TOOL_TILE);
                int act=(dragType==i || (ds.selected<ds.count && (int)ds.w[ds.selected].type==i));
                u32 ico=act?0x1d4ed8:0x4b5b6e;
                stk_border(px,py,TOOL_TILE,TOOL_TILE,8,act?C_BLUE_S:hov?0xf1f5fa:C_CARD,act?C_BLUE:C_LINE);
                toolbox_icon(i,px+TOOL_TILE/2,py+17,ico);
                int tw=stk_text_w(wname[i],0);
                stk_text(px+(TOOL_TILE-tw)/2,py+32,wname[i],act?0x1d4ed8:C_INK,0);
            }
            draw_design_canvas(0);
        }else{
            draw_design_canvas(1);
        }
    }

    /* solution explorer (right top): real project tree */
    stk_border(RP_X,MAIN_Y,RP_W,EXP_H,0,C_CARD,C_LINE);
    stk_text(RP_X+14,MAIN_Y+6,"解决方案资源管理器",C_INK,1);
    stk_fill(RP_X+12,MAIN_Y+26,RP_W-24,1,0,0xe8eef5);
    {
        ExpRow rows[8];int rn=explorer_build(rows);
        int ry=MAIN_Y+31;
        for(int i=0;i<rn;i++){
            int hov=inr(mx,my,RP_X+4,ry-1,RP_W-8,24);
            if(hov)stk_fill(RP_X+4,ry-1,RP_W-8,24,5,C_SOFT);
            int x=RP_X+14+rows[i].depth*16;
            if(rows[i].kind==0 || rows[i].kind==1){
                int open=rows[i].action==0?(expSrc||expBuild):rows[i].action==1?expSrc:expBuild;
                explorer_tri(x,ry+8,open,0x7c8da3);
                explorer_icon_folder(x+9,ry+4);
                stk_text(x+32,ry+2,rows[i].name,C_INK,1);
            }else{
                explorer_icon_file(x+9,ry+3,rows[i].ftype);
                stk_text(x+31,ry+2,rows[i].name,C_INK,1);
            }
            ry+=24;
        }
    }

    /* properties (right bottom) */
    stk_border(RP_X,PROP_Y,RP_W,PROP_H,0,C_CARD,C_LINE);
    stk_text(PROP_X,PROP_Y+4,"属性",C_INK,1);
    stk_fill(RP_X+12,PROP_Y+25,RP_W-24,1,0,0xe8eef5);
    if(is_gui_tpl(projTpl) && mode==0 && ds.selected<ds.count){
        SkWidget *w=&ds.w[ds.selected];
        char buf[48];int n=0;
        const char *tn="控件";
        switch(w->type){
        case SK_W_LABEL:tn="标签";break;case SK_W_BUTTON:tn="按钮";break;case SK_W_INPUT:tn="输入框";break;
        case SK_W_CHECK:tn="复选框";break;case SK_W_SLIDER:tn="滑块";break;case SK_W_PROGRESS:tn="进度条";break;
        case SK_W_LIST:tn="列表框";break;case SK_W_GROUP:tn="分组框";break;case SK_W_PANEL:tn="面板";break;}
        stk_text(PROP_X,PROP_Y+29,tn,C_INK,1);
        buf[0]=0;sapp(buf,&n,"编号 #",48);snum(buf,&n,w->id,48);
        {int sw=stk_text_w(buf,0);stk_text(RP_X+RP_W-14-sw,PROP_Y+33,buf,C_MUT,0);}
        stk_input(PROP_X,PROP_Y+52,PROP_IN,30,w->text,editTarget==1,"文字");
        {
            char vb[16];int vn;
            int lx=PROP_X,vx=PROP_X+34,rx=PROP_X+136,vx2=PROP_X+170;
            vn=0;vb[0]=0;snum(vb,&vn,(unsigned)(w->x<0?0:w->x),16);
            stk_text(lx,PROP_Y+88,"X",C_MUT,0);stk_text(vx,PROP_Y+88,vb,C_INK,0);
            vn=0;vb[0]=0;snum(vb,&vn,(unsigned)(w->y<0?0:w->y),16);
            stk_text(rx,PROP_Y+88,"Y",C_MUT,0);stk_text(vx2,PROP_Y+88,vb,C_INK,0);
            vn=0;vb[0]=0;snum(vb,&vn,(unsigned)w->w,16);
            stk_text(lx,PROP_Y+105,"宽",C_MUT,0);stk_text(vx,PROP_Y+105,vb,C_INK,0);
            vn=0;vb[0]=0;snum(vb,&vn,(unsigned)w->h,16);
            stk_text(rx,PROP_Y+105,"高",C_MUT,0);stk_text(vx2,PROP_Y+105,vb,C_INK,0);
            vn=0;vb[0]=0;snum(vb,&vn,(unsigned)w->value,16);
            stk_text(lx,PROP_Y+122,"值",C_MUT,0);stk_text(vx,PROP_Y+122,vb,C_INK,0);
            vn=0;vb[0]=0;snum(vb,&vn,(unsigned)w->maxv,16);
            stk_text(rx,PROP_Y+122,"最大",C_MUT,0);stk_text(vx2,PROP_Y+122,vb,C_INK,0);
        }
        {
            const char *bn[3]={"宽-","宽+","高+"};
            for(int i=0;i<3;i++){
                int bx=PROP_X+i*(PROP_BW+PROP_BG);
                int hov=inr(mx,my,bx,PROP_B1_Y,PROP_BW,24);
                stk_button(bx,PROP_B1_Y,PROP_BW,24,bn[i],1,0,hov,0);
            }
            int ex=PROP_X+3*(PROP_BW+PROP_BG);
            int dx=ex+56;
            int hov=inr(mx,my,ex,PROP_B1_Y,52,24);
            stk_button(ex,PROP_B1_Y,52,24,"事件",1,0,hov,0);
            hov=inr(mx,my,dx,PROP_B1_Y,52,24);
            stk_button(dx,PROP_B1_Y,52,24,"删除",1,0,hov,0);
        }
    }else{
        stk_text(PROP_X,PROP_Y+30,"应用设置",C_INK,1);
        stk_icon(PROP_X,PROP_Y+56,(int)appIcon,36,0);
        stk_text(PROP_X+48,PROP_Y+58,projName,C_INK,1);
        stk_text(PROP_X+48,PROP_Y+82,appAdmin?"清单：需要管理员权限":"清单：普通用户权限",appAdmin?0xb45309:C_MUT,0);
        {char ib[24];int n=0;ib[0]=0;sapp(ib,&n,"应用图标 #",24);snum(ib,&n,appIcon,24);stk_text(PROP_X,PROP_Y+102,ib,C_MUT,0);}
        draw_ide_button(PROP_X,PROP_Y+128,132,28,"应用清单...",0);
    }

    /* bottom output / error list */
    stk_border(DOC_X,BOT_Y,SW-24,BOT_H,0,C_CARD,C_LINE);
    {
     int tb=BOT_Y+4;
     if(bottomTab==0){stk_fill(DOC_X+8,tb,96,24,6,C_SOFT);stk_text(DOC_X+24,tb+4,"错误列表",C_INK,0);stk_fill(DOC_X+8,tb+24,96,2,0,C_BLUE);}
     else stk_text(DOC_X+24,tb+4,"错误列表",C_MUT,0);
     if(bottomTab==1){stk_fill(DOC_X+112,tb,68,24,6,C_SOFT);stk_text(DOC_X+130,tb+4,"输出",C_INK,0);stk_fill(DOC_X+112,tb+24,68,2,0,C_BLUE);}
     else stk_text(DOC_X+130,tb+4,"输出",C_MUT,0);
     if(busy)draw_busy_bar(busyPhase);
     stk_fill(DOC_X+2,BOT_Y+32,SW-28,1,0,0xe8eef5);}
    if(bottomTab==0){
        if(errActive){stk_fill(DOC_X+16,BOT_Y+48,6,6,3,0xdc2626);stk_text(DOC_X+30,BOT_Y+38,errMsg,0xb91c1c,0);}
        else {stk_fill(DOC_X+16,BOT_Y+48,6,6,3,0x16a34a);stk_text(DOC_X+30,BOT_Y+38,"未检测到错误。",C_MUT,0);}
    }else{
        if(!logl[0][0])stk_text(DOC_X+16,BOT_Y+38,"编译输出会显示在这里",C_MUT,0);
        for(int i=0;i<3;i++)if(logl[i][0])stk_text(DOC_X+16,BOT_Y+38+i*20,logl[i],i==0?C_INK:C_MUT,0);
    }

    /* status bar */
    stk_fill(0,STAT_Y,SW,SH-STAT_Y,0,C_CARD);stk_fill(0,STAT_Y,SW,1,0,C_LINE);
    stk_text(16,STAT_Y+4,statusMsg[0]?statusMsg:"就绪",statusErr?0xb91c1c:C_MUT,0);
    {char rr[80];int n=0;rr[0]=0;sapp(rr,&n,cfgName[cfgSel],80);sapp(rr,&n,"  |  ",80);sapp(rr,&n,archName[archSel],80);sapp(rr,&n,"  |  statky.slib 1.0",80);
     int w=stk_text_w(rr,0);stk_text(SW-16-w,STAT_Y+4,rr,C_MUT,0);}

    if(menuOpen==1){
        stk_border(8,MENU_H,200,104,10,C_CARD,C_LINE);
        for(int i=0;i<3;i++){
            int y=MENU_H+6+i*32;int hov=inr(mx,my,12,y,192,28);
            if(hov)stk_fill(12,y,192,28,5,C_BLUE_S);
            stk_text(24,y+5,i==0?"新建项目...":i==1?"返回起始页":"退出 Studio",i==2?0xb91c1c:C_INK,0);
        }
    }
    if(dropOpen==1)draw_combo_menu(14,62,100,cfgName,2,cfgSel);
    else if(dropOpen==2)draw_combo_menu(122,62,82,archName,2,archSel);
    if(menuOpen==2){
        stk_border(176,MENU_H,196,40,10,C_CARD,C_LINE);
        int y=MENU_H+6;int hov=inr(mx,my,180,y,188,28);
        if(hov)stk_fill(180,y,188,28,5,C_BLUE_S);
        stk_text(188,y+5,"应用清单...",C_INK,0);
    }
    if(manifestOpen)draw_manifest_dialog();
}

static void draw_all(void){
    if(screen==0)draw_start();
    else if(screen==1)draw_newproj();
    else draw_workspace();
}

/* ------------------------------------------------------------- compilation */
static unsigned char outbuf[0x84000];
static void put32le(unsigned char *p,u32 v){p[0]=(unsigned char)(v&255);p[1]=(unsigned char)((v>>8)&255);p[2]=(unsigned char)((v>>16)&255);p[3]=(unsigned char)((v>>24)&255);}
static void putmagic(unsigned char *p,const char *s){for(int i=0;i<8;i++)p[i]=(unsigned char)s[i];}
static int compile_project(void){
    if(!hasProject)return 0;
    char outPath[64];make_out(outPath,sizeof outPath);
    const char *tplPath=tplRuntime[projTpl];
    busy=1;
    set_status("正在编译…",0);
    set_logs("> 正在编译","  读取 SDK 运行时…",tplPath);
    busyPhase=0;draw_all();stk_commit();
    for(int f=1;f<8;f++){busyPhase=f;draw_busy_bar(f);stk_commit();stk_wait(2);}
    u32 len=0;
    if(stk_fs_read(tplPath,outbuf,0x80000,&len)<0 || len<4096){
        busy=0;set_status("编译失败：缺少运行时模板",1);
        set_logs("> 编译失败","  未找到运行时模板",tplPath);
        errActive=1;scopy(errMsg,"找不到运行时模板，请检查 /System/SDK。",sizeof errMsg);bottomTab=0;return 0;
    }
    u32 *h=(u32*)outbuf;
    if(h[0]!=0x31585453u || h[1]!=1u || h[2]!=0x04000000u || h[6]>0x80000u || h[5]>0x80000u){
        busy=0;set_status("编译失败：运行时模板格式无效",1);
        set_logs("> 编译失败","  运行时模板格式无效","  STX1 头校验未通过");
        errActive=1;scopy(errMsg,"运行时模板 STX1 头校验未通过。",sizeof errMsg);bottomTab=0;return 0;
    }
    u32 tplFile=h[6];if(tplFile<len)len=tplFile;if(len>0x80000u)len=0x80000u;
    for(u32 i=len;i<0x80000u;i++)outbuf[i]=0;
    u32 total=0x80000u+(u32)sizeof(SkBundle);
    SkBundle *bun=(SkBundle*)(outbuf+0x80000u);
    unsigned char *bb=(unsigned char*)bun;for(unsigned i=0;i<sizeof(SkBundle);i++)bb[i]=0;
    bun->magic=SK_BUNDLE_MAGIC;bun->version=1;bun->size=(u32)sizeof(SkBundle);
    bun->design.magic=SK_DESIGN_MAGIC;bun->design.version=1;
    bun->design.width=ds.width;bun->design.height=ds.height;bun->design.bg=0xffffff;
    bun->design.selected=0xffffffffu;bun->design.count=0;
    scopy(bun->design.title,projName,sizeof bun->design.title);
    bun->icon=appIcon;bun->admin=appAdmin?1u:0u;bun->manifest=1u;
    if(is_gui_tpl(projTpl)){
        sync_title();
        bun->design=ds;bun->design.selected=0xffffffffu;
        if(bun->design.count>SK_MAX_WIDGETS)bun->design.count=SK_MAX_WIDGETS;
        if(bun->design.width<64)bun->design.width=64;if(bun->design.height<64)bun->design.height=64;
        if(bun->design.width>1024)bun->design.width=1024;if(bun->design.height>600)bun->design.height=600;
    }
    /* Append the application manifest trailer (STKSIG01 header + STKEND01 footer,
       no signature records). The kernel reads req_priv for UAC and the reserved
       icon hint before the app creates its window. */
    u32 core=total;
    {unsigned char *tr=outbuf+core;for(unsigned i=0;i<56;i++)tr[i]=0;
     putmagic(tr,"STKSIG01");put32le(tr+8,1);put32le(tr+12,1);put32le(tr+16,0);
     put32le(tr+20,appAdmin?1u:0u);put32le(tr+24,core);put32le(tr+28,appIcon+1u);
     put32le(tr+40,56);putmagic(tr+48,"STKEND01");}
    total=core+56u;
    h[6]=core;h[7]=core;
    if(stk_fs_write(outPath,outbuf,total)<0){
        busy=0;set_status("编译失败：无法写入 D: 盘",1);
        set_logs("> 编译失败","  无法写入输出文件","  请确认 D: 个人盘已挂载");
        errActive=1;scopy(errMsg,"无法写入输出文件，请检查 D: 盘。",sizeof errMsg);bottomTab=0;return 0;
    }
    busy=0;errActive=0;built=1;
    {char l0[112],l1[112],l2[112];int n=0;
     l0[0]=0;sapp(l0,&n,"> 编译 ",112);sapp(l0,&n,projName,112);
     n=0;l1[0]=0;sapp(l1,&n,"  链接 statky.slib 1.0 · ",112);sapp(l1,&n,cfgName[cfgSel],112);sapp(l1,&n," / ",112);sapp(l1,&n,archName[archSel],112);
     n=0;l2[0]=0;sapp(l2,&n,"  编译成功: ",112);sapp(l2,&n,outPath,112);sapp(l2,&n," (",112);snum(l2,&n,total,112);sapp(l2,&n," B)",112);
     set_logs(l0,l1,l2);
     char st[96];n=0;st[0]=0;sapp(st,&n,"已编译 ",96);sapp(st,&n,outPath,96);
     set_status(st,0);}
    draw_all();stk_commit();
    return 1;
}
static void run_project(void){
    if(!hasProject)return;
    if(!compile_project())return;
    char outPath[64];make_out(outPath,sizeof outPath);
    int rc=stk_spawn(outPath,"");
    if(rc<0){
        set_status("运行失败：无法启动生成文件",1);
        set_logs("> 编译失败","  无法启动输出文件","  请确认 D: 盘与可执行映像有效");
        errActive=1;scopy(errMsg,"无法启动生成文件，请检查 D: 盘。",sizeof errMsg);bottomTab=0;return;
    }
    set_status(projTpl==2?"正在终端中运行项目":"正在运行项目",0);
    draw_all();stk_commit();
}

/* ------------------------------------------------------------ interaction */
static void add_widget_at(int type,int lx,int ly){
    if(!is_gui_tpl(projTpl) || mode!=0)return;
    if(lx<0)lx=0;if(ly<0)ly=0;
    int idx=stk_add_widget(&ds,(u32)type,lx,ly,0);
    if(idx>=0){
        char st[64];int n=0;st[0]=0;sapp(st,&n,"已添加 ",64);sapp(st,&n,tplTag[0][0],64); /* noop */
        set_status("已添加控件 · 可拖动调整位置",0);
    }
}
static void cycle_action(SkWidget *w){
    if(w->type!=SK_W_BUTTON)return;
    w->action=(w->action+1)%5;
    if(w->action==SK_ACT_NONE)w->action=SK_ACT_MESSAGE;
}
static void preview_press(int lx,int ly){
    int idx=stk_hit_widget(&ds,lx,ly);
    if(idx<0)return;
    SkWidget *w=&ds.w[idx];
    ds.selected=(u32)idx;
    if(w->type==SK_W_CHECK){w->flags^=SK_WF_CHECKED;w->value=(w->flags&SK_WF_CHECKED)?1:0;}
    else if(w->type==SK_W_SLIDER){
        int span=w->maxv-w->minv;if(span<1)span=100;
        int rel=lx-w->x-10,tw=w->w-20;if(tw<1)tw=1;if(rel<0)rel=0;if(rel>tw)rel=tw;
        w->value=w->minv+span*rel/tw;
    }else if(w->type==SK_W_BUTTON){
        if(w->action==SK_ACT_MESSAGE)stk_dialog(ds.title[0]?ds.title:projName,w->text[0]?w->text:"按钮事件已触发",0);
        else if(w->action==SK_ACT_INCREMENT){
            for(unsigned i=0;i<ds.count;i++)if(ds.w[i].type==SK_W_PROGRESS||ds.w[i].type==SK_W_SLIDER){
                int span=ds.w[i].maxv-ds.w[i].minv;if(span<1)span=100;
                ds.w[i].value+=span/10;if(ds.w[i].value>ds.w[i].maxv)ds.w[i].value=ds.w[i].minv;break;
            }
        }else if(w->action==SK_ACT_TOGGLE){w->flags^=SK_WF_CHECKED;w->value=w->value?0:1;}
        else if(w->action==SK_ACT_CLOSE){stk_dialog(ds.title[0]?ds.title:projName,"关闭事件（设计器中仅作预览）",0);}
    }
}

static void handle_press(int x,int y){
    if(screen==0){
        if(inr(x,y,640,118,288,108)){screen=1;editTarget=0;menuOpen=0;return;}
        if(inr(x,y,640,240,288,86)){if(hasProject){screen=2;mode=(is_gui_tpl(projTpl)?0:1);set_status("已打开工作区",0);}return;}
        if(inr(x,y,640,340,288,64)){stk_exit();return;}
        if(hasProject && inr(x,y,56,178,528,88)){screen=2;mode=(is_gui_tpl(projTpl)?0:1);return;}
        return;
    }
    if(screen==1){
        if(inr(x,y,SW-32-98,22,98,34)){screen=0;editTarget=0;return;}
        for(int i=0;i<4;i++){
            int col=i%2,row=i/2;
            int tx=364+col*280,ty=148+row*154;
            if(inr(x,y,tx,ty,264,140)){
                if(tplSel!=i){
                    int wasDefault=seq(projName,tplDefault[tplSel]) || !projName[0];
                    tplSel=i;
                    if(wasDefault)scopy(projName,tplDefault[i],sizeof projName);
                }
                return;
            }
        }
        if(inr(x,y,52,288,244,36)){editTarget=2;return;}
        editTarget=0;
        if(inr(x,y,658,460,108,36)){screen=0;return;}
        if(inr(x,y,780,460,128,36)){create_project(tplSel);return;}
        return;
    }
    /* workspace: modal manifest dialog captures all clicks */
    if(manifestOpen){
        int doneX=MF_X+MF_W-24-80,cancelX=doneX-10-76;
        if(inr(x,y,doneX,MF_Y+316,80,28)){manifestOpen=0;set_status(appAdmin?"应用清单已保存：需要管理员权限":"应用清单已保存：普通用户权限",0);return;}
        if(inr(x,y,cancelX,MF_Y+316,76,28)){manifestOpen=0;appIcon=mfCancelIcon;appAdmin=mfCancelAdmin;return;}
        int gx=MF_X+24,gy=MF_Y+90;
        for(int i=0;i<11;i++){
            int col=i%6,row=i/6,px=gx+col*56,py=gy+row*54;
            if(inr(x,y,px,py,48,48)){appIcon=mfIcons[i];return;}
        }
        if(inr(x,y,MF_X+24,MF_Y+244,MF_W-48,26)){appAdmin=!appAdmin;return;}
        return;
    }
    /* workspace: open dropdown menus first */
    if(dropOpen){
        int mx0=dropOpen==1?14:122;
        int mw=dropOpen==1?100:82;
        for(int i=0;i<2;i++){
            if(inr(x,y,mx0,66+i*30,mw,28)){
                int which=dropOpen;
                if(which==1)cfgSel=i;else archSel=i;
                dropOpen=0;
                set_status(which==1?"已切换生成配置":"已切换目标平台",0);
                return;
            }
        }
        dropOpen=0;
        return;
    }
    if(menuOpen==2){
        int y=MENU_H+6;
        if(inr(x,y,180,y,188,28)){menuOpen=0;manifestOpen=1;mfCancelIcon=appIcon;mfCancelAdmin=appAdmin;editTarget=0;return;}
        menuOpen=0;return;
    }
    if(menuOpen==1){
        for(int i=0;i<3;i++){
            int yy=MENU_H+6+i*32;
            if(inr(x,y,12,yy,192,28)){
                menuOpen=0;
                if(i==0){screen=1;editTarget=0;}
                else if(i==1){screen=0;editTarget=0;}
                else stk_exit();
                return;
            }
        }
        menuOpen=0;
        return;
    }
    /* menu bar */
    if(y<MENU_H){
        int idx=(x-14)/58;
        if(x>=14 && idx>=0 && idx<7){
            dropOpen=0;
            if(idx==0)menuOpen=(menuOpen==1?0:1);
            else if(idx==3)menuOpen=(menuOpen==2?0:2);
            else if(idx==4)compile_project();
            else if(idx==5)run_project();
            else if(idx==6)stk_dialog("关于 Statky Studio","Statky Studio 1.0\n原生 SDK IDE · statky.slib ABI 1.0",0);
            else set_status("该菜单在本版本中暂未启用",0);
        }
        return;
    }
    /* toolbar */
    if(inr(x,y,14,30,100,26)){dropOpen=(dropOpen==1?0:1);menuOpen=0;return;}
    if(inr(x,y,122,30,82,26)){dropOpen=(dropOpen==2?0:2);menuOpen=0;return;}
    if(inr(x,y,402,29,74,28)){compile_project();return;}
    if(inr(x,y,484,29,74,28)){run_project();return;}
    /* document tabs */
    if(inr(x,y,DOC_X,MAIN_Y,106,24)){mode=0;editTarget=0;return;}
    if(inr(x,y,118,MAIN_Y,94,24)){mode=1;editTarget=0;return;}
    if(inr(x,y,212,MAIN_Y,80,24)){mode=2;editTarget=0;if(is_gui_tpl(projTpl))set_status("预览：在画布上点击控件可交互，按 Esc 返回设计器",0);return;}
    /* bottom tabs */
    if(inr(x,y,DOC_X+8,BOT_Y+4,96,24)){bottomTab=0;return;}
    if(inr(x,y,DOC_X+112,BOT_Y+4,68,24)){bottomTab=1;return;}
    /* solution explorer tree */
    if(inr(x,y,RP_X,MAIN_Y,RP_W,EXP_H)){
        ExpRow rows[8];int rn=explorer_build(rows);int ry=MAIN_Y+31;
        for(int i=0;i<rn;i++){
            if(inr(x,y,RP_X+4,ry-1,RP_W-8,24)){
                int act=rows[i].action;
                if(act==1)expSrc=!expSrc;
                else if(act==3)expBuild=!expBuild;
                else if(act==2){mode=1;editTarget=0;}
                else if(rows[i].kind==0)set_status("解决方案根目录",0);
                editTarget=0;return;
            }
            ry+=24;
        }
        return;
    }
    /* properties interactions */
    if(inr(x,y,RP_X,PROP_Y,RP_W,PROP_H)){
        if(is_gui_tpl(projTpl) && mode==0 && ds.selected<ds.count){
            SkWidget *w=&ds.w[ds.selected];
            if(inr(x,y,PROP_X,PROP_Y+52,PROP_IN,30)){editTarget=1;return;}
            editTarget=0;
            for(int i=0;i<3;i++){
                int bx=PROP_X+i*(PROP_BW+PROP_BG);
                if(inr(x,y,bx,PROP_B1_Y,PROP_BW,24)){
                    if(i==0){if(w->w>20)w->w-=10;}
                    else if(i==1){if(w->w<(int)ds.width-4)w->w+=10;}
                    else {if(w->h<(int)ds.height-4)w->h+=10;}
                    return;
                }
            }
            {int ex=PROP_X+3*(PROP_BW+PROP_BG),dx=ex+56;
             if(inr(x,y,ex,PROP_B1_Y,52,24)){cycle_action(w);return;}
             if(inr(x,y,dx,PROP_B1_Y,52,24)){stk_delete_widget(&ds,(int)ds.selected);set_status("已删除控件",0);return;}}
            return;
        }
        if(inr(x,y,PROP_X,PROP_Y+128,132,28)){manifestOpen=1;mfCancelIcon=appIcon;mfCancelAdmin=appAdmin;return;}
        editTarget=0;return;
    }
    editTarget=0;
    {int cx0=DOC_X+DOC_W/2;
     if(!is_gui_tpl(projTpl) && inr(x,y,cx0-90,300,180,38) && mode!=1){mode=1;return;}}
    if(!is_gui_tpl(projTpl))return;
    if(mode==1)return;
    if(mode==2){
        if(inr(x,y,CX,CY,CW,CH)){preview_press(x-CX,y-CY);}
        return;
    }
    /* designer: compact tile toolbox drag source (scroll-aware) */
    if(x>=TOOL_X && x<TOOL_X+TOOL_COLS*TOOL_STEP && y>=TOOL_Y && y<TOOL_Y+TOOL_VIS_ROWS*TOOL_STEP){
        int vis=(CONTENT_B-TOOL_Y-4)/TOOL_STEP;
        int col=(x-TOOL_X)/TOOL_STEP,row=(y-TOOL_Y)/TOOL_STEP+toolScroll;
        int lx=(x-TOOL_X)%TOOL_STEP,ly=(y-TOOL_Y)%TOOL_STEP;
        int vrow=(y-TOOL_Y)/TOOL_STEP;
        if(vrow<vis && lx<TOOL_TILE && ly<TOOL_TILE){
            int i=row*TOOL_COLS+col;
            if(col<TOOL_COLS && i>=0 && i<TOOL_TYPES){
                dragType=i;dragOffX=TOOL_TILE/2;dragOffY=TOOL_TILE/2;dragX=x;dragY=y;moved=0;set_status("拖到画布中释放以创建控件",0);
            }
        }
        return;
    }
    if(inr(x,y,CX,CY,CW,CH)){
        int lx=x-CX,ly=y-CY;
        int idx=stk_hit_widget(&ds,lx,ly);
        ds.selected=(u32)(idx<0?0xffffffffu:(u32)idx);
        if(idx>=0){dragW=idx;dragOffX=lx-ds.w[idx].x;dragOffY=ly-ds.w[idx].y;moved=0;set_status("按住拖动可移动控件",0);}
    }
}

static void handle_drag(int x,int y){
    if(dragType>=0){if(x!=dragX || y!=dragY)moved=1;return;}
    if(dragW>=0 && dragW<(int)ds.count && moved && mode==0){
        SkWidget *w=&ds.w[dragW];
        int lx=x-dragOffX-CX,ly=y-dragOffY-CY;
        if(lx<0)lx=0;if(ly<0)ly=0;
        if(lx>(int)ds.width-w->w)lx=(int)ds.width-w->w;
        if(ly>(int)ds.height-w->h)ly=(int)ds.height-w->h;
        if(lx<0)lx=0;if(ly<0)ly=0;
        w->x=lx;w->y=ly;
    }
}
static void handle_release(int x,int y){
    if(screen!=2){dragType=-1;dragW=-1;moved=0;return;}
    if(dragType>=0){
        if(dragType<SK_W_TYPES && is_gui_tpl(projTpl) && mode==0 && inr(x,y,CX,CY,CW,CH)){
            int lx=x-CX-dragOffX,ly=y-CY-dragOffY;
            if(lx<0)lx=0;if(ly<0)ly=0;
            add_widget_at(dragType,lx,ly);
        }else if(!moved){
            int lx=ds.width/2-60,ly=ds.height/2-20;if(lx<0)lx=0;if(ly<0)ly=0;
            add_widget_at(dragType,lx,ly);
        }else set_status("已取消创建",0);
        dragType=-1;return;
    }
    if(dragW>=0){if(moved)set_status("已移动控件",0);dragW=-1;}
}
static void handle_key(unsigned e){
    if(manifestOpen){
        if(e==27){manifestOpen=0;appIcon=mfCancelIcon;appAdmin=mfCancelAdmin;}
        return;
    }
    if(editTarget==2){
        int n=slen(projName);
        if(e==8||e==127){if(n>0)projName[n-1]=0;}
        else if(e==10||e==13||e==27){editTarget=0;}
        else if(e>=32 && e<127 && n<(int)sizeof(projName)-1 &&
                ((e>='a'&&e<='z')||(e>='A'&&e<='Z')||(e>='0'&&e<='9')||e=='_')){
            projName[n++]=(char)e;projName[n]=0;
        }
        return;
    }
    if(editTarget==1 && ds.selected<ds.count){
        SkWidget *w=&ds.w[ds.selected];int n=slen(w->text);
        if(e==8||e==127){
            if(n>0){do{n--;}while(n>0 && (((u8)w->text[n]&0xC0)==0x80));w->text[n]=0;}
        }else if(e==10||e==13||e==27){editTarget=0;}
        else if(e>=32 && e<256 && n<SK_TEXT_MAX-1){w->text[n++]=(char)e;w->text[n]=0;}
        return;
    }
    if(editTarget){editTarget=0;return;}
    if(e==27){
        if(dropOpen){dropOpen=0;return;}
        if(menuOpen){menuOpen=0;return;}
        if(dragType>=0){dragType=-1;dragW=-1;return;}
        if(screen==2 && mode==2){mode=0;return;}
        if(screen==1){screen=0;return;}
        return;
    }
    if((e==127||e==8) && screen==2 && is_gui_tpl(projTpl) && mode==0 && ds.selected<ds.count){
        stk_delete_widget(&ds,(int)ds.selected);set_status("已删除控件",0);
    }
}

void app(void){
    projTpl=0;tplSel=0;hasProject=0;screen=0;editTarget=0;menuOpen=0;dropOpen=0;
    manifestOpen=0;appIcon=3;appAdmin=0;
    scopy(projName,tplDefault[0],sizeof projName);
    design_blank();
    set_logs("> Statky Studio 1.0 已启动","  选择“创建新项目”开始","  原生 SDK · statky.slib ABI 1.0");
    set_status("就绪",0);
    int wr=stk_window("Statky Studio",SW,SH,0);
    if(wr<0){stk_println("Studio: window failed");stk_exit();for(;;)stk_wait(0);}
    int dirty=1,lastX=-1,lastY=-1;unsigned lastHov=0;
    for(;;){
        unsigned e;
        while((e=stk_event_pop())){
            if(e&RESIZED)continue;
            if(e&WHEEL){
                if(screen==2 && mode==0 && mx>=DOC_X && mx<242 && my>=TOOL_Y && my<CONTENT_B){
                    int rows=(TOOL_TYPES+TOOL_COLS-1)/TOOL_COLS;
                    int vis=(CONTENT_B-TOOL_Y-4)/TOOL_STEP;
                    int maxs=rows-vis;if(maxs<0)maxs=0;
                    toolScroll+=(e&WHEEL_UP)?-1:1;
                    if(toolScroll<0)toolScroll=0;if(toolScroll>maxs)toolScroll=maxs;
                    dirty=1;
                }
                continue;
            }
            if(e&CLICK)continue;
            if(e<256){handle_key(e);dirty=1;}
        }
        int x=0,y=0,down=0;
        stk_pointer(&x,&y,&down);
        mx=x;my=y;md=down;
        if(x!=lastX || y!=lastY || down!=prevDown){
            unsigned hk=hovsig(x,y);
            if(hk!=lastHov){dirty=1;lastHov=hk;}
            lastX=x;lastY=y;
        }
        if(down && !prevDown){handle_press(x,y);dirty=1;}
        else if(down && prevDown){int wasDrag=(dragType>=0 || dragW>=0);handle_drag(x,y);if(wasDrag){dirty=1;prevDown=down;} }
        else if(!down && prevDown){handle_release(x,y);dirty=1;}
        prevDown=down;
        if(dirty){draw_all();stk_commit();dirty=0;lastHov=hovsig(mx,my);}
        stk_wait(2);
    }
}

