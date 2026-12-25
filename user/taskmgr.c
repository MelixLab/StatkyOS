#include "ui.h"
// Pulse 0.5: Windows-style task manager (processes + performance).
static Stats st;
static u32 surface[TW*TH];
static unsigned history[6][60],last,frames,reads,traffic,peak=10;
static int view,metric,selected=-1;
static unsigned confirm;
static int pausable(void){return selected==2 || selected==3;}
static const u32 colors[]={BLUE,0x8651db,0x008f86,0xd0742b,0x2b8fd0,0xc2577a};
static const char *names[]={"CPU","内存","显示合成","磁盘读取","GPU"};
static const char *units[]={"%"," MiB"," 帧/秒"," KiB/s"};
static const char *files[]={"Dwm.exe","Pulse.exe","Memo.exe","Atlas.exe","Beacon.exe","Settings.exe","Tools.exe","Viewer.exe","Desktop.exe","测试","Terminal.exe"};
static char gpu_sub[32];

static int put(char *d,int n,const char *s){
    while(*s && n<78)d[n++]=*s++;
    d[n]=0;return n;
}
static int putnum(char *d,int n,unsigned v,const char *unit){
    char b[12];int k=11;b[k]=0;
    do{b[--k]='0'+v%10;v/=10;}while(v);
    return put(d,put(d,n,b+k),unit);
}
static int mtext(const char *s,int size){
    const int sizes[]={14,16,22,30};
    int count=*(const int*)font,w=sizes[size]+4,h=w+4,x=0;
    const u8 *start=font+4+count*2;
    for(int i=0;i<size;i++)start+=count*(1+(sizes[i]+4)*(sizes[i]+8)/2);
    while(*s){
        const u8 *p=start+glyph(&s)*(1+w*h/2);
        x+=*p++;
    }
    return x;
}
static int rlabel(int right,int y,const char *s,u32 c,int size){
    return label(right-mtext(s,size),y,s,c,size);
}
// Centered text inside a horizontal span.
static void clabel(int x,int w,int y,const char *s,u32 c,int size){
    label(x+(w-mtext(s,size))/2,y,s,c,size);
}
static void button(int x,int y,int w,int h,const char *s,u32 fill,u32 fg){
    box(x,y,w,h,5,fill);
    clabel(x,w,y+h/2-12,s,fg,1);
}
// Tenths of MiB with one decimal place, e.g. "32.4 MiB".
static int num1(int x,int y,unsigned tenths,const char *unit,u32 c,int size){
    char buf[16];
    int n=putnum(buf,0,tenths/10,".");
    putnum(buf,n,tenths%10,unit);
    return label(x,y,buf,c,size);
}
static void update(void){
    if(last && st.uptime-last<100)return;
    unsigned dt=st.uptime-last;
    if(!dt)return;
    for(int k=0;k<6;k++)for(int j=0;j<59;j++)history[k][j]=history[k][j+1];
    // Registered memory in use (kernel + framebuffers + live task slabs),
    // stored in tenths of MiB so the chart and labels share one unit.
    history[0][59]=st.cpu;
    history[1][59]=(st.memUsedKB*10+512)/1024;
    history[2][59]=(st.frames-frames)*100/dt;
    history[3][59]=(st.sectors-reads)*50/dt;
    // Total GPU occupancy: 3D plus Copy, capped at 100%.
    {
        unsigned g=st.gpu3d+st.gpuCopy;
        if(g>100)g=100;
        history[4][59]=st.gpuAccel?g:0;
    }
    history[5][59]=st.gpuCopy;
    if(!last)history[2][59]=history[3][59]=0;
    frames=st.frames;reads=st.sectors;last=st.uptime;
    traffic=st.blits;
}
static void chart(int x,int y,int w,int h,int k,int large){
    // Memory history is stored in tenths of MiB, so its full scale is 640.
    unsigned high=k==0?100:k==1?640:k==2?60:k==3?1:100;
    for(int j=0;j<60;j++)if(history[k][j]>high)high=history[k][j];
    if(large){
        peak=high;
        for(int j=0;j<=5;j++)box(x,y+j*h/5,w,1,0,LINE);
        for(int j=0;j<=12;j++)box(x+j*(w-1)/12,y,1,h,0,LINE);
    }
    int prev=h;
    for(int i=0;i<w;i++){
        unsigned a=i*59/(w-1),b=(i*59)%(w-1);
        unsigned value=history[k][a]*(w-1-b)+history[k][a+(a<59)]*b;
        int v=h-(int)(value*(h-2)/((w-1)*high));
        for(int j=v+1;j<=h;j++)blend(x+i,y+j,colors[k],large?38-(j-v)*24/h:38);
        if(i){line(x+i-1,y+prev,x+i,y+v,colors[k]);if(large)line(x+i-1,y+prev-1,x+i,y+v-1,colors[k]);}
        prev=v;
    }
}
static void gpu_chart(int x,int y,int w,int h){
    // Shared 0..100% scale, with the 3D load filled and Copy overlaid as a line.
    unsigned high=100;
    for(int j=0;j<=5;j++)box(x,y+j*h/5,w,1,0,LINE);
    for(int j=0;j<=12;j++)box(x+j*(w-1)/12,y,1,h,0,LINE);
    int prev=h,prevC=h;
    for(int i=0;i<w;i++){
        unsigned a=i*59/(w-1),b=(i*59)%(w-1);
        unsigned v3=history[4][a]*(w-1-b)+history[4][a+(a<59)]*b;
        unsigned vc=history[5][a]*(w-1-b)+history[5][a+(a<59)]*b;
        int v=h-(int)(v3*(h-2)/((w-1)*high));
        int c=h-(int)(vc*(h-2)/((w-1)*high));
        for(int j=v+1;j<=h;j++)blend(x+i,y+j,colors[4],38-(j-v)*24/h);
        if(i){
            line(x+i-1,y+prev,x+i,y+v,colors[4]);
            line(x+i-1,y+prev-1,x+i,y+v-1,colors[4]);
            line(x+i-1,y+prevC,x+i,y+c,colors[5]);
        }
        prev=v;prevC=c;
    }
}
static void gpu_meter(int x,int y,int w,const char *title,unsigned usedKB,unsigned totalKB,u32 c){
    label(x,y,title,DIM,0);
    char buf[40];int n=putnum(buf,0,usedKB/1024," MiB");
    n=put(buf,n," / ");putnum(buf,n,totalKB/1024," MiB");
    int tw=mtext(buf,0);label(x+w-tw,y,buf,INK,0);
    box(x,y+20,w,8,4,0xdce5f3);
    if(totalKB && usedKB){
        unsigned f=usedKB>=totalKB?w:usedKB*w/totalKB;
        if(f<1)f=1;
        box(x,y+20,(int)f,8,4,c);
    }
}
static void gpu_stats(void){
    label(244,76,"GPU",INK,3);
    rlabel(811,87,st.gpuName[0]?st.gpuName:"未识别显卡",DIM,0);
    label(245,130,"引擎使用率",DIM,0);
    // Legend right-aligned on the chart header line.
    box(690,135,10,10,3,colors[4]);label(706,131,"3D",DIM,0);
    box(748,135,10,10,3,colors[5]);label(764,131,"Copy",DIM,0);
    gpu_chart(246,162,565,128);
    label(244,298,"60 秒",DIM,0);label(800,298,"0",DIM,0);
    // Three stat columns matching the other performance pages.
    label(245,328,"3D 引擎",DIM,0);label(428,328,"Copy 引擎",DIM,0);label(611,328,"驱动",DIM,0);
    number(245,354,st.gpuAccel?st.gpu3d:0,"%",INK,2);
    number(428,354,st.gpuAccel?st.gpuCopy:0,"%",INK,2);
    label(611,365,st.gpuAccel?"SVGA 命令队列":"线性帧缓冲",INK,1);
    // Dedicated VRAM and the shared-memory fallback; both meters stay inside
    // the 245..811 content column.
    gpu_meter(245,404,270,"专用显存",st.gpuVramUsedKB,st.gpuVramKB,BLUE);
    gpu_meter(545,404,266,"共享显存",st.gpuSharedUsedKB,st.gpuSharedTotalKB,0x8651db);
}
static void performance(void){
    gpu_sub[0]=0;put(gpu_sub,0,st.gpuName[0]?st.gpuName:"未识别显卡");

    box(15,98,181,1,0,LINE);
    for(int k=0;k<5;k++){
        int y=109+k*62;
        if(metric==k){box(12,y,189,54,5,0xe3e8ef);box(12,y+15,3,24,1,BLUE);}
        chart(26,y+12,62,32,k,0);
        label(100,y+10,names[k],INK,1);
        if(k==1)num1(100,y+32,history[k][59],units[k],DIM,0);
        else if(k==4)number(100,y+32,history[k][59],"%",DIM,0);
        else number(100,y+32,history[k][59],units[k],DIM,0);
    }
    
    int k=metric;
    if(k==4){gpu_stats();return;}
    label(244,76,names[k],INK,3);
    const char *sub[]={"QEMU Virtual CPU  /  x86","物理内存使用量","","IDE  /  Statky.img"};
    rlabel(811,87,k==2?gpu_sub:sub[k],DIM,0);
    const char *what[]={"处理器使用率","正在使用","每秒提交帧数","读取速率"};
    int wx=label(245,130,what[k],DIM,0);
    if(k==1){
        unsigned tot=(st.memTotalKB?st.memTotalKB:64*1024)*10/1024;
        unsigned pct=tot?(st.memUsedKB*1000/(st.memTotalKB?st.memTotalKB:64*1024)):0;
        char pb[40];int p=put(pb,0,"   ·   ");
        p=putnum(pb,p,pct/10,".");
        p=putnum(pb,p,pct%10,"%");
        p=put(pb,p,"  /  共 ");
        putnum(pb,p,(st.memTotalKB?st.memTotalKB:64*1024)/1024," MiB");
        label(wx,130,pb,DIM,0);
    }
    chart(246,162,565,158,k,1);
    if(k==1)num1(760,130,peak,units[k],DIM,0);
    else number(743,130,peak,units[k],DIM,0);
    label(244,327,"60 秒",DIM,0);label(800,327,"0",DIM,0);
    const char *a[]={"使用率","正在使用","刷新速率","当前读取"};
    const char *b[]={"进程","物理内存","累计提交","累计读取"};
    const char *c[]={"运行时间","显示缓冲区","像素传输总量","磁盘容量"};
    label(245,370,a[k],DIM,0);label(428,370,b[k],DIM,0);label(611,370,c[k],DIM,0);
    if(k==1)num1(245,397,history[k][59],units[k],INK,2);
    else if(k==0)num1(245,397,history[k][59]*10,"%",INK,2);
    else number(245,397,history[k][59],units[k],INK,2);
    if(k==0){
        int alive=0;
        for(int i=0;i<11;i++)if(i!=9)alive+=!!st.proc[i].alive;
        number(428,397,alive,"",INK,2);
        unsigned t=st.uptime/100;
        char clock[]="00:00:00";
        for(int i=7;i>=0;i-=3){clock[i]='0'+t%10;clock[i-1]='0'+t/10%6;t/=60;}
        label(611,397,clock,INK,2);
    }else if(k==1){
        unsigned total=(st.memTotalKB?st.memTotalKB:64*1024)*10/1024;
        num1(428,397,total," MiB",INK,2);
        num1(611,397,(unsigned)(4*SIZE/1024)*10/1024," MiB",INK,2);
    }else if(k==2){
        number(428,397,st.frames," 帧",INK,2);number(611,397,traffic/1024," MP",INK,2);
    }else{
        number(428,397,st.sectors/2," KiB",INK,2);label(611,397,"16 MiB",INK,2);
    }
}
enum { ROW_H=34, GROUP_H=26, FIRST_Y=102 };
static void row(int i,int y){
    Process *p=st.proc+i;
    int sel=i==selected;
    if(sel)box(214,y,630,ROW_H,0,ACTIVE);
    unsigned cpu=p->alive?p->cpu:0;if(cpu>100)cpu=100;
    unsigned mem=p->alive?p->privateKB:0;
    u32 base=sel?0xcde6fc:0xf0f8ff;
    box(580,y,112,ROW_H,0,mix(base,0x55b4ff,cpu*2));
    box(693,y,130,ROW_H,0,mix(base,0x55b4ff,clamp(mem/42,0,190)));
    if(sel)box(214,y+7,3,20,1,BLUE);
                    icon(238,y+5,i==4?6:i==5?8:i==6?9:i==7?5:i==8?3:i,24);
    int ex=label(270,y+6,files[i],INK,0);
    if(p->compat)label(ex+8,y+8,"兼容模式",DIM,0);
    if(p->paused)label(460,y+6,"已暂停",DIM,0);
    char buf[16];
    putnum(buf,0,cpu,"%");
    rlabel(680,y+6,buf,!p->alive?DIM:INK,0);
    if(mem>=1024){unsigned m=(mem*10+512)/1024;int n=putnum(buf,0,m/10,".");putnum(buf,n,m%10," MiB");}
    else putnum(buf,0,mem," KiB");
    rlabel(810,y+6,buf,!p->alive?DIM:INK,0);
}
static void group(const char *title,int count,int y){
    int e=label(236,y+1,title,0x13578b,1);
    char buf[8];putnum(buf,0,count,"");label(e+9,y+3,buf,DIM,0);
}
static void confirm_dialog(void){
    for(int j=0;j<TW*TH;j++)surface[j]=mix(surface[j],0x0f173b,86);
    box(196,150,452,208,16,0xcfd8e8);
    box(197,151,450,206,15,0xffffff);
    icon(224,180,selected==4?6:selected==5?8:selected==6?9:selected==7?5:selected==8?3:selected,36);
    label(272,187,"结束任务",INK,2);
    int n=label(224,238,"确定要结束 ",INK,1);
    n=label(n,238,files[selected],INK,1);
    label(n,238," 吗？",INK,1);
    label(224,270,"如果结束该进程，未保存的数据可能会丢失。",DIM,0);
    button(418,306,108,40,"取消",0xeef2f7,INK);
    button(536,306,88,40,"结束任务",0xd93a46,WHITE);
}
static int rows[10],rowCount,rowY[10],appCount,sysCount;
// Only live processes are listed; stopped ones disappear like in Windows.
static void build_rows(void){
    static const int appIds[]={1,2,3,5,6,7,10};
    static const int sysIds[]={0,4,8};
    int y=FIRST_Y;
    rowCount=0;
    for(int groupId=0;groupId<2;groupId++){
        const int *ids=groupId?sysIds:appIds;
        int first=rowCount;
        for(int k=0;k<(groupId?3:7);k++){
            if(!st.proc[ids[k]].alive)continue;
            if(rowCount==first)y+=GROUP_H;
            rows[rowCount]=ids[k];
            rowY[rowCount++]=y;
            y+=ROW_H;
        }
        if(groupId)sysCount=rowCount-first;
        else appCount=rowCount-first;
    }
}
static void processes(void){
    build_rows();
    box(230,54,593,38,5,0xf5f7fa);
    label(238,62,"名称",DIM,0);
    label(460,62,"状态",DIM,0);
    label(590,62,"CPU",DIM,0);
    label(703,62,"内存",DIM,0);
    char usage[16];
    putnum(usage,0,st.cpu,"%");
    rlabel(680,62,usage,INK,0);
    if(st.memTotalKB){
        putnum(usage,0,st.memUsedKB*100/st.memTotalKB,"%");
        rlabel(810,62,usage,INK,0);
    }
    if(appCount)group("应用",appCount,FIRST_Y);
    if(sysCount)group("系统进程",sysCount,rowY[appCount]-GROUP_H);
    for(int k=0;k<rowCount;k++)row(rows[k],rowY[k]);
    if(!rowCount)label(238,140,"没有运行中的进程",DIM,1);
    if(selected>=0 && confirm)confirm_dialog();
}
void app(void){
    target(surface,TW,TH);
    view=0;
    for(;;){
        call(QUERY,(u32)&st);
        if(confirm && (!st.proc[selected].alive || confirm!=st.proc[selected].instance))confirm=0;
        if(selected>=0 && !st.proc[selected].alive)selected=-1;
        unsigned e;
        while((e=call(EVENT,0))){
            if(!(e&CLICK))continue;
            int x=e&4095,y=(e>>12)&4095;
            if(confirm){
                if(hit(x,y,536,306,88,40)){
                    call(CONTROL,ACTION(selected,STOP)|(confirm<<16));
                    call(QUERY,(u32)&st);
                    confirm=0;
                }else if(hit(x,y,418,306,108,40) || !hit(x,y,196,150,452,208))confirm=0;
                continue;
            }
            if(x<213){
                if(hit(x,y,10,6,191,84))view=(y-6)/42;
                else if(view && hit(x,y,12,109,189,310))metric=(y-109)/62;
                continue;
            }
            if(y<54){
                if(selected>=0){
                    Process *p=st.proc+selected;
                    if(view==0 && p->alive && pausable() && hit(x,y,552,10,116,36))
                        call(CONTROL,ACTION(selected,p->paused?RESUME:PAUSE)|(p->instance<<16));
                    else if(view==0 && hit(x,y,684,10,124,36)){
                        if(!p->alive)call(CONTROL,ACTION(selected,START));
                        else confirm=p->instance;
                    }
                }
                call(QUERY,(u32)&st);
                continue;
            }
            if(view==0){
                if(y>=FIRST_Y){
                    int hitId=-1;
                    for(int i=0;i<rowCount;i++)if(y>=rowY[i] && y<rowY[i]+ROW_H)hitId=rows[i];
                    selected=hitId;
                }
            }
            call(QUERY,(u32)&st);
        }
        update();
        box(0,0,TW,TH,0,WHITE);
        // Join the sidebar to the title bar around the content pane.
        box(0,0,213,TH,0,0xeef3fa);
        box(213,0,1,TH,0,0xdce2e9);
        box(214,0,TW-214,1,0,0xdce2e9);
        for(int y=0;y<15;y++)for(int x=0;x<15;x++){
            u32 edge=mix(0xeef3fa,0xdce2e9,coverage(x,y,15));
            int a=x&&y?coverage(x-1,y-1,14):0;
            dot(213+x,y,mix(edge,WHITE,a));
        }
        const char *tabs[]={"进程","性能"};
        for(int i=0;i<2;i++){
            int y=8+i*42;
            if(i==view){box(10,y,191,38,5,0xdfe7f0);box(10,y+9,3,20,1,BLUE);}
            if(i)icon(25,y+9,1,20);
            else lib_icon(25,y+9,IL_INFO,20,INK);
            label(58,y+8,tabs[i],INK,0);
        }
        label(236,15,tabs[view],INK,1);
        if(view==0 && selected>=0){
            Process *p=st.proc+selected;
            if(p->alive && pausable())button(552,10,116,36,p->paused?"恢复进程":"暂停进程",0xeef2f7,INK);
            if(p->alive)button(684,10,124,36,"结束任务",0xfdeced,0xc0374a);
            else button(684,10,124,36,"启动进程",BLUE,WHITE);
        }
        if(!view)processes();else performance();
        call(COMMIT,(u32)surface);call(WAIT,0);
    }
}
