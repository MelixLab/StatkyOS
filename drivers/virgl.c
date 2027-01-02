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
    EMIT(CMD(1,4,5+words),handle,stage,len,2048,0);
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
    EMIT(CMD(2,1,1),12,CMD(2,2,1),13,CMD(2,3,1),14,CMD(2,5,1),15);
    EMIT(CMD(31,0,2),16,0,CMD(31,0,2),17,1);
    EMIT(CMD(5,0,3),1,11,10,CMD(6,0,3),20,0,2);
    EMIT(CMD(4,0,7),0,0x43200000,0x42c00000,0x3f000000,0x43200000,0x42c00000,0x3f000000);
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

// ---- VirGL window compositor (Prism hybrid GPU/CPU path) -------------------
// The GPU draws one rounded, softly shadowed and optionally scaled window quad
// over the current desktop backdrop, then the frame is read back into the 3D
// scratch surface for Prism to present on the boot scanout.  Falls back to the
// CPU path permanently if any step is rejected.
#define VRG_SCREEN_W 1280
#define VRG_SCREEN_H 800
static unsigned gpu_comp_failed;
static unsigned comp_ready;
static unsigned comp_count;
typedef struct { unsigned sw,sh,bres,dres,view,surf; } CompRes;
static CompRes comp_cache[6];

int gpu_comp_ready(void){ return gpu_ready && !gpu_comp_failed; }

