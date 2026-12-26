// Statky Bench: all rates use completed work and the guest monotonic clock.
#include "ui.h"
enum { W=744,H=472,CPU=0,IPC,MEM,DISK,GPU };
// Five independent workloads. Two hundred and fifty 10 ms ticks per sample.
enum { NTEST=5, DURATION=250 };
static const char *titles[]={"处理器","系统调用","内存复制","磁盘读写","3D 渲染"};
static const char *detail[]={"32 位整数混合运算","读取系统时钟的调用开销","128 KiB 顺序缓冲区复制","个人盘临时文件，4 KiB 写入与读回校验","VirGL  •  320 × 192  •  深度测试与图像读回"};
static const char *units[]={" 千次/秒"," 千次/秒"," MiB/s"," KiB/s"," FPS"};
static const u32 accents[]={0x0067c0,0x6251ba,0x087f78,0xb05f08,0x1566bf};
static Stats st;
static Scene3D scene;
static u32 preview[G3H*G3W],*const surface=(void*)PKGSURF;
static u32 src[32768],dst[32768],rate[NTEST],samples[64],total,started,progress,completed;
static volatile u32 sink;
static int phase,running,done,skipped[NTEST],sampleCount;
static FsReq io;
static int diskOpen;
static const int sine[17]={0,25,50,74,98,121,142,162,181,198,213,226,237,245,251,255,256};
static int sn(int a){
    unsigned x=(unsigned)a&63;
    int s=sine[(x&16)?16-(x&15):x&15];
    return x&32?-s:s;
}
static int cs(int a){return sn(a+16);}
// A rotating closed mesh. The device fetches vertices, clips, interpolates
// colors, depth-tests and rasterizes the triangles into a private target.
static Vertex3D point(int u,int v,int t){
    int r=116+cs(v)*45/256;
    int x=r*cs(u)/256,y=r*sn(u)/256,z=sn(v)*45/256;
    int a=9+sn(t)*5/256;
    int b=(y*cs(a)-z*sn(a))/256,c=(y*sn(a)+z*cs(a))/256;
    int X=(x*cs(t)-b*sn(t))/256,Y=(x*sn(t)+b*cs(t))/256;
    int light=136+(sn(v)*70+cs(u+t)*36)/256;
    int red=26+(sn(u+t)+256)*light/700,green=48+(cs(u+t)+256)*light/640;
    return (Vertex3D){X*206,Y*344,c*256,65536+c*74,
        (unsigned)(red|(green<<8)|(clamp(100+light,0,255)<<16))|0xff000000u};
}
static int render(unsigned t){
    scene.count=0;scene.dest=(u32)preview;
    for(int u=0;u<64;u+=4)for(int v=0;v<64;v+=4){
        Vertex3D a=point(u,v,t),b=point(u+4,v,t),c=point(u+4,v+4,t),d=point(u,v+4,t);
        Vertex3D *p=scene.vertices+scene.count;
        p[0]=a;p[1]=b;p[2]=c;p[3]=a;p[4]=c;p[5]=d;
        scene.count+=6;
    }
    return !call(DRAW3D,(u32)&scene);
}
static void close_disk(void){
    if(diskOpen)call(FSDELETE,(u32)&io);
    diskOpen=0;
}
static int disk_round(void){
    if(!diskOpen){
        io.vol=1;io.parent=0;io.type=FS_FILE;
        if(call(TEMP_CREATE,(u32)&io) || io.result<=0)return 0;
        diskOpen=1;io.inode=io.result;
    }
    io.size=sizeof io.data;
    for(unsigned i=0;i<io.size;i++)io.data[i]=(char)(i+completed);
    if(call(FSWRITE,(u32)&io) || io.result<0)return 0;
    memset(io.data,0,sizeof io.data);
    if(call(FSREAD,(u32)&io) || io.result!=(int)sizeof io.data)return 0;
    for(unsigned i=0;i<sizeof io.data;i++)if(io.data[i]!=(char)(i+completed))return 0;
    return 1;
}
static int work(void){
    if(phase==CPU){
        u32 x=sink+1;
        for(int i=0;i<10000;i++){x^=x<<13;x^=x>>17;x^=x<<5;}
        sink=x;completed+=10;
    }else if(phase==IPC){
        unsigned x=0;for(int i=0;i<1000;i++)x+=call(TIME,0);
        sink=x;completed++;
    }else if(phase==MEM){
        src[completed&32767]++;
        void *d=dst,*s=src;unsigned n=32768;
        asm volatile("rep movsl":"+S"(s),"+D"(d),"+c"(n)::"memory");
        sink=dst[completed&32767];completed++;
    }else if(phase==DISK){
        if(!disk_round())return 0;
        completed+=8;
    }else{
        if(!st.has3d || !render((call(TIME,0)-started)/3))return 0;
        completed++;
    }
    return 1;
}
static void reset_phase(void){
    completed=progress=sampleCount=0;
    started=call(TIME,0);
}
static void start(void){
    total=done=phase=0;running=1;
    for(int i=0;i<NTEST;i++)rate[i]=skipped[i]=0;
    reset_phase();
}
static const unsigned scale[]={100,10,4,10,1};
static void step(void){
    unsigned slice=call(TIME,0);
    do{
        if(!work()){skipped[phase]=1;break;}
    }while(call(TIME,0)-slice<4);
    unsigned elapsed=call(TIME,0)-started;
    progress=elapsed>DURATION?DURATION:elapsed;
    if(elapsed && !skipped[phase]){
        rate[phase]=completed*100/elapsed/(phase==MEM?8:1);
        if(sampleCount<64)samples[sampleCount++]=rate[phase];
    }
    if(progress<DURATION && !skipped[phase])return;
    close_disk();
    // One point per unit of the reference rate. Missing measurements stay unscored.
    if(!skipped[phase])total+=rate[phase]/scale[phase];
    if(++phase==NTEST){done=1;running=0;}
    else reset_phase();
}
static void bar(int x,int y,int w,int h,unsigned v,unsigned max,u32 color){
    box(x,y,w,h,h/2,0xe5eaf0);
    if(max && v)box(x,y,(int)(w*v/max),h,h/2,color);
}
static void chart(void){
    int x=283,y=140,w=416,h=184;
    for(int i=0;i<=4;i++)box(x,y+i*h/4,w,1,0,LINE);
    unsigned top=1;
    for(int i=0;i<sampleCount;i++)if(samples[i]>top)top=samples[i];
    int last=y+h;
    for(int i=0;i<sampleCount;i++){
        int px=x+i*6,py=y+h-(int)(samples[i]*h/top);
        box(px,py,6,y+h-py,0,mix(WHITE,accents[phase],38));
        if(i)line(px-6,last,px,py,accents[phase]);
        last=py;
    }
    label(x,334,"累计平均值",DIM,0);
}
static int measure(const char *s,int size){
    static const int heights[]={14,16,22,30};
    unsigned count=*(const u32*)font,n=0;
    const u8 *p=font+4+2*count;
    for(int i=0;i<size;i++)p+=count*(1+(heights[i]+4)*(heights[i]+8)/2);
    unsigned stride=1+(heights[size]+4)*(heights[size]+8)/2;
    while(*s)n+=p[glyph(&s)*stride];
    return n;
}
static void points(int right,int y,unsigned value){
    char text[12];int k=11;text[k]=0;
    do{text[--k]='0'+value%10;value/=10;}while(value);
    label(right-measure(text+k,1),y,text+k,INK,1);
}
static void overview(void){
    label(280,28,done?"评测结果":"设备概览",INK,2);
    if(done){
        int partial=0;
        for(int i=0;i<NTEST;i++)partial+=skipped[i];
        box(280,78,426,94,9,0xeaf3fd);
        label(300,92,partial?"已完成项目得分":"综合得分",BLUE,0);
        number(298,114,total," 分",0x064c93,3);
        int end=number(596,115,NTEST-partial," / 5",BLUE,1);
        label(end+6,116,"完成",BLUE,0);
        label(282,190,"单项得分",DIM,0);
        unsigned peak=1;
        for(int i=0;i<NTEST;i++)if(!skipped[i] && rate[i]/scale[i]>peak)peak=rate[i]/scale[i];
        for(int i=0;i<NTEST;i++){
            int y=224+i*35;
            label(282,y,titles[i],INK,0);
            if(skipped[i])label(390,y,i==GPU?"3D 渲染器不可用":"个人盘不可用",DIM,0);
            else{
                unsigned score=rate[i]/scale[i];
                bar(390,y+8,222,7,score,peak,accents[i]);
                points(700,y-1,score);
            }
        }
    }else{
        const char *keys[]={"处理器","系统内存","显示设备","3D 渲染器","测试磁盘"};
        for(int i=0;i<5;i++){
            int y=88+54*i;
            label(282,y,keys[i],DIM,0);
            if(i==1)number(422,y,st.memTotalKB/1024," MiB",INK,1);
            else label(422,y,i==0?"x86-64":i==2?st.gpuName:i==3?(st.has3d?"VirtIO GPU / VirGL":"未启用"):st.disk1Total?"D:   StatFS":"未挂载",i==3 && st.has3d?GREEN:INK,1);
            if(i<4)box(282,y+36,422,1,0,LINE);
        }
    }
    label(280,408,done?"仅建议比较相同虚拟机配置下的得分。":"每项约 2.5 秒，缺少设备的项目会跳过。",DIM,0);
}
static void paint(void){
    box(0,0,W,H,0,WHITE);box(0,0,246,H,0,0xf5f7fa);
    label(25,22,"测试项目",INK,1);
    for(int i=0;i<NTEST;i++){
        int y=57+64*i,active=running && i==phase;
        if(active){box(12,y,222,59,7,0xe3effc);box(12,y+15,3,28,1,BLUE);}
        box(27,y+14,9,9,4,accents[i]);label(47,y+6,titles[i],INK,1);
        if(skipped[i])label(47,y+31,"未完成",DIM,0);
        else if(i<phase || (active && sampleCount))number(47,y+31,rate[i],units[i],active?BLUE:DIM,0);
        else label(47,y+31,"等待测试",DIM,0);
    }
    box(22,401,202,46,7,running?0xe4e9ef:BLUE);
    const char *caption=running?"停止测试":done?"重新评测":"开始评测";
    label(22+(202-measure(caption,1))/2,412,caption,running?INK:WHITE,1);
    if(!running){overview();return;}
    label(280,22,titles[phase],INK,2);number(646,28,phase+1," / 5",DIM,1);
    label(280,62,detail[phase],DIM,0);
    if(phase==GPU){
        for(int y=0;y<240;y++)for(int x=0;x<400;x++)
            surface[(104+y)*W+x+292]=preview[y*4/5*G3W+x*4/5];
        number(283,354,completed," 帧已读回",DIM,0);
        number(522,354,completed*512," 个三角形",DIM,0);
    }else chart();
    label(282,397,"总进度",DIM,0);
    unsigned pos=phase*DURATION+progress;
    number(647,397,pos*100/(DURATION*NTEST),"%",BLUE,0);
    bar(282,427,422,6,pos,DURATION*NTEST,BLUE);
}
void app(void){
    if(create_window("性能评测",W,H,9))return;
    target(surface,W,H);
    for(;;){
        call(QUERY,(u32)&st);
        for(unsigned ev;(ev=call(EVENT,0));){
            if((ev&CLICK) && hit(ev&4095,(ev>>12)&4095,22,401,202,46)){
                if(running){close_disk();running=phase=0;for(int i=0;i<NTEST;i++)skipped[i]=0;}
                else start();
            }
        }
        if(running)step();
        paint();call(COMMIT,(u32)surface);
        if(!running)call(WAIT,0);
    }
}
