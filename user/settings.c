#include "ui.h"
static Stats st;
static u32 surface[SW*SH];
static int view;
static Config cfg;
static int pinEdit,pinLen;
static char pinBuf[8];
static const unsigned modes[4][2]={{1024,768},{1152,720},{1280,720},{1280,800}};
static const char *ratios[4]={"4:3","16:10","16:9","16:10"};
static const unsigned lockVals[]={0,30,60,120,300};
static const char *lockNames[]={"关闭","30 秒","60 秒","120 秒","300 秒"};
static void center_text(int cx,int y,const char *s,u32 c,int size){
    int w=0;for(const char *p=s;*p;p++){u8 ch=(u8)*p;if((ch&0xc0)==0x80)continue;w+=ch>=0x80?16:8;}
    label(cx-w/2,y,s,c,size);
}
static void save_cfg(void){cfg.cmd=1;call(CONFIG,(u32)&cfg);}

static int put(char *d,int n,const char *s){
    while(*s && n<78)d[n++]=*s++;
    d[n]=0;return n;
}
static int putnum(char *d,int n,unsigned v,const char *unit){
    char b[12];int k=11;b[k]=0;
    do{b[--k]='0'+v%10;v/=10;}while(v);
    return put(d,put(d,n,b+k),unit);
}
static int hex4(char *d,int n,unsigned v){
    const char *h="0123456789ABCDEF";
    for(int i=12;i>=0;i-=4)d[n++]=h[(v>>i)&15];
    d[n]=0;return n;
}
static int res_text(char *d,unsigned w,unsigned h){
    int n=putnum(d,0,w," × ");
    return putnum(d,n,h,"");
}
static void gpu_full(char *d){
    if(!st.gpuName[0]){put(d,0,"未识别显卡");return;}
    int n=put(d,0,st.gpuName);
    n=put(d,n,"   /   ");
    n=hex4(d,n,st.gpuVendor);
    d[n++]=':';d[n]=0;
    n=hex4(d,n,st.gpuDevice);
    n=put(d,n,"   /   ");
    if(st.gpuVramKB>=1024)putnum(d,n,st.gpuVramKB/1024," MiB");
    else putnum(d,n,st.gpuVramKB," KiB");
}
static void tabs(void){
    const char *t[]={"显示","个性化","关于"};
    for(int i=0;i<3;i++){
        label(36+i*96,14,t[i],i==view?BLUE:DIM,1);
        if(i==view)box(32+i*96,50,42,3,1,BLUE);
    }
    box(0,53,SW,1,0,LINE);
    box(SW-118,22,7,7,3,GREEN);label(SW-103,14,"实时更新",DIM,0);
}
static void display_page(void){
    char res[20],full[80],info[24];
    res_text(res,st.screenW?st.screenW:WIDTH,st.screenH?st.screenH:HEIGHT);
    gpu_full(full);
    box(26,78,250,300,16,0xf4f7fd);
    icon(44,96,8,36);
    label(92,100,"图形处理器",DIM,0);
    label(92,122,st.gpuName[0]?st.gpuName:"未识别",INK,1);
    box(44,158,214,1,0,LINE);
    label(44,172,"厂商 / 设备",DIM,0);
    if(st.gpuName[0]){
        int n=hex4(info,0,st.gpuVendor);info[n++]=':';info[n]=0;hex4(info,n,st.gpuDevice);
    }else put(info,0,"--");
    label(152,172,info,INK,0);
    label(44,200,"显存",DIM,0);
    if(st.gpuVramKB>=1024)putnum(info,0,st.gpuVramKB/1024," MiB");
    else putnum(info,0,st.gpuVramKB," KiB");
    label(152,200,info,INK,0);
    label(44,228,"加速",DIM,0);
    label(152,228,st.gpuAccel?"SVGA 命令队列":"线性帧缓冲",INK,0);
    label(44,256,"当前分辨率",DIM,0);
    label(152,256,res,INK,0);
    label(44,284,"驱动",DIM,0);
    label(152,284,"Canvas.sys",INK,0);
    label(44,312,"调整分辨率",DIM,0);
    label(152,312,st.gpuResize?"可用":"不可用",st.gpuResize?GREEN:DIM,0);

    label(300,84,"分辨率",INK,2);
    label(300,118,"选择显示输出尺寸，切换后桌面自动重排",DIM,0);
    for(int k=0;k<4;k++){
        int y=150+k*58;
        int cur=st.screenW==modes[k][0] && st.screenH==modes[k][1];
        box(300,y,394,50,12,cur?0xeef3ff:0xf6f8fc);
        if(cur)box(300,y+10,3,30,1,BLUE);
        char r[20];res_text(r,modes[k][0],modes[k][1]);
        label(320,y+8,r,cur?BLUE:INK,1);
        label(320,y+28,ratios[k],DIM,0);
        if(cur)label(646,y+15,"当前",BLUE,0);
    }
    if(!st.gpuResize)label(300,404,"当前显示驱动不支持在线切换分辨率。",0xb62640,0);
    else label(300,404,"点击分辨率即可立即应用。",DIM,0);
}
static void personal_page(void){
    box(28,74,664,104,16,0xf4f7fd);
    label(48,90,"壁纸主题",INK,1);
    const char *themes[]={"经典","青绿"};
    for(int k=0;k<2;k++){
        int x=48+k*122,y=118;
        int on=cfg.theme==(unsigned)k;
        box(x,y,110,40,11,on?BLUE:0xffffff);
        center_text(x+55,y+11,themes[k],on?WHITE:INK,1);
    }
    box(28,192,664,104,16,0xf4f7fd);
    label(48,208,"自动锁屏",INK,1);
    for(int k=0;k<5;k++){
        int x=48+k*112,y=236;
        int on=cfg.autoLock==lockVals[k];
        box(x,y,100,40,11,on?BLUE:0xffffff);
        center_text(x+50,y+11,lockNames[k],on?WHITE:INK,0);
    }
    box(28,310,664,132,16,0xf4f7fd);
    label(48,326,"锁屏 PIN",INK,1);
    char stbuf[40];
    if(cfg.pin){put(stbuf,0,"已设置 4 位 PIN");}
    else put(stbuf,0,"未设置 PIN");
    label(180,326,stbuf,DIM,0);
    box(48,362,120,40,11,0xffffff);
    center_text(108,373,"修改 PIN",INK,0);
    box(180,362,120,40,11,0xffffff);
    center_text(240,373,"清除 PIN",INK,0);
    box(340,362,220,40,11,pinEdit?0xeef3ff:0xffffff);
    if(pinEdit){
        char show[8];int n=0;
        for(int i=0;i<pinLen;i++)show[n++]='*';
        show[n]=0;
        label(356,373,show[0]?show:"输入 4 位数字",BLUE,1);
    }else label(356,373,"点击修改 PIN",DIM,0);
    label(48,412,pinEdit?"输入 4 位数字后按回车保存，Esc 取消":"PIN 用于解锁锁屏界面，0 位表示直接解锁",DIM,0);
}
static void about_page(void){
    char res[20],full[80],disp[80];
    res_text(res,st.screenW?st.screenW:WIDTH,st.screenH?st.screenH:HEIGHT);
    gpu_full(full);
    int n=put(disp,0,"Canvas.sys   /   ");
    n=put(disp,n,res);
    put(disp,n,"   /   32 位");
    const char *lhs[]={"内核","窗口合成器","显示驱动","图形处理器","输入驱动","进程隔离测试","网络"};
    const char *rhs[]={"Statky 0.4   /   x86   /   BIOS","Prism.exe   /   动态布局","",
        full,st.absolute?"Pointer.sys   /   绝对坐标":"Pointer.sys   /   PS/2 相对坐标",
        st.checks==7?"3 / 3  已通过":"未全部通过","未启用"};
    for(int i=0;i<7;i++){
        int y=70+i*46;
        label(32,y,lhs[i],DIM,1);
        label(240,y,i==2?disp:rhs[i],INK,1);
        box(32,y+36,656,1,0,LINE);
    }
    label(32,418,"Statky 设置   0.4   /   显示与系统",DIM,0);
}
static void paint(void){
    box(0,0,SW,SH,0,WHITE);
    tabs();
    if(!view)display_page();else if(view==1)personal_page();else about_page();
}
void app(void){
    target(surface,SW,SH);
    for(;;){
        call(QUERY,(u32)&st);
        call(CONFIG,(u32)&cfg);
        unsigned e;
        while((e=call(EVENT,0))){
            if(!(e&CLICK)){
                if(view==1 && pinEdit){
                    int k=e&255;
                    if(k>='0'&&k<='9'&&pinLen<4){pinBuf[pinLen++]=(char)k;pinBuf[pinLen]=0;}
                    else if(k==8&&pinLen){pinLen--;pinBuf[pinLen]=0;}
                    else if(k==10&&pinLen==4){
                        unsigned v=0;for(int i=0;i<4;i++)v=v*10+(unsigned)(pinBuf[i]-'0');
                        cfg.pin=v;save_cfg();pinEdit=0;pinLen=0;
                    }else if(k==27){pinEdit=0;pinLen=0;}
                }
                continue;
            }
            int x=e&4095,y=(e>>12)&4095;
            if(y<54 && x>=18 && x<306){
                view=(x-18)/96;if(view>2)view=2;
                pinEdit=0;pinLen=0;
                continue;
            }
            if(view==0 && st.gpuResize){
                for(int k=0;k<4;k++) if(hit(x,y,300,150+k*58,394,50)){
                    unsigned w=modes[k][0],h=modes[k][1];
                    if(st.screenW!=w || st.screenH!=h){
                        call(SETMODE,w|(h<<16));
                        call(QUERY,(u32)&st);
                    }
                }
            }else if(view==1){
                for(int k=0;k<2;k++)if(hit(x,y,48+k*122,118,110,40)){
                    cfg.theme=(unsigned)k;save_cfg();
                }
                for(int k=0;k<5;k++)if(hit(x,y,48+k*112,236,100,40)){
                    cfg.autoLock=lockVals[k];save_cfg();
                }
                if(hit(x,y,48,362,120,40)){pinEdit=1;pinLen=0;pinBuf[0]=0;}
                else if(hit(x,y,180,362,120,40)){cfg.pin=0;save_cfg();pinEdit=0;pinLen=0;}
                else if(hit(x,y,340,362,220,40)){pinEdit=1;pinLen=0;pinBuf[0]=0;}
            }
        }
        paint();
        call(COMMIT,(u32)surface);call(WAIT,0);
    }
}