static u32 pixbits(int v){
    long long q=(long long)v*65536;
    if(q>2147483647LL)q=2147483647LL;
    if(q<-2147483648LL)q=-2147483648LL;
    return fixed((int)q);
}
static u32 fbits_ratio(u32 n,u32 d){
    if(!d || !n)return 0;
    u64 num=n,den=d;int e=0;
    while(num<den){num<<=1;e--;}
    while(num>=den*2u){den<<=1;e++;}
    num<<=23;
    u64 q=num/den,rem=num%den;
    if(rem*2u>=den)q++;
    if(q>=((u64)1<<24)){q>>=1;e++;}
    return (u32)((e+127)<<23)|((u32)q&0x7fffffu);
}
static u32 ratiobits(int n,int d){
    if(!d)return 0;
    long long q=(long long)n*65536/d;
    if(q>2147483647LL)q=2147483647LL;
    if(q<-2147483648LL)q=-2147483648LL;
    return fixed((int)q);
}
static int attach_backing(unsigned id,u64 pa,u32 len){
    begin(0x106,0);req[6]=id;req[7]=1;req[8]=(u32)pa;req[9]=0;req[10]=len;req[11]=0;
    return send(12);
}
static int transfer3d(u32 op,u32 res,u32 x,u32 y,u32 w,u32 h,u32 stride,u32 offset){
    begin(op,1);
    req[6]=x;req[7]=y;req[8]=0;req[9]=w;req[10]=h;req[11]=1;
    req[12]=offset;req[13]=0;req[14]=res;req[15]=0;req[16]=stride;req[17]=0;
    return send(18);
}
static const char *comp_vsrc=
"VERT\n"
"DCL IN[0]\nDCL IN[1]\nDCL IN[2]\nDCL IN[3]\nDCL IN[4]\nDCL IN[5]\nDCL IN[6]\nDCL IN[7]\n"
"DCL OUT[0], POSITION\nDCL OUT[1], GENERIC[0]\nDCL OUT[2], GENERIC[1]\n"
"DCL OUT[3], GENERIC[2]\nDCL OUT[4], GENERIC[3]\nDCL OUT[5], GENERIC[4]\n"
"DCL OUT[6], GENERIC[5]\nDCL OUT[7], GENERIC[6]\n"
"0: MOV OUT[0], IN[0]\n1: MOV OUT[1], IN[1]\n2: MOV OUT[2], IN[2]\n"
"3: MOV OUT[3], IN[3]\n4: MOV OUT[4], IN[4]\n5: MOV OUT[5], IN[5]\n"
"6: MOV OUT[6], IN[6]\n7: MOV OUT[7], IN[7]\n8: END\n";
static const char *comp_fsrc=
"FRAG\n"
"DCL IN[0], GENERIC[0], PERSPECTIVE\nDCL IN[1], GENERIC[1], PERSPECTIVE\n"
"DCL IN[2], GENERIC[2], PERSPECTIVE\nDCL IN[3], GENERIC[3], PERSPECTIVE\n"
"DCL IN[4], GENERIC[4], PERSPECTIVE\nDCL IN[5], GENERIC[5], PERSPECTIVE\n"
"DCL IN[6], GENERIC[6], PERSPECTIVE\n"
"DCL OUT[0], COLOR\n"
"DCL SAMP[0]\nDCL SAMP[1]\nDCL SVIEW[0], 2D, FLOAT\nDCL SVIEW[1], 2D, FLOAT\n"
"DCL TEMP[0]\nDCL TEMP[1]\nDCL TEMP[2]\nDCL TEMP[3]\nDCL TEMP[4]\nDCL TEMP[5]\n"
"DCL TEMP[6]\nDCL TEMP[7]\nDCL TEMP[8]\nDCL TEMP[9]\nDCL TEMP[10]\nDCL TEMP[11]\n"
"DCL TEMP[12]\nDCL TEMP[13]\nDCL TEMP[14]\nDCL TEMP[15]\nDCL TEMP[16]\nDCL TEMP[17]\n"
"DCL TEMP[18]\nDCL TEMP[19]\nDCL TEMP[20]\nDCL TEMP[21]\nDCL TEMP[22]\nDCL TEMP[23]\n"
"DCL TEMP[24]\nDCL TEMP[25]\nDCL TEMP[26]\nDCL TEMP[27]\nDCL TEMP[28]\nDCL TEMP[29]\n"
"DCL TEMP[30]\nDCL TEMP[31]\n"
"TEX TEMP[0], IN[0], SAMP[0], 2D\n"
"SUB TEMP[2].xy, IN[0].zwzw, IN[1].xyxy\n"
"MOV TEMP[3], IN[3]\n"
"MUL TEMP[3].xy, TEMP[2].xyxy, IN[3].zwzw\n"
"TEX TEMP[4], TEMP[3], SAMP[1], 2D\n"
"MOV TEMP[5], IN[1].zwzw\n"
"MUL TEMP[6].xy, TEMP[5].xyxy, IN[5].xxxx\n"
// rounded rect SDF at p
"SUB TEMP[7].xy, TEMP[2].xyxy, TEMP[6].xyxy\n"
"ABS TEMP[7].xy, TEMP[7].xyxy\n"
"SUB TEMP[7].xy, TEMP[7].xyxy, TEMP[6].xyxy\n"
"MOV TEMP[8], IN[2].xxxx\n"
"ADD TEMP[7].xy, TEMP[7].xyxy, TEMP[8].xxxx\n"
"MOV TEMP[9], IN[5].zzzz\n"
"MAX TEMP[9].xy, TEMP[7].xyxy, TEMP[9].xyxy\n"
"DP2 TEMP[9].x, TEMP[9].xyxy, TEMP[9].xyxy\n"
"SQRT TEMP[9].x, TEMP[9].xxxx\n"
"MAX TEMP[10].x, TEMP[7].xxxx, TEMP[7].yyyy\n"
"MIN TEMP[10].x, TEMP[10].xxxx, IN[5].zzzz\n"
"ADD TEMP[9].x, TEMP[9].xxxx, TEMP[10].xxxx\n"
"SUB TEMP[9].x, TEMP[9].xxxx, TEMP[8].xxxx\n"
// smooth edge coverage
"SUB TEMP[11].x, IN[5].xxxx, TEMP[9].xxxx\n"
"MAX TEMP[11].x, TEMP[11].xxxx, IN[5].zzzz\n"
"MIN TEMP[11].x, TEMP[11].xxxx, IN[5].yyyy\n"
"MUL TEMP[12].x, TEMP[11].xxxx, TEMP[11].xxxx\n"
"ADD TEMP[14].x, IN[5].yyyy, IN[5].wwww\n"
"MUL TEMP[15].x, TEMP[11].xxxx, IN[5].wwww\n"
"SUB TEMP[14].x, TEMP[14].xxxx, TEMP[15].xxxx\n"
"MUL TEMP[12].x, TEMP[12].xxxx, TEMP[14].xxxx\n"
"MOV TEMP[13].x, TEMP[12].xxxx\n"
"MUL TEMP[12].x, TEMP[12].xxxx, IN[2].wwww\n"
// inner coverage gives a crisp 1px border ring on the silhouette
"ADD TEMP[16].x, TEMP[9].xxxx, IN[5].yyyy\n"
"SUB TEMP[16].x, IN[5].xxxx, TEMP[16].xxxx\n"
"MAX TEMP[16].x, TEMP[16].xxxx, IN[5].zzzz\n"
"MIN TEMP[16].x, TEMP[16].xxxx, IN[5].yyyy\n"
"MUL TEMP[17].x, TEMP[16].xxxx, TEMP[16].xxxx\n"
"MUL TEMP[18].x, TEMP[16].xxxx, IN[5].wwww\n"
"ADD TEMP[19].x, IN[5].yyyy, IN[5].wwww\n"
"SUB TEMP[19].x, TEMP[19].xxxx, TEMP[18].xxxx\n"
"MUL TEMP[17].x, TEMP[17].xxxx, TEMP[19].xxxx\n"
"SUB TEMP[17].x, TEMP[13].xxxx, TEMP[17].xxxx\n"
"MUL TEMP[17].x, TEMP[17].xxxx, IN[4].wwww\n"
"MUL TEMP[17].x, TEMP[17].xxxx, IN[2].wwww\n"
// shadow SDF shifted down by shadowY
"MOV TEMP[20], TEMP[2]\n"
"SUB TEMP[20].y, TEMP[20].yyyy, IN[3].xxxx\n"
"SUB TEMP[21].xy, TEMP[20].xyxy, TEMP[6].xyxy\n"
"ABS TEMP[21].xy, TEMP[21].xyxy\n"
"SUB TEMP[21].xy, TEMP[21].xyxy, TEMP[6].xyxy\n"
"ADD TEMP[21].xy, TEMP[21].xyxy, TEMP[8].xxxx\n"
"MOV TEMP[22], IN[5].zzzz\n"
"MAX TEMP[22].xy, TEMP[21].xyxy, TEMP[22].xyxy\n"
"DP2 TEMP[22].x, TEMP[22].xyxy, TEMP[22].xyxy\n"
"SQRT TEMP[22].x, TEMP[22].xxxx\n"
"MAX TEMP[23].x, TEMP[21].xxxx, TEMP[21].yyyy\n"
"MIN TEMP[23].x, TEMP[23].xxxx, IN[5].zzzz\n"
"ADD TEMP[22].x, TEMP[22].xxxx, TEMP[23].xxxx\n"
"SUB TEMP[23].x, TEMP[22].xxxx, TEMP[8].xxxx\n"
"MAX TEMP[24].x, IN[2].yyyy, IN[6].xxxx\n"
"RCP TEMP[24].x, TEMP[24].xxxx\n"
"MUL TEMP[25].x, TEMP[23].xxxx, TEMP[24].xxxx\n"
"SUB TEMP[25].x, IN[5].yyyy, TEMP[25].xxxx\n"
"MAX TEMP[25].x, TEMP[25].xxxx, IN[5].zzzz\n"
"MIN TEMP[25].x, TEMP[25].xxxx, IN[5].yyyy\n"
"MUL TEMP[26].x, TEMP[25].xxxx, TEMP[25].xxxx\n"
"MUL TEMP[26].x, TEMP[26].xxxx, IN[2].zzzz\n"
// composite: backdrop*(1-shadow)*(1-covA) + source*covA, opaque output
"SUB TEMP[29].x, IN[5].yyyy, TEMP[26].xxxx\n"
"SUB TEMP[30].x, IN[5].yyyy, TEMP[12].xxxx\n"
"MUL TEMP[29].x, TEMP[29].xxxx, TEMP[30].xxxx\n"
"MUL TEMP[0].xyz, TEMP[0].xyzw, TEMP[29].xxxx\n"
"MAD TEMP[0].xyz, TEMP[4].xyzw, TEMP[12].xxxx, TEMP[0].xyzw\n"
"SUB TEMP[18].xyzw, IN[4].xyzw, TEMP[0].xyzw\n"
"MAD TEMP[0].xyz, TEMP[18].xyzw, TEMP[17].xxxx, TEMP[0].xyzw\n"
"MOV TEMP[0].w, IN[5].yyyy\n"
"MOV OUT[0], TEMP[0]\n"
"END\n";
static int comp_init(void){
    if(comp_ready)return 1;
    // source window texture (1280x800 frame buffer backing at 0x0e800000)
    if(!resource(10,2,1,10,VRG_SCREEN_W,VRG_SCREEN_H))return 0;
    if(!attach_backing(10,0x0e800000ull,VRG_SCREEN_W*VRG_SCREEN_H*4))return 0;
    // vertex buffer, 6 vertices * 128 bytes (8 vec4 attributes)
    if(!resource(40,0,64,16,6*128,1))return 0;
    begin(0x207,1);pos=8;
    EMIT(CMD(1,5,33),46,
         0,0,0,31, 16,0,0,31, 32,0,0,31, 48,0,0,31,
         64,0,0,31, 80,0,0,31, 96,0,0,31, 112,0,0,31);
    // clamp-to-edge, bilinear, no mips; max lod = huge
    EMIT(CMD(1,7,9),60,8850,0,0,0x4e6e6b28,0,0,0,0);
    // sampler view of source: 2D, B8G8R8A8_UNORM, identity swizzle
    EMIT(CMD(1,6,6),62,10,1,0,0,0x688);
    shader(50,0,comp_vsrc);
    shader(51,1,comp_fsrc);
    if(!submit())return 0;
    comp_ready=1;
    logline("VirGL compositor pipeline ready");
    return 1;
}
static int comp_res_get(unsigned sw,unsigned sh){
    for(unsigned k=0;k<comp_count;k++)
        if(comp_cache[k].sw==sw && comp_cache[k].sh==sh)return (int)k;
    if(comp_count>=6)return -1;
    unsigned k=comp_count;
    unsigned bres=20+k*2,dres=21+k*2,view=70+k,surf=80+k;
    if(!resource(bres,2,1,10,sw,sh))return -1;
    if(!attach_backing(bres,0x1c00000ull,sw*sh*4))return -1;
    if(!resource(dres,2,1,2,sw,sh))return -1;
    if(!attach_backing(dres,0x3800000ull,sw*sh*4))return -1;
    begin(0x207,1);pos=8;
    EMIT(CMD(1,8,5),surf,dres,1,0,0);
    EMIT(CMD(1,6,6),view,bres,1,0,0,0x688);
    if(!submit())return -1;
    comp_cache[k].sw=sw;comp_cache[k].sh=sh;
    comp_cache[k].bres=bres;comp_cache[k].dres=dres;
    comp_cache[k].view=view;comp_cache[k].surf=surf;
    comp_count++;
    return (int)k;
}
static void comp_vertex(u32 *vb,unsigned *n,int sw,int sh,int sx,int sy,const GpuComp *g){
    unsigned i=*n; *n=i+32;
    // position (NDC, y mirrored by viewport convention), scr=(u,v,sx,sy)
    vb[i+0]=ratiobits(2*sx-sw,sw);vb[i+1]=ratiobits(2*sy-sh,sh);
    vb[i+2]=0;vb[i+3]=0x3f800000;
    vb[i+4]=fbits_ratio((u32)sx,(u32)sw);vb[i+5]=fbits_ratio((u32)sy,(u32)sh);
    vb[i+6]=pixbits(sx);vb[i+7]=pixbits(sy);
    // window rect
    vb[i+8]=pixbits(g->wx);vb[i+9]=pixbits(g->wy);
    vb[i+10]=pixbits(g->ww);vb[i+11]=pixbits(g->wh);
    // effect: radius, shadow radius, shadow strength, alpha
    vb[i+12]=pixbits(g->radius);vb[i+13]=pixbits(g->shadowR);
    vb[i+14]=fixed(g->shadow<<8);vb[i+15]=fixed(g->alpha<<8);
    // misc: shadowY, source texel scale (x,y), 0
    vb[i+16]=pixbits(g->shadowY);
    vb[i+17]=0;
    vb[i+18]=fbits_ratio((u32)g->srcW,(u32)g->ww*VRG_SCREEN_W);
    vb[i+19]=fbits_ratio((u32)g->srcH,(u32)g->wh*VRG_SCREEN_H);
    // border ink: r,g,b normalized + alpha/256 (separate attribute)
    unsigned bc=g->borderColor;
    vb[i+20]=fixed((int)(((bc>>16)&255)*257));
    vb[i+21]=fixed((int)(((bc>>8)&255)*257));
    vb[i+22]=fixed((int)((bc&255)*257));
    vb[i+23]=fixed((g->borderAlpha&255)<<8);
    // constant vector: (0.5, 1.0, 0.0, 2.0) and epsilon
    vb[i+24]=0x3f000000;vb[i+25]=0x3f800000;vb[i+26]=0;vb[i+27]=0x40000000;
    vb[i+28]=fixed(66);vb[i+29]=0;vb[i+30]=0;vb[i+31]=0;
}
int gpu_comp(const GpuComp *g){
    if(!gpu_ready || gpu_comp_failed)return -1;
    if(!g || g->sw<=0 || g->sh<=0 || g->sw>VRG_SCREEN_W || g->sh>VRG_SCREEN_H ||
       g->x0<0 || g->y0<0 || g->ow<=0 || g->oh<=0 ||
       g->x0+g->ow>g->sw || g->y0+g->oh>g->sh)return -1;
    if(g->ww<=0 || g->wh<=0 || g->srcW<=0 || g->srcH<=0 ||
       g->srcW>VRG_SCREEN_W || g->srcH>VRG_SCREEN_H)return -1;
    if(g->alpha<0 || g->shadow<0 || g->borderAlpha<0)return -1;
    if(g->alpha>256 || g->shadow>256 || g->borderAlpha>256 || g->radius<0 || g->shadowR<0)return -1;
    if(!comp_init()){gpu_comp_failed=1;logline("VirGL compositor init failed");return -1;}
    int rk=comp_res_get((unsigned)g->sw,(unsigned)g->sh);
    if(rk<0){gpu_comp_failed=1;return -1;}
    CompRes *r=&comp_cache[rk];
    // build quad (two triangles, 6 vertices, 128-byte stride)
    u32 vb[6*32];unsigned n=0;
    int x1=g->x0+g->ow,y1=g->y0+g->oh;
    comp_vertex(vb,&n,g->sw,g->sh,g->x0,g->y0,g);
    comp_vertex(vb,&n,g->sw,g->sh,g->x0,y1,g);
    comp_vertex(vb,&n,g->sw,g->sh,x1,y1,g);
    comp_vertex(vb,&n,g->sw,g->sh,g->x0,g->y0,g);
    comp_vertex(vb,&n,g->sw,g->sh,x1,y1,g);
    comp_vertex(vb,&n,g->sw,g->sh,x1,g->y0,g);
    unsigned t0=clock_now();
    unsigned goff=(unsigned)(g->y0*(int)g->sw+g->x0)*4;
    if(!(g->flags&1u)){
        if(!transfer3d(0x205,10,0,0,(u32)g->srcW,(u32)g->srcH,(u32)g->srcW*4,0))goto fail;
    }
    if(!transfer3d(0x205,r->bres,(u32)g->x0,(u32)g->y0,(u32)g->ow,(u32)g->oh,(u32)g->sw*4,goff))goto fail;
    unsigned t1=clock_now();gpu_copy_time+=t1-t0;
    begin(0x207,1);pos=8;
    EMIT(CMD(2,1,1),12,CMD(2,2,1),13,CMD(2,3,1),14,CMD(2,5,1),46);
    EMIT(CMD(31,0,2),50,0,CMD(31,0,2),51,1);
    EMIT(CMD(5,0,3),1,0,r->surf);
    EMIT(CMD(4,0,7),0,fixed((int)g->sw*32768),fixed((int)g->sh*32768),0x3f000000,
         fixed((int)g->sw*32768),fixed((int)g->sh*32768),0x3f000000);
    EMIT(CMD(10,0,4),1,0,r->view,62);
    EMIT(CMD(18,0,4),1,0,60,60);
    EMIT(CMD(6,0,3),128,0,40);
    EMIT(CMD(9,0,11+192),40,0,2,0,0,0,0,0,768,1,1);
    append(vb,192);
    EMIT(CMD(8,0,12),0,6,4,0,1,0,0,0,0,0,5,0);
    if(!submit())goto fail;
    unsigned t2=clock_now();gpu_draw_time+=t2-t1;
    if(!transfer3d(0x206,r->dres,(u32)g->x0,(u32)g->y0,(u32)g->ow,(u32)g->oh,(u32)g->sw*4,goff))goto fail;
    unsigned t3=clock_now();gpu_copy_time+=t3-t2;
    gpu_frames++;gpu_triangles+=2;
    return 0;
fail:
    gpu_comp_failed=1;
    logline("VirGL compositor command failed");
    return -1;
}
