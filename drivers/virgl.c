// Secondary VirtIO GPU, modern PCI transport. Keep scanout on the boot adapter.
// One synchronous control queue, one private context. No guest command passthrough.
#include "../kernel/drivers.h"
#include "io.h"
char gpu_model[65];
unsigned gpu_draw_time,gpu_copy_time,gpu_slot;
unsigned gpu_mmio,gpu_ready,gpu_frames,gpu_triangles;
typedef struct {u64 addr;u32 len;u16 flags,next;} Descriptor;
static Descriptor desc[8] __attribute__((aligned(16)));
static volatile struct {u16 flags,idx,ring[8],end;} avail;
static volatile struct {u16 flags,idx;u32 ring[16];u16 end;} used;
static volatile u16 *notify;
static volatile u8 *cfg;
static u32 req[8192],resp[2048],image[G3W*G3H] __attribute__((aligned(4096)));

#define R8(i) (*(volatile u8*)(cfg+(i)))
#define R16(i) (*(volatile u16*)(cfg+(i)))
#define R32(i) (*(volatile u32*)(cfg+(i)))
static unsigned dev;
static unsigned pci(unsigned reg){
    outl(0xcf8,0x80000000|(dev<<11)|(reg&~3u));
    return inl(0xcfc);
}
static int transport(void){
    for(dev=0;dev<32;dev++)if(pci(0)==0x10501af4)break;
    if(dev==32)return 0;
    gpu_slot=dev<<3;
    unsigned cmd=pci(4);outl(0xcfc,(cmd&65535)|6);
    unsigned cap=pci(0x34)&255,mul=0;u64 bell=0;
    for(int k=0;k<48 && cap>=64 && cap<=240;k++){
        u32 h=pci(cap),type=h>>24;
        if((h&255)==9 && (type==1 || type==2)){
            u32 bar=pci(cap+4)&255;
            if(bar>5)return 0;
            u32 addr=pci(16+4*bar);
            if((addr&1) || ((addr&6)==4 && pci(20+4*bar)))return 0;
            u64 base=(addr&~15u)+(u64)pci(cap+8);
            if(base<0x10000000 || base>=0x100000000ull)return 0;
            if(type==1)cfg=(volatile u8*)base;
            else {bell=base;mul=pci(cap+16);}
        }
        cap=(h>>8)&255;
    }
    if(!cfg || !bell)return 0;
    R8(20)=0;
    for(int i=0;R8(20);i++)if(i==10000)return 0;
    R8(20)=3;
    for(unsigned i=0;i<2;i++){
        R32(0)=i;
        if(!(R32(4)&1))return 0; // VIRGL and VERSION_1
        R32(8)=i;R32(12)=1;
    }
    R8(20)=11;
    if(!(R8(20)&8))return 0;
    R16(22)=0;
    if(R16(24)<8)return 0;
    R16(24)=8;
    notify=(volatile u16*)(bell+R16(30)*(u64)mul);
    gpu_mmio=(u32)(u64)notify&~0x1fffffu;
    if(((u64)cfg>>21)!=((u64)notify>>21))return 0;
    avail.flags=1;
    R32(32)=(u32)desc;R32(36)=0;R32(40)=(u32)&avail;R32(44)=0;R32(48)=(u32)&used;R32(52)=0;
    R16(28)=1;R8(20)=15;
    return 1;
}
static void begin(unsigned op,unsigned ctx){
    for(int i=0;i<32;i++)req[i]=0;
    req[0]=op;req[4]=ctx;
}
static int send(unsigned words){
    if(words>sizeof req/4)return 0;
    // TRANSFER_FROM_HOST completes the readback before returning the descriptor.
    desc[0]=(Descriptor){(u64)req,words*4,1,1};
    desc[1]=(Descriptor){(u64)resp,sizeof resp,2,0};
    resp[0]=0;
    u16 n=avail.idx;
    avail.ring[n%8]=0;
    asm volatile("mfence":::"memory");
    avail.idx=++n;
    asm volatile("mfence":::"memory");
    *notify=0;
    for(unsigned i=0;used.idx!=n;i++){
        if(i==3000000){logline(req[0]==0x200?"VirGL context timeout":"VirGL queue timeout");return 0;}
        asm volatile("pause");
    }
    asm volatile("lfence":::"memory");
    if(resp[0]!=(req[0]==0x109?0x1103u:0x1100u)){logline("VirGL command rejected");return 0;}
    return 1;
}
static int resource(unsigned id,unsigned target,unsigned fmt,unsigned bind,unsigned w,unsigned h){
    begin(0x204,0);
    req[6]=id;req[7]=target;req[8]=fmt;req[9]=bind;
    req[10]=w;req[11]=h;req[12]=req[13]=1;
    if(!send(18))return 0;
    begin(0x202,1);req[6]=id;
    return send(8);
}
#define CMD(op,obj,n) ((op)|((obj)<<8)|((n)<<16))
static unsigned pos;
static void append(const u32 *s,unsigned n){while(n--)req[pos++]=*s++;}
#define EMIT(...) do {const u32 data[]={__VA_ARGS__};append(data,sizeof data/4);}while(0)
static void shader(unsigned handle,unsigned stage,const char *text){
    unsigned len=1;while(text[len-1])len++;
    unsigned words=(len+3)/4;
    EMIT(CMD(1,4,5+words),handle,stage,len,128,0);
    for(unsigned i=0;i<words;i++)req[pos+i]=0;
    for(unsigned i=0;i<len;i++)((u8*)(req+pos))[i]=text[i];
    pos+=words;
    EMIT(CMD(31,0,2),handle,stage);
}
static int submit(void){req[6]=(pos-8)*4;return send(pos);}
static int pipeline(void){
    begin(0x200,1);req[6]=6;req[8]=0x74617453;req[9]=0x796b;
    if(!send(24))return 0;
    if(!resource(1,2,1,2,G3W,G3H) || !resource(2,0,64,16,G3MAX*20,1) ||
       !resource(3,2,16,1,G3W,G3H))return 0;
    begin(0x106,0);req[6]=1;req[7]=1;req[8]=(u32)image;req[10]=sizeof image;
    if(!send(12))return 0;
    logline("VirGL resources ready");
    begin(0x207,1);pos=8;
    EMIT(CMD(1,8,5),10,1,1,0,0,CMD(1,8,5),11,3,16,0,0,CMD(5,0,3),1,11,10);
    EMIT(CMD(1,1,11),12,0,0,0x78000000,0,0,0,0,0,0,0,CMD(2,1,1),12);
    EMIT(CMD(1,2,9),13,2,0x3f800000,0,0,0x3f800000,0,0,0,CMD(2,2,1),13);
    EMIT(CMD(1,3,5),14,7,0,0,0,CMD(2,3,1),14);
    EMIT(CMD(1,5,9),15,0,0,0,31,16,0,0,67,CMD(2,5,1),15,CMD(6,0,3),20,0,2);
    // 320 x 192 viewport, depth range [0,1].
    EMIT(CMD(4,0,7),0,0x43200000,0x42c00000,0x3f000000,0x43200000,0x42c00000,0x3f000000);
    shader(16,0,"VERT\nDCL IN[0]\nDCL IN[1]\nDCL OUT[0], POSITION\nDCL OUT[1], COLOR\n0: MOV OUT[0], IN[0]\n1: MOV OUT[1], IN[1]\n2: END\n");
    shader(17,1,"FRAG\nDCL IN[0], COLOR, PERSPECTIVE\nDCL OUT[0], COLOR\n0: MOV OUT[0], IN[0]\n1: END\n");
    return submit();
}
static u32 fixed(int v){
    if(!v)return 0;
    unsigned x=v<0?0u-(unsigned)v:(unsigned)v,b=31-__builtin_clz(x);
    return ((unsigned)v&0x80000000)|((b+111)<<23)|(((x<<(31-b))>>8)&0x7fffff);
}
static int draw(const Vertex3D *v,unsigned count){
    begin(0x207,1);pos=8;
    EMIT(CMD(9,0,11+count*5),2,0,2,0,0,0,0,0,count*20,1,1);
    for(unsigned i=0;i<count;i++){
        req[pos++]=fixed(v[i].x);req[pos++]=fixed(v[i].y);
        req[pos++]=fixed(v[i].z);req[pos++]=fixed(v[i].w);req[pos++]=v[i].rgba;
    }
    EMIT(CMD(7,0,8),5,0x3d800000,0x3dc00000,0x3e400000,0x3f800000,0,0x3ff00000,0);
    EMIT(CMD(8,0,12),0,count,4,0,1,0,0,0,0,0,count-1,0);
    unsigned start=clock_now();
    if(!submit())return 0;
    unsigned submitted=clock_now();
    gpu_draw_time+=submitted-start;
    begin(0x206,1);req[9]=G3W;req[10]=G3H;req[11]=1;req[14]=1;
    int ok=send(18);
    gpu_copy_time+=clock_now()-submitted;
    return ok;
}
void gpu_init(void){
    if(!transport()){logline("No VirGL transport");return;}
    logline("VirtIO GPU VIRGL negotiated");
    begin(0x109,0);req[6]=2;req[7]=2;
    // VIRGL2 capset: the 64-byte renderer field starts at byte 696.
    if(send(8) && used.ring[((used.idx-1)&7)*2+1]>=24+696+64){
        const char *model=(const char*)(resp+6)+696;
        unsigned start=0,len=0;
        while(len<64 && model[len]>=32 && model[len]<=126)len++;
        if(len>=7 && model[0]=='A' && model[1]=='N' && model[2]=='G' &&
           model[3]=='L' && model[4]=='E' && model[5]==' ' && model[6]=='('){
            for(unsigned i=7;i+2<len;i++)if(model[i]==','){start=i+2;break;}
            for(unsigned i=start;i<len;i++)if(model[i]==',' ||
                (i+3<len && model[i]=='(' && model[i+1]=='0' && model[i+2]=='x')){len=i;break;}
        }
        for(unsigned i=start;i+4<len;i++)if(model[i]=='/' && model[i+1]=='P' &&
            model[i+2]=='C' && model[i+3]=='I' && model[i+4]=='e'){len=i;break;}
        while(len>start && model[len-1]==' ')len--;
        for(unsigned i=start;i<len;i++)gpu_model[i-start]=model[i];
        if(gpu_model[0])logline(gpu_model);
    }
    if(!pipeline())return;
    static const Vertex3D tri[]={{-50000,-50000,0,65536,0xff0000ff},{50000,-50000,0,65536,0xff0000ff},{0,50000,0,65536,0xff0000ff}};
    if(!draw(tri,3))return;
    if((image[G3W*(G3H/2)+G3W/2]&0xffffff)!=0xff0000 || image[0]==image[G3W*(G3H/2)+G3W/2]){
        logline("VirGL triangle verification failed");return;
    }
    gpu_draw_time=gpu_copy_time=0;
    gpu_ready=1;logline("PASS VirGL triangle readback");
}
int gpu_draw(const Scene3D *scene,u32 *out){
    if(!draw(scene->vertices,scene->count)){gpu_ready=0;return -1;}
    for(unsigned i=0;i<G3W*G3H;i++)out[i]=image[i];
    gpu_frames++;gpu_triangles+=scene->count/3;return 0;
}
