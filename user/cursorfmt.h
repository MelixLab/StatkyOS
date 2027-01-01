#pragma once
// Windows cursor (.cur) and animated cursor (.ani) loader for Prism.
// Included after ui.h / cursorcfg.h in dwm.c.  Frames are decoded on demand
// from the StatFS volume so a theme with hundreds of frames costs no heap.
#include "cursorcfg.h"
typedef struct { u32 inode,size; u8 kind; } CfFile;
static CfFile cf_files[CF_ROLES];
static char cf_theme[64];
static int cf_size=48;
static int cf_initDone;
static unsigned cf_lastPoll;
typedef struct {
    int active;u32 inode;u8 kind;
    int w,h,hotX,hotY;
    int nFrames,nIcons,nSteps;
    int rate[64],seq[64];
    u32 iconOff[64],iconSize[64];
    int step;unsigned frameAt;
} CfAni;
static CfAni cf_cur;
static u32 cf_pix[256*256];
static u8 cf_raw[280000];
static u32 cf_le32(const u8 *p){return (u32)p[0]|((u32)p[1]<<8)|((u32)p[2]<<16)|((u32)p[3]<<24);}
static int cf_le16(const u8 *p){return (int)((u32)p[0]|((u32)p[1]<<8));}
static int cf_has(const char *s,const char *t){
    for(int i=0;s[i];i++){
        int k=0;while(t[k] && s[i+k]==t[k])k++;
        if(!t[k])return 1;
    }
    return 0;
}
static int cf_role_of(const char *name){
    char b[28];int n=0;
    while(name[n] && n<27){b[n]=(char)cc_low((u8)name[n]);n++;}
    b[n]=0;
    int dot=n;for(int i=n-1;i>=0;i--)if(b[i]=='.'){dot=i;break;}
    b[dot]=0;
    if(cf_has(b,"unavail")||cf_has(b,"nodrop")||cf_has(b,"forbid"))return CF_UNAVAIL;
    if(cf_has(b,"handwrit")||cf_has(b,"pen"))return CF_HAND;
    if(cf_has(b,"work")||cf_has(b,"appstart")||cf_has(b,"background"))return CF_WORKING;
    if(cf_has(b,"busy")||cf_has(b,"wait"))return CF_BUSY;
    if(cf_has(b,"help")||cf_has(b,"question"))return CF_HELP;
    if(cf_has(b,"text")||cf_has(b,"ibeam")||cf_has(b,"beam"))return CF_TEXT;
    if(cf_has(b,"dgn1")||cf_has(b,"nwse")||cf_has(b,"diag1"))return CF_DGN1;
    if(cf_has(b,"dgn2")||cf_has(b,"nesw")||cf_has(b,"diag2"))return CF_DGN2;
    if(cf_has(b,"vert")||cf_has(b,"sizens"))return CF_VERT;
    if(cf_has(b,"horz")||cf_has(b,"sizewe"))return CF_HORZ;
    if(cf_has(b,"cross"))return CF_CROSS;
    if(cf_has(b,"move")||cf_has(b,"sizeall"))return CF_MOVE;
    if(cf_has(b,"alternate"))return CF_ALT;
    if(cf_has(b,"person")||cf_has(b,"people"))return CF_PERSON;
    if(cf_has(b,"loc")||cf_has(b,"pin")||cf_has(b,"place"))return CF_LOC;
    if(cf_has(b,"link")||cf_has(b,"hand")||cf_has(b,"pointing"))return CF_LINK;
    if(cf_has(b,"arrow")||cf_has(b,"pointer")||cf_has(b,"normal")||cf_has(b,"default")||cf_has(b,"standard"))return CF_ARROW;
    return -1;
}
static void cf_scan(void){
    for(int i=0;i<CF_ROLES;i++){cf_files[i].inode=0;cf_files[i].size=0;cf_files[i].kind=0;}
    if(!cf_theme[0] || cc_ieq(cf_theme,"default"))return;
    u32 din=0,ds=0;u8 dt=0;
    if(cc_lookup(cf_theme,&din,&dt,&ds)<0 || dt!=FS_DIR)return;
    cc_req.vol=0;cc_req.parent=din;cc_req.count=0;cc_req.result=0;
    if(call(FSTABLE,(u32)&cc_req) || cc_req.result<0)return;
    for(unsigned i=0;i<cc_req.count;i++){
        FsEntry *e=&cc_req.entries[i];
        if(e->type!=FS_FILE)continue;
        int kind=cc_ends(e->name,".ani")?2:cc_ends(e->name,".cur")?1:0;
        if(!kind)continue;
        int r=cf_role_of(e->name);
        if(r<0||cf_files[r].kind)continue;
        cf_files[r].inode=e->inode;cf_files[r].size=e->size;cf_files[r].kind=(u8)kind;
    }
}
static void cf_invalidate(void){cf_cur.active=0;cf_cur.w=0;}// Poll the configuration file about once a second.  Returns 1 when the theme
// or the display size changed so the caller can repaint the pointer.
static int cf_poll(unsigned now){
    if(cf_initDone && (unsigned)(now-cf_lastPoll)<100)return 0;
    cf_lastPoll=now;
    char path[64];int size=48;
    if(cc_read_config(path,sizeof path,&size)<0){path[0]=0;size=48;}
    if(cf_initDone && size==cf_size && cc_ieq(path,cf_theme))return 0;
    int first=!cf_initDone;
    for(int i=0;i<64;i++){cf_theme[i]=path[i];if(!path[i])break;}
    cf_size=size;cf_initDone=1;
    cf_scan();cf_invalidate();
    return first?0:1;
}
// Parse the ICONDIR of a cursor image (a .cur file or an icon chunk inside an
// .ani frame).  Returns the DIB offset relative to the whole cursor file.
static int cf_cur_header(u32 inode,u32 base,u32 span,int *w,int *h,int *hx,int *hy,u32 *dibOff){
    if(span<22)return -1;
    u32 hdrN=6+16*8;if(hdrN>span)hdrN=span;if(hdrN>sizeof cf_raw)hdrN=sizeof cf_raw;
    if(cc_read_at(inode,base,cf_raw,hdrN)!=(int)hdrN)return -2;
    if(cf_le16(cf_raw)!=0)return -3;
    int typ=cf_le16(cf_raw+2),cnt=cf_le16(cf_raw+4);
    if((typ!=1 && typ!=2) || cnt<1)return -4;
    int best=-1,bestArea=0,bestBpp=0;
    for(int i=0;i<cnt && (u32)(6+i*16+16)<=hdrN;i++){
        const u8 *e=cf_raw+6+i*16;
        int ew=e[0]?e[0]:256,eh=e[1]?e[1]:256;
        int ex=(typ==2)?cf_le16(e+4):0,ey=(typ==2)?cf_le16(e+6):0;
        u32 bytes=cf_le32(e+8),off=cf_le32(e+12);
        if(ew<1 || ew>256 || eh<1 || eh>256)continue;
        if(off+40>span || bytes<40)continue;
        u8 dh[40];if(cc_read_at(inode,base+off,dh,40)!=40)continue;
        u32 bi=cf_le32(dh);int bpp=cf_le16(dh+14);
        if(bi<40 || bi>256 || (bpp!=32 && bpp!=24))continue;
        int area=ew*eh;
        if(area>bestArea || (area==bestArea && bpp>bestBpp)){
            best=(int)i;bestArea=area;bestBpp=bpp;
            *w=ew;*h=eh;*hx=ex;*hy=ey;*dibOff=base+off;
        }
    }
    return best<0?-5:0;
}
static int cf_show_frame(u32 inode,u32 base,u32 span,unsigned now){
    int w=0,h=0,hx=0,hy=0;u32 dib=0;
    int hr=cf_cur_header(inode,base,span,&w,&h,&hx,&hy,&dib);
    if(hr<0)return -30+hr;
    u8 dh[40];if(cc_read_at(inode,dib,dh,40)!=40)return -11;
    int bpp=cf_le16(dh+14);
    if(bpp!=32 && bpp!=24)return -12; 
    int rowB=bpp==32?w*4:((w*3+3)&~3);
    u32 dataN=(u32)rowB*(u32)h;
    int maskRow=((w+31)/32)*4;
    u32 maskN=(u32)maskRow*(u32)h;
    int hasMask=dib+40+dataN+maskN<=base+span;
    if(dataN+maskN>(u32)sizeof cf_raw)return -13;
    if(hasMask){
        if(cc_read_at(inode,dib+40,cf_raw,dataN+maskN)!=(int)(dataN+maskN))return -14;
    }else{
        maskN=0;
        if(dataN>(u32)sizeof cf_raw)return -13;
        if(cc_read_at(inode,dib+40,cf_raw,dataN)!=(int)dataN)return -14;
    }
    int hasAlpha=0;
    if(bpp==32){
        for(int y=0;y<h && !hasAlpha;y++)for(int x=0;x<w;x++)
            if(cf_raw[(u32)y*rowB+(u32)x*4+3]){hasAlpha=1;break;}
    }
    for(int y=0;y<h;y++){
        const u8 *row=cf_raw+(u32)(h-1-y)*rowB;
        const u8 *mrow=hasMask?cf_raw+dataN+(u32)(h-1-y)*maskRow:0;
        for(int x=0;x<w;x++){
            int a=255,b=0,g=0,r=0;
            if(bpp==32){b=row[x*4];g=row[x*4+1];r=row[x*4+2];a=row[x*4+3];}
            else{b=row[x*3];g=row[x*3+1];r=row[x*3+2];}
            int transparent=0;
            if(mrow && (bpp==24 || !hasAlpha))transparent=(mrow[x>>3]>>(7-(x&7)))&1;
            if(!hasAlpha && bpp==32 && mrow)transparent=(mrow[x>>3]>>(7-(x&7)))&1;
            if(bpp==32 && hasAlpha)transparent=0;
            if(transparent || a==0)cf_pix[(u32)y*w+x]=0;
            else cf_pix[(u32)y*w+x]=((u32)a<<24)|(((u32)r*(u32)a/255)<<16)|
                                     (((u32)g*(u32)a/255)<<8)|((u32)b*(u32)a/255);
        }
    }
    cf_cur.w=w;cf_cur.h=h;cf_cur.hotX=hx;cf_cur.hotY=hy;cf_cur.frameAt=now;
    return 0;
}
static int cf_parse_cur(u32 inode,u32 fileSize,unsigned now){
    cf_cur.nFrames=0;cf_cur.nIcons=0;cf_cur.nSteps=0;
    cf_cur.iconOff[0]=0;cf_cur.iconSize[0]=fileSize;
    cf_cur.nIcons=1;cf_cur.nFrames=1;cf_cur.nSteps=1;cf_cur.step=0;
    cf_cur.rate[0]=0x7fffffff;cf_cur.seq[0]=0;
    return cf_show_frame(inode,0,fileSize,now);
}
static void cf_save_u32(const u8 *p,int n,int *out){
    for(int i=0;i<n;i++)out[i]=(int)cf_le32(p+i*4);
}
static int cf_parse_ani(u32 inode,u32 fileSize,unsigned now){
    u8 h[12];
    if(fileSize<12 || cc_read_at(inode,0,h,12)!=12)return -1;
    if(h[0]!='R'||h[1]!='I'||h[2]!='F'||h[3]!='F'||h[8]!='A'||h[9]!='C'||h[10]!='O'||h[11]!='N')return -1;
    int nFrames=0,nSteps=0,defRate=10,haveRate=0,haveSeq=0;
    cf_cur.nIcons=0;cf_cur.nFrames=0;cf_cur.nSteps=0;
    u32 pos=12;
    while(pos+8<=fileSize){
        u8 ch[8];
        if(cc_read_at(inode,pos,ch,8)!=8)break;
        u32 sz=cf_le32(ch+4);
        if(sz>fileSize-pos-8)sz=fileSize-pos-8;
        if(ch[0]=='a'&&ch[1]=='n'&&ch[2]=='i'&&ch[3]=='h'&&sz>=36){
            u8 a[36];if(cc_read_at(inode,pos+8,a,36)==36){
                nFrames=(int)cf_le32(a+4);nSteps=(int)cf_le32(a+8);defRate=(int)cf_le32(a+28);
            }
        }else if(ch[0]=='r'&&ch[1]=='a'&&ch[2]=='t'&&ch[3]=='e'&&sz>=4){
            int n=(int)(sz/4);if(n>64)n=64;
            u8 r[256];if(n*4>(int)sizeof r)n=(int)(sizeof r/4);
            if(cc_read_at(inode,pos+8,r,(u32)n*4)==n*4)cf_save_u32(r,n,cf_cur.rate);
            haveRate=n;
        }else if(ch[0]=='s'&&ch[1]=='e'&&ch[2]=='q'&&ch[3]==' '&&sz>=4){
            int n=(int)(sz/4);if(n>64)n=64;
            u8 q[256];if(n*4>(int)sizeof q)n=(int)(sizeof q/4);
            if(cc_read_at(inode,pos+8,q,(u32)n*4)==n*4)cf_save_u32(q,n,cf_cur.seq);
            haveSeq=n;
        }else if(ch[0]=='L'&&ch[1]=='I'&&ch[2]=='S'&&ch[3]=='T'&&sz>=4){
            u8 lt[4];
            if(cc_read_at(inode,pos+8,lt,4)==4 && lt[0]=='f'&&lt[1]=='r'&&lt[2]=='a'&&lt[3]=='m'){
                u32 sub=pos+12,end=pos+8+sz;
                while(sub+8<=end && cf_cur.nIcons<64){
                    u8 sh[8];
                    if(cc_read_at(inode,sub,sh,8)!=8)break;
                    u32 ssz=cf_le32(sh+4);
                    if(ssz>end-sub-8)ssz=end-sub-8;
                    if(sh[0]=='i'&&sh[1]=='c'&&sh[2]=='o'&&sh[3]=='n'){
                        cf_cur.iconOff[cf_cur.nIcons]=sub+8;
                        cf_cur.iconSize[cf_cur.nIcons]=ssz;
                        cf_cur.nIcons++;
                    }
                    sub+=8+ssz+(ssz&1);
                }
            }
        }
        pos+=8+sz+(sz&1);
    }
    if(cf_cur.nIcons<1)return -20;
    if(nFrames<=0)nFrames=cf_cur.nIcons;
    if(nFrames>cf_cur.nIcons)nFrames=cf_cur.nIcons;
    if(nSteps<=0)nSteps=haveSeq?haveSeq:nFrames;
    if(nSteps>64)nSteps=64;
    if(nSteps<1)return -21;
    if(!haveSeq)for(int i=0;i<nSteps;i++)cf_cur.seq[i]=i%nFrames;
    for(int i=0;i<nSteps;i++)if(cf_cur.seq[i]<0 || cf_cur.seq[i]>=cf_cur.nIcons)cf_cur.seq[i]=i%cf_cur.nIcons;
    if(!haveRate)for(int i=0;i<nSteps;i++)cf_cur.rate[i]=defRate?defRate:10;
    else if(haveRate<nSteps)for(int i=haveRate;i<nSteps;i++)cf_cur.rate[i]=defRate?defRate:10;
    cf_cur.nFrames=nFrames;cf_cur.nSteps=nSteps;cf_cur.step=0;
    return cf_show_frame(inode,cf_cur.iconOff[cf_cur.seq[0]],cf_cur.iconSize[cf_cur.seq[0]],now);
}
// Select a role and decode/advance its frame.  Returns 1 when a Windows
// pointer is available in cf_pix, 0 to fall back to the built-in arrow.
static int cf_prepare(int role,unsigned now){
    if(role<0 || role>=CF_ROLES)role=0;
    CfFile *f=&cf_files[role];
    if(!f->kind){f=&cf_files[0];if(!f->kind)return 0;}
    if(cf_cur.active && cf_cur.inode==f->inode && cf_cur.kind==f->kind){
        if(cf_cur.kind==2 && cf_cur.nSteps>1 && cf_cur.w>0){
            int ticks=cf_cur.rate[cf_cur.step]*100/60;if(ticks<1)ticks=1;
            if((int)(now-cf_cur.frameAt)>=ticks){
                cf_cur.step=(cf_cur.step+1)%cf_cur.nSteps;
                cf_cur.frameAt=now;
                int fi=cf_cur.seq[cf_cur.step];
                int frc=cf_show_frame(f->inode,cf_cur.iconOff[fi],cf_cur.iconSize[fi],now);
                if(frc<0){
                    cf_cur.active=0;cf_cur.w=0;return 0;
                }
            }
        }
        return cf_cur.w>0;
    }
    cf_cur.active=1;cf_cur.inode=f->inode;cf_cur.kind=f->kind;
    cf_cur.w=cf_cur.h=0;cf_cur.nFrames=cf_cur.nSteps=cf_cur.nIcons=0;cf_cur.step=0;cf_cur.frameAt=now;
    int rc=f->kind==1?cf_parse_cur(f->inode,f->size,now):cf_parse_ani(f->inode,f->size,now);
    if(rc<0){cf_cur.active=0;cf_cur.w=0;return 0;}
    return cf_cur.w>0;
}
static int cf_anim_due(unsigned now){
    if(!cf_cur.active || cf_cur.kind!=2 || cf_cur.nSteps<=1 || cf_cur.w<=0)return 0;
    int ticks=cf_cur.rate[cf_cur.step]*100/60;if(ticks<1)ticks=1;
    return (int)(now-cf_cur.frameAt)>=ticks;
}
