#include "ui.h"
// Pulse 0.5: Windows-style task manager (processes + performance).
static Stats st;
static u32 surface[WIN_MAX_PIXELS];
static int AW=TW,AH=TH;
static unsigned history[8][60],coreHistory[SMP_MAX][60],last,frames,reads,traffic,peak=10;
static int view,metric,selected=-1;
static unsigned confirm;
static int pausable(void){return selected==2 || selected==3;}
static const u32 colors[]={BLUE,0x8651db,0x008f86,0xd0742b,0x8251af,0x8251af,0x8251af,0x8251af};
static const char *names[]={"CPU","内存","显示合成","磁盘读取","GPU"};
static const char *units[]={"%"," MiB"," 帧/秒"," KiB/s"};
static AppList apps;
// Account label per privilege level (user names don't exist yet).
static const char *priv_label(int i){
    unsigned p=st.priv[i];
    return p==PRIV_SYSTEM?"System":p==PRIV_ADMIN?"Admin":"User";
}
static const char *process_name(int i){
    if(i==SVC_SLOT)return "服务主机: 网络服务";
    if(i==BROWSER_SLOT)return "StatkyOS WebDeck";
    return apps.slot[i].name[0]?apps.slot[i].name:"未命名进程";
}

static int process_icon(int i){
    if(i>=APP_FIRST)return apps.slot[i].window.icon;
    if(i>=PACK_SLOT)return 5;
    return i==4?6:i==5?8:i==6?9:i==7?5:i==8?3:i;
}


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
        int gi=glyph(&s);
        if(last_glyph_cp>=128 && cjk_find((unsigned)last_glyph_cp)>=0){x+=cjk_adv(size);continue;}
        const u8 *p=start+gi*(1+w*h/2);
        x+=*p;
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
    // Match the kernel's 100-tick sampling boundary even after a late repaint.
    if(last && st.uptime/100==last/100)return;
    unsigned dt=st.uptime-last;
    if(!dt)return;
    for(int k=0;k<8;k++)for(int j=0;j<59;j++)history[k][j]=history[k][j+1];
    for(unsigned c=0;c<SMP_MAX;c++){
        for(int j=0;j<59;j++)coreHistory[c][j]=coreHistory[c][j+1];
        coreHistory[c][59]=st.coreLoad[c]>100?100:st.coreLoad[c];
    }
    // Registered memory in use (kernel + framebuffers + live task slabs),
    // stored in tenths of MiB so the chart and labels share one unit.
    history[0][59]=st.cpu;
    history[1][59]=(st.memUsedKB*10+512)/1024;
    history[2][59]=(st.frames-frames)*100/dt;
    history[3][59]=(st.sectors-reads)*50/dt;
    history[4][59]=st.has3d?st.gpu3d:0;
    history[5][59]=st.gpuCopy;
    history[6][59]=st.gpuVramKB?st.gpuVramUsedKB*100/st.gpuVramKB:0;
    history[7][59]=st.gpu3d>st.gpuCopy?st.gpu3d:st.gpuCopy;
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
// Per-logical-core history strip used by the multicore CPU overview.
static void core_chart(int x,int y,int w,int h,int c){
    if(w<8 || h<8)return;
    u32 col=st.cpuKind[c]?0x008f86:BLUE;
    for(int j=1;j<=2;j++)box(x,y+j*h/3,w,1,0,0xe7edf4);
    int prev=h;
    for(int i=0;i<w;i++){
        unsigned a=i*59/(w-1),b=(i*59)%(w-1);
        unsigned v=coreHistory[c][a]*(w-1-b)+coreHistory[c][a+(a<59)]*b;
        int yy=h-2-(int)(v*(h-4)/((w-1)*100));
        for(int j=yy+1;j<=h;j++)blend(x+i,y+j,col,28);
        if(i)line(x+i-1,y+prev,x+i,y+yy,col);
        prev=yy;
    }
}
static const char *busy_text(char *buf,unsigned percent,int active){
    if(!percent && active)return "<1%";
    putnum(buf,0,percent,"%");
    return buf;
}
static const char *driver_busy(char *buf){
    return busy_text(buf,st.gpu3d>st.gpuCopy?st.gpu3d:st.gpuCopy,st.drawActive||st.copyActive);
}
static void gpu_stats(void){
    char buf[80];
    int wch=(AW-33-245-16)/2,rx=245+wch+16;
    label(244,68,"GPU",INK,3);
    const char *model=st.has3d?st.gpuModel:st.gpuName;
    rlabel(AW-33,80,model,INK,mtext(model,1)>AW-33-244?0:1);
    label(245,111,"3D",DIM,0);
    if(st.has3d){
        rlabel(520,111,busy_text(buf,st.gpu3d,st.drawActive),INK,0);
        chart(245,135,wch,86,4,1);
    }else label(246,159,"未启用 3D 加速",DIM,0);
    label(rx,111,"Copy",DIM,0);
    rlabel(AW-33,111,busy_text(buf,st.gpuCopy,st.copyActive),INK,0);
    chart(rx,135,wch,86,5,1);
    label(245,230,"显示显存",DIM,0);
    putnum(buf,0,st.gpuVramKB/1024," MiB");rlabel(AW-33,230,buf,DIM,0);
    chart(245,254,AW-278,59,6,1);
    label(245,319,"60 秒",DIM,0);int ncpu=put(buf,0,"桌面合成 CPU  ");
    putnum(buf,ncpu,st.proc[0].cpu,"%");rlabel(AW-33,319,buf,DIM,0);
    label(245,348,"驱动忙碌时间",DIM,0);
    label(245,369,driver_busy(buf),INK,2);
    label(376,348,"显示显存",DIM,0);
    int n=num1(376,373,(st.gpuVramUsedKB*10+512)/1024," / ",INK,1);
    number(n,373,st.gpuVramKB/1024," MiB",INK,1);
    label(245,404,"显示写入",DIM,0);
    number(245,423,st.displayMiB," MiB/s",INK,1);
    label(376,404,"分辨率",DIM,0);
    n=number(376,423,st.screenW," × ",INK,1);number(n,423,st.screenH,"",INK,1);
    label(562,349,"显示驱动",DIM,0);label(650,349,st.gpuName,INK,0);
    label(562,381,"显示 PCI",DIM,0);label(650,381,st.gpuBus,INK,0);
    if(st.has3d){
        label(562,413,"渲染 PCI",DIM,0);
        label(650,413,st.renderBus,INK,0);
        rlabel(AW-33,413,"VirGL",DIM,0);
    }
}
static void performance(void){
    box(15,140,181,1,0,LINE);
    for(int k=0;k<5;k++){
        int y=149+k*62;
        if(metric==k){box(12,y,189,54,5,0xe3e8ef);box(12,y+15,3,24,1,BLUE);}
        chart(26,y+12,62,32,k==4?7:k,0);
        label(100,y+10,names[k],INK,1);
        if(k==1)num1(100,y+32,history[k][59],units[k],DIM,0);
        else if(k==4){
            char pct[16];label(100,y+32,driver_busy(pct),DIM,0);
        }
        else number(100,y+32,history[k][59],units[k],DIM,0);
    }
    
    int k=metric;
    if(k==4){gpu_stats();return;}
    label(244,76,names[k],INK,3);
    const char *sub[]={st.cpuModel,"物理内存使用量",st.gpuName,st.diskModel};
    rlabel(AW-33,87,sub[k],DIM,0);
    const char *what[]={"处理器使用率","正在使用","每秒提交帧数","读取速率"};
    int wx=label(245,130,what[k],DIM,0);
    if(k==1){
        unsigned tot=(st.memTotalKB)*10/1024;
        unsigned pct=tot?(st.memUsedKB*1000/(st.memTotalKB)):0;
        char pb[40];int p=put(pb,0,"   ·   ");
        p=putnum(pb,p,pct/10,".");
        p=putnum(pb,p,pct%10,"%");
        p=put(pb,p,"  /  共 ");
        putnum(pb,p,(st.memTotalKB)/1024," MiB");
        label(wx,130,pb,DIM,0);
    }
    if(k==0){
        unsigned n=st.cpuCount?st.cpuCount:1;
        if(n>SMP_MAX)n=SMP_MAX;
        int cols=n<=2?(int)n:(n<=4?2:4);
        int rows=((int)n+cols-1)/cols;
        int x=246,y=158,w=AW-279,h=150;
        // One quiet, continuous surface with hairline separators instead of
        // four heavy bordered cards floating in the page.
        box(x,y,w,h,9,0xf3f7fc);
        if(cols>1)box(x+w/2,y+16,1,h-32,0,0xdbe4ef);
        if(rows>1)box(x+16,y+h/2,w-32,1,0,0xdbe4ef);
        int cw=w/cols,ch=h/rows;
        for(unsigned i=0;i<n;i++){
            int cx=x+(int)(i%cols)*cw,cy=y+(int)(i/cols)*ch;
            u32 accent=st.cpuKind[i]?0x008f86:BLUE;
            box(cx+11,cy+11,3,11,1,accent);
            char b[28],ps[12];
            int p=put(b,0,st.cpuKind[i]?"E-Core ":"P-Core ");putnum(b,p,i,"");
            label(cx+20,cy+9,b,INK,0);
            putnum(ps,0,st.coreLoad[i],"%");
            rlabel(cx+cw-16,cy+6,ps,INK,1);
            core_chart(cx+13,cy+32,cw-26,ch-41,(int)i);
        }
    }else chart(246,162,565,158,k,1);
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
        for(int i=0;i<TASK_SLOTS;i++)if(i!=9)alive+=!!st.proc[i].alive;
        number(428,397,alive,"",INK,2);
        unsigned t=st.uptime/100;
        char clock[]="00:00:00";
        for(int i=7;i>=0;i-=3){clock[i]='0'+t%10;clock[i-1]='0'+t/10%6;t/=60;}
        label(611,397,clock,INK,2);
    }else if(k==1){
        unsigned total=(st.memTotalKB)*10/1024;
        num1(428,397,total," MiB",INK,2);
        num1(611,397,(unsigned)(4*SIZE/1024)*10/1024," MiB",INK,2);
    }else if(k==2){
        number(428,397,st.frames," 帧",INK,2);number(611,397,traffic/1024," MP",INK,2);
    }else{
        number(428,397,st.sectors/2," KiB",INK,2);num1(611,397,st.diskCapacityKB*10/1024," MiB",INK,2);
    }
}
enum { ROW_H=34, GROUP_H=26, FIRST_Y=102 };
static void row(int i,int y){
    Process *p=st.proc+i;
    int sel=i==selected;
    if(sel)box(214,y,AW-214,ROW_H,0,ACTIVE);
    unsigned cpu=p->alive?p->cpu:0;if(cpu>100)cpu=100;
    unsigned mem=p->alive?p->privateKB:0;
    u32 base=sel?0xcde6fc:0xf0f8ff;
    box(AW-264,y,112,ROW_H,0,mix(base,0x55b4ff,cpu*2));
    box(AW-151,y,130,ROW_H,0,mix(base,0x55b4ff,clamp(mem/42,0,190)));
    if(sel)box(214,y+7,3,20,1,BLUE);
                    icon(238,y+5,process_icon(i),24);
    label(270,y+8,process_name(i),INK,0);
    label(430,y+8,priv_label(i),DIM,0);
    number(500,y+8,p->instance,"",DIM,0);
    if(p->paused)label(425,y+6,"已暂停",DIM,0);
    char buf[16];
    putnum(buf,0,cpu,"%");
    rlabel(AW-164,y+8,buf,!p->alive?DIM:INK,0);
    if(mem>=1024){unsigned m=(mem*10+512)/1024;int n=putnum(buf,0,m/10,".");putnum(buf,n,m%10," MiB");}
    else putnum(buf,0,mem," KiB");
    rlabel(AW-34,y+8,buf,!p->alive?DIM:INK,0);
}
static void group(const char *title,int count,int y){
    int e=label(236,y+1,title,0x13578b,1);
    char buf[8];putnum(buf,0,count,"");label(e+9,y+3,buf,DIM,0);
}
static int confirm_cx(void){return (AW-452)/2;}
static int confirm_cy(void){return (AH-208)/2;}
static void confirm_dialog(void){
    int cx=confirm_cx(),cy=confirm_cy();
    for(int j=0;j<AW*AH;j++)surface[j]=mix(surface[j],0x0f173b,86);
    box(cx,cy,452,208,16,0xcfd8e8);
    box(cx+1,cy+1,450,206,15,0xffffff);
    icon(cx+28,cy+30,process_icon(selected),36);
    label(cx+76,cy+37,"结束任务",INK,2);
    int n=label(cx+28,cy+88,"确定要结束 ",INK,1);
    n=label(n,cy+88,process_name(selected),INK,1);
    label(n,cy+88," 吗？",INK,1);
    label(cx+28,cy+120,"如果结束该进程，未保存的数据可能会丢失。",DIM,0);
    button(cx+222,cy+156,108,40,"取消",0xeef2f7,INK);
    button(cx+340,cy+156,88,40,"结束任务",0xd93a46,WHITE);
}
static int rows[TASK_SLOTS],rowCount,rowY[TASK_SLOTS],scroll,appCount,sysCount;
static int vis_rows(void){
    int r=(AH-FIRST_Y-8-GROUP_H)/ROW_H;
    if(r<3)r=3;if(r>9)r=9;
    return r;
}
// Only live processes are listed; stopped ones disappear like in Windows.
static void build_rows(void){
    int vis=vis_rows();
    rowCount=0;
    for(int groupId=0;groupId<2;groupId++){
        int first=rowCount;
        for(int i=0;i<TASK_SLOTS;i++){
            if(i==9 || !st.proc[i].alive || groupId!=(i==0 || i==4 || i==8 || i==SVC_SLOT))continue;
            rows[rowCount++]=i;
        }
        if(groupId)sysCount=rowCount-first;
        else appCount=rowCount-first;
    }
    scroll=clamp(scroll,0,rowCount>vis?rowCount-vis:0);
    int y=FIRST_Y;
    for(int k=0;k<rowCount;k++){
        if(k<scroll || k>=scroll+vis){rowY[k]=-100;continue;}
        if(k==scroll || k==appCount)y+=GROUP_H;
        rowY[k]=y;y+=ROW_H;
    }
}
static void processes(void){
    int vis=vis_rows();
    build_rows();
    box(230,54,AW-251,38,5,0xf5f7fa);
    label(238,62,"名称",DIM,0);
    label(430,62,"权限",DIM,0);
    label(500,62,"PID",DIM,0);
    label(AW-254,62,"CPU",DIM,0);
    label(AW-141,62,"内存",DIM,0);
    char usage[16];
    putnum(usage,0,st.cpu,"%");
    rlabel(AW-164,62,usage,INK,0);
    if(st.memTotalKB){
        putnum(usage,0,st.memUsedKB*100/st.memTotalKB,"%");
        rlabel(AW-34,62,usage,INK,0);
    }
    if(scroll<appCount)group("应用",appCount,FIRST_Y);
    if(sysCount && appCount<scroll+vis)group("系统进程",sysCount,scroll>=appCount?FIRST_Y:rowY[appCount]-GROUP_H);
    if(rowCount>vis){
        int trackH=AH-FIRST_Y-30;
        int thumbH=trackH*vis/rowCount;if(thumbH<24)thumbH=24;
        box(AW-12,FIRST_Y,5,thumbH>trackH?trackH:thumbH,2,DIM);
    }
    for(int k=0;k<rowCount;k++)if(rowY[k]>=0)row(rows[k],rowY[k]);
    if(!rowCount)label(238,140,"没有运行中的进程",DIM,1);
    if(selected>=0 && confirm)confirm_dialog();
}
// Service tab: kernel drivers and named process services from svc[].
enum { SVC_TOP=92, SVC_H=28 };
static int svcSel=-1;
static int svc_at_y(int y){
    if(y<SVC_TOP || y>=SVC_TOP+(int)(st.svcCount<SVC_MAX?st.svcCount:SVC_MAX)*SVC_H)return -1;
    return (y-SVC_TOP)/SVC_H;
}
static void services(void){
    box(230,54,AW-251,38,5,0xf5f7fa);
    label(238,64,"名称",DIM,0);
    label(430,64,"宿主",DIM,0);
    label(AW-254,64,"类型",DIM,0);
    label(AW-154,64,"状态",DIM,0);
    label(AW-64,64,"关键",DIM,0);
    int y=SVC_TOP;
    for(unsigned k=0;k<st.svcCount && k<SVC_MAX;k++){
        ServiceInfo *s=&st.svc[k];
        int sel=(int)k==svcSel;
        u32 base=sel?ACTIVE:(k&1?0xfbfcfe:0xf2f5f9);
        box(230,y,AW-234,SVC_H-2,0,base);
        if(sel)box(230,y+4,3,20,1,BLUE);
        const char *nm=s->name[0]?s->name:s->id;
        label(238,y+5,nm,INK,0);
        const char *host="-";
        if(s->kind==SVC_PROCESS)
            host=s->slot==SVC_SLOT?"服务主机: 网络服务":s->slot<APP_FIRST?process_name(s->slot):"-";
        label(430,y+5,host,DIM,0);
        label(AW-254,y+5,s->kind==SVC_DRIVER?"驱动":"服务进程",INK,0);
        label(AW-154,y+5,s->running?"运行中":"已停止",s->running?INK:DIM,0);
        if(s->critical)label(AW-64,y+5,"是",INK,0);
        y+=SVC_H;
    }
    if(!st.svcCount)label(238,120,"没有可显示的服务",DIM,1);
}
static CursorZone tmcz[CURSOR_ZONE_MAX];
static void tmz_add(int *n,int x,int y,int w,int h,unsigned role){
    if(*n>=CURSOR_ZONE_MAX)return;
    CursorZone *z=&tmcz[(*n)++];
    z->x=x;z->y=y;z->w=w;z->h=h;z->role=role;
}
static void taskmgr_cursor_sync(void){
    int n=0;
    if(confirm){
        int cx=confirm_cx(),cy=confirm_cy();
        tmz_add(&n,cx+222,cy+156,108,40,CF_LINK);
        tmz_add(&n,cx+340,cy+156,88,40,CF_LINK);
        cursor_map(tmcz,(unsigned)n,0);
        return;
    }
    for(int i=0;i<3;i++)tmz_add(&n,10,8+i*42,191,38,CF_LINK);
    if(view==1){
        for(int k=0;k<5;k++)tmz_add(&n,12,149+k*62,189,54,CF_LINK);
    }else if(view==0){
        if(selected>=0){
            Process *p=st.proc+selected;
            if(p->alive && pausable())tmz_add(&n,AW-292,10,116,36,CF_LINK);
            tmz_add(&n,AW-160,10,124,36,CF_LINK);
        }
        for(int k=0;k<rowCount;k++)
            if(rowY[k]>=0)tmz_add(&n,214,rowY[k],AW-214,ROW_H,CF_LINK);
    }else if(view==2){
        if(svcSel>=0 && svcSel<(int)st.svcCount && st.svc[svcSel].kind==SVC_PROCESS)
            tmz_add(&n,AW-160,10,124,36,CF_LINK);
        for(unsigned k=0;k<st.svcCount && k<SVC_MAX;k++)
            tmz_add(&n,230,SVC_TOP+(int)k*SVC_H,AW-234,SVC_H-2,CF_LINK);
    }
    cursor_map(tmcz,(unsigned)n,0);
}
void app(void){
    target(surface,AW,AH);
    view=0;
    for(;;){
        if(client_sync(&AW,&AH))target(surface,AW,AH);
        call(QUERY,(u32)&st);
        call(APPINFO,(u32)&apps);
        if(confirm && (!st.proc[selected].alive || confirm!=st.proc[selected].instance))confirm=0;
        if(selected>=0 && !st.proc[selected].alive)selected=-1;
        if(svcSel>=(int)st.svcCount)svcSel=-1;
        unsigned e;
        while((e=call(EVENT,0))){
            if(e&RESIZED){if(client_sync(&AW,&AH))target(surface,AW,AH);continue;}
            if(!confirm && !view && (e&WHEEL)){scroll+=(e&WHEEL_UP)?-1:1;continue;}
            if(!(e&CLICK))continue;
            int x=e&4095,y=(e>>12)&4095;
            if(confirm){
                int cx=confirm_cx(),cy=confirm_cy();
                if(hit(x,y,cx+340,cy+156,88,40)){
                    call(CONTROL,ACTION(selected,STOP)|(confirm<<16));
                    call(QUERY,(u32)&st);
                    confirm=0;
                }else if(hit(x,y,cx+222,cy+156,108,40) || !hit(x,y,cx,cy,452,208))confirm=0;
                continue;
            }
            if(x<213){
                if(hit(x,y,10,6,191,126))view=(y-6)/42;
                else if(view==1 && hit(x,y,12,149,189,310))metric=(y-149)/62;
                continue;
            }
            if(y<54){
                if(view==2 && svcSel>=0 && svcSel<(int)st.svcCount && hit(x,y,AW-160,10,124,36)){
                    ServiceInfo *s=&st.svc[svcSel];
                    unsigned slot=s->slot;
                    if(s->kind==SVC_PROCESS && slot<TASK_SLOTS){
                        if(s->running)call(CONTROL,ACTION(slot,STOP)|(st.proc[slot].instance<<16));
                        else call(CONTROL,ACTION(slot,START));
                        call(QUERY,(u32)&st);
                    }
                    continue;
                }
                if(selected>=0){
                    Process *p=st.proc+selected;
                    if(view==0 && p->alive && pausable() && hit(x,y,AW-292,10,116,36))
                        call(CONTROL,ACTION(selected,p->paused?RESUME:PAUSE)|(p->instance<<16));
                    else if(view==0 && hit(x,y,AW-160,10,124,36)){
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
            }else if(view==2){
                if(y>=SVC_TOP){svcSel=svc_at_y(y);}
            }
            call(QUERY,(u32)&st);
        }
        update();
        box(0,0,AW,AH,0,WHITE);
        // Join the sidebar to the title bar around the content pane.
        box(0,0,213,AH,0,0xeef3fa);
        box(213,0,1,AH,0,0xdce2e9);
        box(214,0,AW-214,1,0,0xdce2e9);
        for(int y=0;y<15;y++)for(int x=0;x<15;x++){
            u32 edge=mix(0xeef3fa,0xdce2e9,coverage(x,y,15));
            int a=x&&y?coverage(x-1,y-1,14):0;
            dot(213+x,y,mix(edge,WHITE,a));
        }
        const char *tabs[]={"进程","性能","服务"};
        for(int i=0;i<3;i++){
            int y=8+i*42;
            if(i==view){box(10,y,191,38,5,0xdfe7f0);box(10,y+9,3,20,1,BLUE);}
            if(i==1)icon(25,y+9,1,20);
            else if(i==2)lib_icon(25,y+9,IL_SERVICES,20,INK);
            else lib_icon(25,y+9,IL_INFO,20,INK);
            label(58,y+8,tabs[i],INK,0);
        }
        label(236,15,tabs[view],INK,1);
        if(view==0 && selected>=0){
            Process *p=st.proc+selected;
            if(p->alive && pausable())button(AW-292,10,116,36,p->paused?"恢复进程":"暂停进程",0xeef2f7,INK);
            if(p->alive)button(AW-160,10,124,36,"结束任务",0xfdeced,0xc0374a);
            else button(AW-160,10,124,36,"启动进程",BLUE,WHITE);
        }
        if(view==2 && svcSel>=0 && svcSel<(int)st.svcCount && st.svc[svcSel].kind==SVC_PROCESS){
            if(st.svc[svcSel].running)button(AW-160,10,124,36,"停止服务",0xfdeced,0xc0374a);
            else button(AW-160,10,124,36,"启动服务",BLUE,WHITE);
        }
        if(view==0)processes();else if(view==1)performance();else services();
        call(COMMIT,(u32)surface);taskmgr_cursor_sync();call(WAIT,0);
    }
}
