// SigView: independent, draggable windows for Windows-style digital signature
// details and certificate inspection. Launched dynamically by Atlas through
// the SIGVIEW syscall; each window is an ordinary DWM top-level window.
#include "ui.h"
enum { W=468,H=536 };
static u32 *const surface=(void*)PKGSURF;
static SigViewInfo view;
static int tab,advSel,certTab;

static int text_w(const char *s,int zh,int asc){
    int w=0;
    for(;*s;s++){u8 c=(u8)*s;if((c&0xc0)==0x80)continue;w+=c>=0x80?zh:asc;}
    return w;
}
static int slen(const char *s){int n=0;while(s[n])n++;return n;}
static int copytext(char *d,int n,const char *s){while(*s)d[n++]=*s++;return n;}
static const char *sig_state_label(unsigned st){
    return st==SIGSTATUS_TRUSTED?"受信任":st==SIGSTATUS_UNKNOWN?"自签名":st==SIGSTATUS_INVALID?"签名无效":"无签名";
}
static u32 sig_state_color(unsigned st){
    return st==SIGSTATUS_TRUSTED?0x0058a6:st==SIGSTATUS_INVALID?0xc32943:st==SIGSTATUS_UNKNOWN?0xa15a00:DIM;
}
static void draw_clipped(int x,int y,const char *s,int maxw,u32 color){
    if(text_w(s,15,8)<=maxw){label(x,y,s,color,0);return;}
    char buf[96];int bn=0,w=0;
    while(*s && bn<88){
        u8 c=(u8)*s;int cl=1;
        if((c&0xe0)==0xc0)cl=2;else if((c&0xf0)==0xe0)cl=3;else if((c&0xf8)==0xf0)cl=4;
        int cw=c>=0x80?15:8;
        if(w+cw+24>maxw)break;
        for(int k=0;k<cl && s[k];k++)buf[bn++]=s[k];
        s+=cl;w+=cw;
    }
    buf[bn++]='.';buf[bn++]='.';buf[bn++]='.';buf[bn]=0;
    label(x,y,buf,color,0);
}
static void hexstr(const unsigned char *b,int n,char *out){
    static const char h[]="0123456789ABCDEF";
    for(int i=0;i<n;i++){out[i*2]=h[b[i]>>4];out[i*2+1]=h[b[i]&15];}
    out[n*2]=0;
}
static void fmt_date(unsigned t,char *out){
    char tmp[32];ui_fmt_time(t,tmp);
    int i=0;while(tmp[i] && tmp[i]!=' '){out[i]=tmp[i];i++;}
    out[i]=0;
}
static void draw_cert_icon(int x,int y,int w,int h){
    int sz=w<h?w:h;
    icon(x+(w-sz)/2,y+(h-sz)/2,23,sz);
}
static void draw_btn(int x,int y,int w,int h,const char *s,u32 bg,u32 fg){
    box(x,y,w,h,8,0xc5d0df);
    box(x+1,y+1,w-2,h-2,7,bg);
    int tw=text_w(s,16,8);
    label(x+(w-tw)/2,y+(h-20)/2,s,fg,1);
}
static void group_box(int x,int y,int w,int h,const char *title){
    box(x,y,w,h,9,0xcbd5e2);
    box(x+1,y+1,w-2,h-2,8,WHITE);
    label(x+16,y+10,title,INK,0);
}
static void draw_field(int x,int y,int w,int h,const char *s,u32 bg){
    box(x,y,w,h,6,0xb9c6d8);
    box(x+1,y+1,w-2,h-2,5,bg);
    draw_clipped(x+10,y+7,s,w-20,INK);
}
static SignatureEntry *cur_sig(void){
    if(!view.query.count || view.req.sigIndex>=view.query.count || view.req.sigIndex>=SIG_MAX)return 0;
    return &view.query.sig[view.req.sigIndex];
}
static void render_detail(void){
    box(0,0,W,H,0,0xf5f7fb);
    SignatureEntry *e=cur_sig();
    if(!e){
        label(24,110,"没有可显示的数字签名。",DIM,1);
        box(0,H-72,W,1,0,LINE);
        draw_btn(W-20-86,H-56,86,36,"确定",0xeef2fa,INK);
        return;
    }
    int good=e->status==SIGSTATUS_TRUSTED;
    int bad=e->status==SIGSTATUS_INVALID;
    u32 sc=sig_state_color(e->status);
    // Windows-style General / Advanced tabs.
    label(22,10,"常规",tab==0?INK:DIM,1);
    label(98,10,"高级",tab==1?INK:DIM,1);
    if(tab==0)box(16,32,44,3,1,BLUE);
    else box(92,32,44,3,1,BLUE);
    box(16,36,W-32,1,0,LINE);
    const char *signer=e->signer[0]?e->signer:"未知签名者";
    if(tab==0){
        draw_cert_icon(20,52,44,46);
        label(80,48,"数字签名信息",INK,1);
        label(80,74,good?"此数字签名正常。":bad?"此数字签名无效。":"此数字签名不受信任。",good?INK:sc,0);
        // Signer information group; first field sits noticeably below the group title.
        int gx=14,gy=108,gw=W-28,gh=202;
        group_box(gx,gy,gw,gh,"签名者信息(S)");
        char name[64],when[48];
        int nn=0;while(signer[nn] && nn<60){name[nn]=signer[nn];nn++;}name[nn]=0;
        if(e->signedTime)ui_fmt_time(e->signedTime,when);
        else{int m=0;const char *z="无签名时间";while(*z)when[m++]=*z++;when[m]=0;}
        label(gx+16,gy+58,"名称:",INK,0);
        draw_field(gx+86,gy+49,338,32,name,0xf8fafd);
        label(gx+16,gy+99,"电子邮件:",INK,0);
        draw_field(gx+86,gy+90,338,32,"不可用",0xf2f4f8);
        label(gx+16,gy+140,"签名时间:",INK,0);
        draw_field(gx+86,gy+131,338,32,when,0xf8fafd);
        draw_btn(W-24-132,gy+168,132,30,"查看证书(V)",0xeef2fa,INK);
        // Countersignature / timestamp group.
        int cgx=14,cgy=320,cgw=W-28,cgh=126;
        group_box(cgx,cgy,cgw,cgh,"副署(U)");
        int tx=28,ty=350,tw=412,th=56;
        box(tx,ty,tw,th,4,0xb9c6d8);
        box(tx+1,ty+1,tw-2,th-2,3,WHITE);
        box(tx+1,ty+1,tw-2,22,2,0xf0f4fa);
        label(tx+8,ty+5,"签名者姓名",DIM,0);
        box(tx+124,ty+1,1,22,0,0xd3dce8);
        label(tx+132,ty+5,"电子邮件地址",DIM,0);
        box(tx+252,ty+1,1,22,0,0xd3dce8);
        label(tx+260,ty+5,"时间戳",DIM,0);
        draw_clipped(tx+8,ty+29,name,112,INK);
        label(tx+132,ty+29,"不可用",INK,0);
        if(e->timestampOk && e->timestampTime){char ts[40];ui_fmt_time(e->timestampTime,ts);draw_clipped(tx+260,ty+29,ts,144,INK);}
        else if(e->signedTime){char ts[40];ui_fmt_time(e->signedTime,ts);draw_clipped(tx+260,ty+29,ts,144,INK);}
        else label(tx+260,ty+29,"不可用",DIM,0);
        draw_btn(W-24-118,408,118,28,"详细信息(D)",0xeef2fa,INK);
    }else{
        label(18,50,"签名详细信息(S):",INK,0);
        char serial[40],thumb[40],d8[24],digest[48],issuer[64],tsb[64];
        hexstr(e->serial,16,serial);hexstr(e->thumb,16,thumb);hexstr(e->thumb,8,d8);
        int dn=0;const char *dp="04 20 ";while(*dp)digest[dn++]=*dp++;
        const char *q=d8;while(*q)digest[dn++]=*q++;digest[dn++]='.';digest[dn++]='.';digest[dn++]='.';digest[dn]=0;
        const char *is=e->issuer[0]?e->issuer:"未知颁发者";
        int in=0;while(*is && in<60)issuer[in++]=*is++;issuer[in]=0;
        if(e->timestampOk && e->timestampTime){
            char tb[40];ui_fmt_time(e->timestampTime,tb);
            int m=0;const char *z="时间戳 ";while(*z)tsb[m++]=*z++;
            z=tb;while(*z)tsb[m++]=*z++;z=" 已验证";while(*z)tsb[m++]=*z++;tsb[m]=0;
        }else{int m=0;const char *z="未提供有效时间戳";while(*z)tsb[m++]=*z++;tsb[m]=0;}
        const char *fields[12]={"版本","颁发者","序列号","摘要算法","摘要加密算法","经过验证的属性","  内容类型","  1.3.6.1.4.1.31...","  消息摘要","  1.3.6.1.4.1.31...","未经身份验证的属性","  时间戳"};
        const char *vals[12]={"V2",issuer,serial,"sha256","RSA","","06 0a 2b 06 01 04 01 82 37...","30 0c 06 0a 2b 06 01 04 01...",digest,"30 4a a0 24 80 22 00 4d 00...","",tsb};
        int tx=16,ty=72,tw=W-32,th=292;
        box(tx,ty,tw,th,6,0xb9c6d8);
        box(tx+1,ty+1,tw-2,th-2,5,0xffffff);
        box(tx+1,ty+1,tw-2,26,2,0xf0f4fa);
        label(tx+8,ty+6,"字段",DIM,0);
        label(tx+134,ty+6,"值",DIM,0);
        box(tx+126,ty+1,1,26,0,0xd3dce8);
        int sel=advSel;if(sel<0||sel>11)sel=0;
        for(int i=0;i<12;i++){
            int ry=ty+27+i*22;
            if(i==sel){
                box(tx+2,ry, tw-16, 21, 2, 0xe7f1fc);
                box(tx+2,ry, 3, 21, 1, BLUE);
            }
            u32 fc=(i==5||i==10)?BLUE:INK;
            draw_clipped(tx+8,ry+3,fields[i],118,fc);
            draw_clipped(tx+134,ry+3,vals[i],tw-172,INK);
        }
        label(18,384,"值(V):",INK,0);
        box(16,400,W-32,70,7,0xb9c6d8);
        box(17,401,W-34,68,6,WHITE);
        draw_clipped(26,412,vals[sel],W-52,INK);
        if(text_w(vals[sel],15,8)>W-52)draw_clipped(26,434,vals[sel]+32,W-52,INK);
    }
    box(0,H-76,W,1,0,LINE);
    draw_btn(W-20-86,H-62,86,36,"确定",0xeef2fa,INK);
}
static void draw_cert_node(int x,int y,int w,const char *tag,const char *name,const char *state,const char *l2,const char *l3,u32 chip,u32 stateCol){
    box(x,y,w,68,9,0xbfcbd9);
    box(x+1,y+1,w-2,66,8,WHITE);
    box(x,y+14,4,40,2,chip);
    int tw=text_w(tag,15,8);
    box(x+14,y+7,tw+16,22,6,chip);
    label(x+22,y+9,tag,WHITE,0);
    draw_clipped(x+14+tw+24,y+8,name,210,INK);
    int sw=text_w(state,15,8);
    label(x+w-14-sw,y+9,state,stateCol,0);
    draw_clipped(x+14,y+32,l2,w-28,DIM);
    draw_clipped(x+14,y+49,l3,w-28,DIM);
}
static void render_cert(void){
    box(0,0,W,H,0,0xf5f7fb);
    SignatureEntry *e=cur_sig();
    if(!e){
        label(24,110,"没有可显示的证书。",DIM,1);
        box(0,H-76,W,1,0,LINE);
        draw_btn(W-20-86,H-62,86,36,"关闭",0xeef2fa,INK);
        return;
    }
    int good=e->status==SIGSTATUS_TRUSTED;
    int bad=e->status==SIGSTATUS_INVALID;
    u32 sc=sig_state_color(e->status);
    const char *signer=e->signer[0]?e->signer:"未知签名者";
    const char *issuer=e->issuer[0]?e->issuer:"未知颁发者";
    draw_cert_icon(20,16,44,46);
    label(78,12,signer,INK,2);
    label(78,42,good?"代码签名证书 - 内置根 CA 信任":bad?"签名无效 - 证书链验证失败":"自签名证书 - 不受信任",sc,0);
    char trustline[140];int tl=0;tl=copytext(trustline,tl,"颁发者: ");tl=copytext(trustline,tl,issuer);trustline[tl]=0;
    draw_clipped(78,62,trustline,W-98,DIM);
    const char *tabs[3]={"常规","详细信息","证书路径"};
    int tx[3]={22,98,206};
    for(int k=0;k<3;k++){
        label(tx[k],86,tabs[k],certTab==k?INK:DIM,1);
        if(certTab==k)box(tx[k]-6,108,text_w(tabs[k],16,8)+12,3,1,BLUE);
    }
    box(16,114,W-32,1,0,LINE);
    int cx=16,cy=122,cw=W-32,ch=326;
    box(cx,cy,cw,ch,8,0xb9c6d8);
    box(cx+1,cy+1,cw-2,ch-2,7,WHITE);
    if(certTab==0){
        char valid[64];
        if(good){int m=0;const char *z="2026/1/1 至 2036/1/1";while(*z)valid[m++]=*z++;valid[m]=0;}
        else if(e->signedTime){fmt_date(e->signedTime,valid);int m=slen(valid);const char *z="（签名时）";while(*z)valid[m++]=*z++;valid[m]=0;}
        else{int m=0;const char *z="-";while(*z)valid[m++]=*z++;valid[m]=0;}
        const char *labels[]={"证书名称","颁发给","颁发者","有效期","公钥","信任状态","说明"};
        const char *vals[]={signer,signer,issuer,valid,"RSA-2048（e=65537）",sig_state_label(e->status),
            good?"此证书由系统内置根证书直接签发并验证":
            bad?"签名摘要或时间戳校验失败，证书不受信任":"签发者不在系统内置受信任根证书列表中"};
        for(int i=0;i<7;i++){
            int yy=cy+20+i*40;
            label(cx+16,yy,labels[i],DIM,0);
            draw_clipped(cx+114,yy,vals[i],cw-130,i==5?sc:INK);
        }
    }else if(certTab==1){
        char serial[40],thumb[40],tb[40],tsb[80];
        hexstr(e->serial,16,serial);hexstr(e->thumb,16,thumb);
        if(e->signedTime)ui_fmt_time(e->signedTime,tb);else{tb[0]='-';tb[1]=0;}
        if(e->timestampOk && e->timestampTime){char t2[40];ui_fmt_time(e->timestampTime,t2);int m=copytext(tsb,0,t2);m=copytext(tsb,m,"  已验证");tsb[m]=0;}
        else{int m=0;const char *z="未验证或未提供";while(*z)tsb[m++]=*z++;tsb[m]=0;}
        const char *labels[]={"版本","序列号","签名算法","摘要算法","公钥","颁发者","使用者","公钥指纹","签名时间","时间戳","状态"};
        const char *vals[]={"V3",serial,"SHA256withRSA","SHA-256","RSA 2048 位（e=65537）",issuer,signer,thumb,tb,tsb,sig_state_label(e->status)};
        for(int i=0;i<11;i++){
            int yy=cy+18+i*27;
            label(cx+16,yy,labels[i],DIM,0);
            draw_clipped(cx+130,yy,vals[i],cw-144,i==10?sc:INK);
        }
    }else{
        int nx=cx+12,nw=cw-24;
        char ser[40];
        if(good){
            int ny=cy+10;
            draw_cert_node(nx,ny,nw,"根证书","Statky Development CA","内置受信任根 CA",
                "序列号 6E634CF573735404E83E3F59F4A98199","有效期 2026/1/1 至 2036/1/1",BLUE,BLUE);
            box(nx+34,ny+70,2,14,1,0xb8c5d8);label(nx+44,ny+68,"签发",DIM,0);
            ny+=86;
            hexstr(e->serial,16,ser);
            char l2[80];int m=copytext(l2,0,"序列号 ");m=copytext(l2,m,ser);l2[m]=0;
            draw_cert_node(nx,ny,nw,"代码签名证书",signer,"受系统信任",l2,"RSA-2048 / SHA-256 · 根证书签发",BLUE,BLUE);
            box(nx+34,ny+70,2,14,1,0xb8c5d8);label(nx+44,ny+68,"时间戳",DIM,0);
            ny+=86;
            char tsline[80];
            if(e->timestampOk && e->timestampTime){char t2[40];ui_fmt_time(e->timestampTime,t2);int r=copytext(tsline,0,"时间戳 ");r=copytext(tsline,r,t2);r=copytext(tsline,r," 已验证");tsline[r]=0;}
            else{int r=0;const char *z2="时间戳未验证或未提供";while(*z2)tsline[r++]=*z2++;tsline[r]=0;}
            draw_cert_node(nx,ny,nw,"时间戳机构","Statky Timestamp Authority",e->timestampOk?"已验证":"未验证",
                "序列号 A86D07A0D37996246BBA4585B441FAB3",tsline,e->timestampOk?BLUE:0xa15a00,e->timestampOk?BLUE:0xa15a00);
            box(cx+12,cy+266,cw-24,44,8,0xeaf4ff);
            label(cx+24,cy+280,"证书链已验证至系统内置受信任根 CA。",0x0058a6,0);
        }else{
            int ny=cy+10;
            hexstr(e->serial,16,ser);
            char l2[80];int m=copytext(l2,0,"序列号 ");m=copytext(l2,m,ser);l2[m]=0;
            draw_cert_node(nx,ny,nw,"自签名证书",signer,"不受信任",l2,"证书链未连接到内置根 CA",0xa15a00,0xa15a00);
            box(nx+34,ny+70,2,14,1,0xb8c5d8);label(nx+44,ny+68,"系统内置根证书",DIM,0);
            ny+=86;
            draw_cert_node(nx,ny,nw,"根证书","Statky Development CA","未被此证书信任",
                "序列号 6E634CF573735404E83E3F59F4A98199","有效期 2026/1/1 至 2036/1/1",0x8b96a8,0x8b96a8);
            box(cx+12,cy+238,cw-24,58,8,0xfff6e0);
            label(cx+24,cy+250,"证书路径不完整：无法验证到内置 CA。",0xa15a00,0);
            label(cx+24,cy+272,"因此发布者被标记为未知，不受系统信任。",0xa15a00,0);
        }
    }
    box(0,H-76,W,1,0,LINE);
    draw_btn(W-20-86,H-62,86,36,"关闭",0xeef2fa,INK);
}
static void render(void){
    if(view.req.kind==SIGVIEW_CERT)render_cert();
    else render_detail();
}
static void quit(void){
    call(EXIT,0);
}
static int handle_click(int x,int y){
    if(view.req.kind==SIGVIEW_CERT){
        if(hit(x,y,14,74,68,40)){certTab=0;return 1;}
        if(hit(x,y,90,74,96,40)){certTab=1;return 1;}
        if(hit(x,y,198,74,112,40)){certTab=2;return 1;}
        if(hit(x,y,W-20-86,H-62,86,36)){quit();return 0;}
        return 0;
    }
    if(hit(x,y,12,0,72,38)){tab=0;return 1;}
    if(hit(x,y,88,0,72,38)){tab=1;return 1;}
    if(hit(x,y,W-20-86,H-62,86,36)){quit();return 0;}
    if(tab==0){
        if(hit(x,y,W-24-132,108+168,132,30)){
            sigview_open(view.req.vol,view.req.inode,view.req.sigIndex,SIGVIEW_CERT);
            return 0;
        }
        if(hit(x,y,W-24-118,408,118,28)){tab=1;return 1;}
        return 0;
    }
    for(int i=0;i<12;i++){
        if(hit(x,y,18,72+27+i*22,W-40,22)){advSel=i;return 1;}
    }
    return 0;
}
void app(void){
    for(unsigned k=0;k<sizeof view;k++)((u8*)&view)[k]=0;
    if(sigview_get(&view)){
        call(EXIT,0);return;
    }
    tab=0;advSel=0;certTab=2;
    const char *title=view.req.kind==SIGVIEW_CERT?"证书":"数字签名详细信息";
    if(create_window(title,W,H,23)){
        call(EXIT,0);return;
    }
    target(surface,W,H);
    render();
    call(COMMIT,(u32)surface);
    for(;;){
        unsigned e;
        int dirty=0,seen=0;
        while((e=call(EVENT,0))){
            seen=1;
            if(e==27){quit();return;}
            if(e&CLICK){
                int x=e&4095,y=(e>>12)&4095;
                if(handle_click(x,y))dirty=1;
            }
        }
        if(dirty)render();
        // Re-commit even for non-redraw clicks: COMMIT clears the kernel's
        // pending-input heartbeat, so the window is never flagged unresponsive.
        if(dirty || seen)call(COMMIT,(u32)surface);
        call(WAIT,0);
    }
}
