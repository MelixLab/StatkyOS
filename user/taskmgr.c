#include "ui.h"
static Stats st;
static u32 surface[TW*TH];
static unsigned history[4][180],last,frames,reads,traffic,peak=10;
static int view,metric,selected=-1;
static unsigned confirm;
static const int ids[]={0,4,1,3,2,5,6};
static int pausable(void){return selected==2 || selected==3;}
static const u32 colors[]={BLUE,0x8651db,0x008f86,0xd0742b};
static const char *names[]={"CPU","内存","显示合成","磁盘读取"};
static const char *units[]={"%"," MiB"," 帧/秒"," KiB/s"};
static const char *files[]={"Prism.exe","Pulse.exe","Memo.exe","Atlas.exe","Beacon.exe","Settings.exe","Tools.exe"};
static char gpu[80],gpu_sub[32];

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
static void gpu_text(void){
    gpu[0]=0;gpu_sub[0]=0;
    if(!st.gpuName[0]){put(gpu,0,"未识别显卡");put(gpu_sub,0,"未识别");return;}
    put(gpu_sub,0,st.gpuName);
    int n=put(gpu,0,st.gpuName);
    n=put(gpu,n,"   /   ");
    n=hex4(gpu,n,st.gpuVendor);
    gpu[n++]=':';gpu[n]=0;
    n=hex4(gpu,n,st.gpuDevice);
    n=put(gpu,n,"   /   ");
    if(st.gpuVramKB>=1024)putnum(gpu,n,st.gpuVramKB/1024," MiB");
    else putnum(gpu,n,st.gpuVramKB," KiB");
}

static void update(void){
    if(last && st.uptime-last<100)return;
    unsigned dt=st.uptime-last;
    if(!dt)return;
    for(int k=0;k<4;k++)for(int j=0;j<179;j++)history[k][j]=history[k][j+1];
    unsigned mem=0;
    for(int i=0;i<7;i++)if(st.proc[i].alive)mem+=st.proc[i].privateKB;
    history[0][179]=st.cpu;
    history[1][179]=(mem+512)/1024;
    history[2][179]=(st.frames-frames)*100/dt;
    history[3][179]=(st.sectors-reads)*50/dt;
    if(!last)history[2][179]=history[3][179]=0;
    frames=st.frames;reads=st.sectors;last=st.uptime;
    traffic=st.blits;
}
static void chart(int x,int y,int w,int h,int k,int large){
    unsigned high=k==0?100:k==1?64:k==2?60:1;
    for(int j=0;j<180;j++)if(history[k][j]>high)high=history[k][j];
    if(large){
        peak=high;
        for(int j=0;j<=5;j++)box(x,y+j*h/5,w,1,0,LINE);
        for(int j=0;j<=12;j++)box(x+j*(w-1)/12,y,1,h,0,LINE);
    }
    int prev=h;
    for(int i=0;i<w;i++){
        unsigned a=i*179/(w-1),b=(i*179)%(w-1);
        unsigned value=history[k][a]*(w-1-b)+history[k][a+(a<179)]*b;
        int v=h-(int)(value*(h-2)/((w-1)*high));
        for(int j=v+1;j<=h;j++)blend(x+i,y+j,colors[k],large?38-(j-v)*24/h:38);
        if(i){line(x+i-1,y+prev,x+i,y+v,colors[k]);if(large)line(x+i-1,y+prev-1,x+i,y+v-1,colors[k]);}
        prev=v;
    }
}
static void performance(void){
    gpu_text();
    box(213,54,1,TH-54,0,LINE);
    for(int k=0;k<4;k++){
        int y=71+k*84;
        if(metric==k){box(12,y,189,74,10,0xeef3ff);box(12,y+22,3,30,1,BLUE);}
        chart(26,y+18,62,36,k,0);
        label(100,y+12,names[k],INK,1);
        number(100,y+39,history[k][179],units[k],DIM,0);
    }
    label(26,423,"Statky OS  0.4",DIM,0);
    int k=metric;
    label(244,76,names[k],INK,3);
    const char *sub[]={"QEMU Virtual CPU  /  x86","活跃进程私有映射","","IDE  /  Statky.img"};
    label(623,87,k==2?gpu_sub:sub[k],DIM,0);
    const char *what[]={"处理器使用率","已映射内存","每秒提交帧数","读取速率"};
    label(245,130,what[k],DIM,0);
    chart(246,162,565,158,k,1);
    number(743,130,peak,units[k],DIM,0);
    label(244,327,"180 秒",DIM,0);label(794,327,"0",DIM,0);
    const char *a[]={"使用率","私有映射","刷新速率","当前读取"};
    const char *b[]={"进程","虚拟机内存","累计提交","累计读取"};
    const char *c[]={"运行时间","共享窗口缓冲区","像素传输总量","磁盘容量"};
    label(245,370,a[k],DIM,0);label(428,370,b[k],DIM,0);label(611,370,c[k],DIM,0);
    number(245,397,history[k][179],units[k],INK,2);
    if(k==0){
        number(428,397,st.proc[0].alive+st.proc[1].alive+st.proc[2].alive+st.proc[3].alive+st.proc[4].alive+st.proc[5].alive+st.proc[6].alive,"",INK,2);
        unsigned t=st.uptime/100;
        char clock[]="00:00:00";
        for(int i=7;i>=0;i-=3){clock[i]='0'+t%10;clock[i-1]='0'+t/10%6;t/=60;}
        label(611,397,clock,INK,2);
    }else if(k==1){
        number(428,397,(st.memTotalKB?st.memTotalKB:64*1024)/1024," MiB",INK,2);
        label(611,397,"12 MiB",INK,2);
    }else if(k==2){
        number(428,397,st.frames," 帧",INK,2);number(611,397,traffic/1024," MP",INK,2);
    }else{
        number(428,397,st.sectors/2," KiB",INK,2);label(611,397,"16 MiB",INK,2);
    }
}
static void processes(void){
    const int pos[]={28,89,288,390,494,570,699};
    const char *cols[]={"PID","进程名称","类别","状态","CPU","私有内存","调度次数"};
    for(int i=0;i<7;i++)label(pos[i],64,cols[i],DIM,0);

    for(int j=0;j<7;j++){
        int i=ids[j],y=93+j*33;
        Process *p=st.proc+i;
        box(24,y,796,1,0,LINE);
        if(i==selected){
            box(24,y+1,796,32,7,0xeaf2ff);
            box(24,y+5,3,22,1,BLUE);
        }
        number(30,y+6,i,"",INK,1);icon(89,y+4,i==4?6:i==5?8:i==6?9:i,24);
        label(124,y+6,files[i],INK,1);
        label(288,y+7,i==0||i==4?"系统":"应用",i==0||i==4?BLUE:DIM,0);
        label(390,y+7,!p->alive?"已结束":p->paused?"已暂停":st.late&(1u<<i)?"无响应":"运行中",p->alive&&!p->paused?GREEN:DIM,0);
        number(494,y+7,p->alive?p->cpu:0,"%",INK,0);
        number(570,y+7,p->alive?p->privateKB:0," KiB",INK,0);
        number(699,y+7,p->runs,"",INK,0);
    }
    box(24,329,796,1,0,LINE);
    if(selected<0)label(28,371,"选中一个进程以管理它",DIM,0);
    else{
        icon(28,368,selected==4?6:selected==5?8:selected==6?9:selected,24);
        int end=label(66,370,files[selected],INK,1);
        const char *roles[]={"桌面合成与输入","活动监视器","临时便笺","文件管理器","故障监测与自动恢复","系统设置与分辨率","计算器与时钟"};
        label(end+20,372,roles[selected],DIM,0);
        char cb[64];int cn=put(cb,0,"权限: ");
        unsigned cp=st.proc[selected].caps;
        if(cp&1u)cn=put(cb,cn,"显示 ");
        if(cp&2u)cn=put(cb,cn,"输入 ");
        if(cp&4u)cn=put(cb,cn,"窗口 ");
        if(cp&8u)cn=put(cb,cn,"管理 ");
        if(cp&16u)cn=put(cb,cn,"文件 ");
        if(cp&32u)cn=put(cb,cn,"监控 ");
        if(cp&64u)cn=put(cb,cn,"模式 ");
        if(cp&128u)cn=put(cb,cn,"电源 ");
        if(cn==7)cn=put(cb,cn,"无");
        label(390,372,cb,BLUE,0);
    }
    number(label(28,423,"内核空闲  ",DIM,0),423,st.idleCPU,"%",INK,0);
    number(label(220,423,"空闲唤醒  ",DIM,0),423,st.idleRuns,"",INK,0);
    number(label(465,423,"自动恢复  ",DIM,0),423,st.recoveries," 次",INK,0);
    if(st.recoveries)label(668,423,files[st.lastRecovery],BLUE,0);
    if(selected<0)return;
    Process *p=st.proc+selected;
    if(p->alive){
        if(pausable()){
            box(577,363,108,40,9,0xeff3f9);
            label(601,372,p->paused?"恢复进程":"暂停进程",INK,0);
        }
        box(698,363,118,40,9,0xffedef);
        label(726,372,"结束进程",0xc32943,0);
    }else{box(698,363,118,40,9,BLUE);label(726,372,"启动进程",WHITE,0);}
    if(!confirm)return;
    int critical=selected==0 || selected==4;
    const char *risk[]={
        st.proc[4].alive?"桌面和输入将中断，守护进程会尝试恢复。":"守护进程已停止，桌面和输入将无法自动恢复。",
        "活动监视器将关闭。点击底部图标可以重新启动。",
        "便笺中的全部内容将丢失，无法撤销。",
        "正在编辑的文档将关闭，未保存的修改会丢失。",
        "自动恢复将停用。其他进程发生故障时将无法自动重启。",
        "设置应用将关闭，正在进行的显示调整会中断。",
        "工具应用将关闭，未保存的计算过程会丢失。"};
    for(int j=0;j<TW*TH;j++)surface[j]=mix(surface[j],INK,45);
    box(146,104,552,252,17,0xc7d2e5);
    box(147,105,550,249,16,WHITE);
    icon(175,128,selected==4?6:selected==5?8:selected==6?9:selected,36);
    int x=label(222,134,critical?"结束系统进程  ":"结束进程  ",INK,2);
    label(x,134,files[selected],INK,2);
    label(176,188,risk[selected],INK,0);
    if(critical)label(176,225,"警告：结束系统进程可能导致系统不稳定或蓝屏。",0xb62640,1);
    box(414,286,112,42,9,0xeff3f9);label(454,296,"取消",INK,1);
    box(540,286,128,42,9,0xbf2644);label(572,296,"确认结束",WHITE,1);
}
static void system_info(void){
    gpu_text();
    const char *lhs[]={"内核","窗口合成器","显示驱动","图形处理器","输入驱动","进程隔离测试","网络"};
    char disp[80];
    int dn=put(disp,0,"Canvas.sys   /   ");
    dn=putnum(disp,dn,st.screenW?st.screenW:WIDTH," × ");
    putnum(disp,dn,st.screenH?st.screenH:HEIGHT,"   /   32 位");
    const char *rhs[]={"Statky 0.4   /   x86   /   BIOS","Prism.exe   /   CPU 软件合成","","",
        st.absolute?"Pointer.sys   /   绝对坐标":"Pointer.sys   /   PS/2 相对坐标",st.checks==7?"3 / 3  已通过":"未全部通过","未启用"};
    for(int i=0;i<7;i++){
        int y=72+i*50;
        label(30,y,lhs[i],DIM,1);label(250,y,i==2?disp:i==3?gpu:rhs[i],INK,1);box(30,y+38,780,1,0,LINE);
    }
    if(!st.gpuName[0])label(30,425,"未识别到受支持的显卡。",DIM,0);
    else if(st.gpuResize)label(30,425,"已识别显卡，可在设置中调整分辨率，像素仍由 CPU 绘制。",DIM,0);
    else label(30,425,"已识别显卡，显示合成页统计软件渲染负载。",DIM,0);
}
void app(void){
    target(surface,TW,TH);
    for(;;){
        call(QUERY,(u32)&st);
        if(confirm && (!st.proc[selected].alive || confirm!=st.proc[selected].instance))confirm=0;
        unsigned e;
        while((e=call(EVENT,0))){
            if(!(e&CLICK))continue;
            int x=e&4095,y=(e>>12)&4095;
            if(confirm){
                if(hit(x,y,540,286,128,42)){
                    call(CONTROL,ACTION(selected,STOP)|(confirm<<16));
                    call(QUERY,(u32)&st);
                    confirm=0;
                }else if(hit(x,y,414,286,112,42))confirm=0;
                continue;
            }
            if(y<54 && x>=18 && x<306){view=(x-18)/96;confirm=0;}
            else if(!view && hit(x,y,12,71,189,336))metric=(y-71)/84;
            else if(view==1){
                if(hit(x,y,24,93,796,235)){int idx=(y-93)/33;if(idx<0)idx=0;if(idx>6)idx=6;selected=ids[idx];}
                else if(selected>=0){
                    Process *p=st.proc+selected;
                    if(hit(x,y,577,363,108,40) && p->alive && pausable())
                        call(CONTROL,ACTION(selected,p->paused?RESUME:PAUSE)|(p->instance<<16));
                    else if(hit(x,y,698,363,118,40)){
                        if(!p->alive)call(CONTROL,ACTION(selected,START));
                        else confirm=p->instance;
                    }
                }
                call(QUERY,(u32)&st);
            }
        }
        update();
        box(0,0,TW,TH,0,WHITE);
        box(0,53,TW,1,0,LINE);
        const char *tabs[]={"性能","进程","系统"};
        for(int i=0;i<3;i++){
            label(49+i*96,14,tabs[i],i==view?BLUE:DIM,1);
            if(i==view)box(45+i*96,50,42,3,1,BLUE);
        }
        box(715,22,7,7,3,GREEN);label(730,14,"实时更新",DIM,0);
        if(!view)performance();else if(view==1)processes();else system_info();
        call(COMMIT,(u32)surface);call(WAIT,0);
    }
}


