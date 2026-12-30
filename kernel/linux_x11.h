// A local X11 core endpoint for TrueColor clients per Linux process.
// All X11 connections of one Linux process share the window registry; resource
// ids are unique per connection so libxcb/libX11 clients can address windows
// created by another connection of the same browser process.
// Keep partial writes separate across X connections. Chrome sends a
// 65568-byte icon property. Reserve larger slots for the primary clients.
enum { X_HEIGHT=480, X_FIRST=0x177000, X_WRITE=0x1A0000, X_QUEUE=8192,
       X_CAP=0x11000, X_SMALL=0x5800, X_LARGE_COUNT=5 };
_Static_assert(X_HEIGHT<=APP_MAX_H && FB_WIDTH*X_HEIGHT*4<=X_FIRST && X_FIRST+X_SMALL<=0x180000,"X11 display/input overlap");
_Static_assert(0x190000+X_CLIENTS*X_QUEUE<=X_WRITE,"X11 reply queues overlap staging");
_Static_assert(X_WRITE+X_LARGE_COUNT*X_CAP+(X_CLIENTS-X_LARGE_COUNT-1)*X_SMALL<=0x200000,"X11 staging exceeds surface");
static unsigned x_capacity(const XClient *x){return x->qi<X_LARGE_COUNT?X_CAP:X_SMALL;}
static unsigned x_offset(const XClient *x){
    if(x->qi==X_CLIENTS-1)return X_FIRST;
    if(x->qi<X_LARGE_COUNT)return X_WRITE+x->qi*X_CAP;
    return X_WRITE+X_LARGE_COUNT*X_CAP+(x->qi-X_LARGE_COUNT)*X_SMALL;
}
// Narrow dialogs can be taller than the root screen. Limit the actual
// backing store by pixel count as well as the compositor's frame height.
_Static_assert(X11_MAX_H>=APP_MAX_H,"compositor height");
static unsigned x_visible_height(unsigned width,unsigned height){
    if(!width)return 0;
    unsigned limit=X_FIRST/(4*width);
    if(limit>X11_MAX_H)limit=X11_MAX_H;
    return height<limit?height:limit;
}
static u8 xrep[1088]; // large synchronous reply
static void x_zero(void *p,unsigned n){volatile u8 *q=p;while(n--)*q++=0;}
static XClient *x_lookup(LinuxState *l,unsigned inode){
    for(unsigned i=0;i<X_CLIENTS;i++)if(l->x[i].slot==inode+1)return &l->x[i];
    return 0;
}
static int x_active(const LinuxState *l){
    for(unsigned i=0;i<X_CLIENTS;i++)if(l->x[i].slot)return 1;
    return 0;
}
static XWin *x_win(LinuxState *l,u32 id,XClient **owner){
    for(unsigned i=0;i<l->nwin;i++)if(l->wins[i].id==id){
        if(owner)*owner=&l->x[l->wins[i].owner];
        return &l->wins[i];
    }
    return 0;
}
static int x_has_gc(XClient *x,u32 id){
    for(unsigned i=0;i<x->ngc;i++)if(x->gcs[i]==id)return 1;
    return 0;
}
static void x_forget(LinuxState *l,XClient *x){
    unsigned qi=x->qi;
    for(unsigned i=0;i<l->nwin;){
        if(l->wins[i].owner==qi){if(l->input_win==l->wins[i].id)l->input_win=0;for(unsigned j=i;j+1<l->nwin;j++)l->wins[j]=l->wins[j+1];l->nwin--;}
        else {l->wins[i].selected[qi]=0;i++;}
    }
}
static int x_connect(LinuxState *l,LinuxFile *fd,u64 addr,u64 len){
    if(!fd || fd->device!=4)return -9;
    if(len<3 || len>110 || !linux_range(addr,len,0))return -22;
    if(*(u16*)addr!=1)return -97;
    const char *p=(void*)(addr+2);
    unsigned i=!p[0];
    const char path[]="/tmp/.X11-unix/X0";
    for(unsigned j=0;j<sizeof path-1;j++,i++)if(i>=len-2 || p[i]!=path[j])return -111;
    if(i<len-2 && p[i])return -111;
    unsigned slot=X_CLIENTS;
    for(unsigned k=0;k<X_CLIENTS;k++)if(!l->x[k].slot){slot=k;break;}
    if(slot==X_CLIENTS){logline("X11 full");return -16;}
    if(sockets[fd->inode].peer!=fd->inode)return -106;
    XClient *xc=&l->x[slot];x_zero(xc,sizeof *xc);xc->slot=fd->inode+1;xc->qi=slot;
    loghex("X11 connected port",slot,0,0);
    return 0;
}
static int x_reply(XClient *x,const u8 *src,unsigned n){
    if(n>X_QUEUE-(x->end-x->start))return -11;
    u8 *q=(void*)(PKGSURF+0x190000+x->qi*X_QUEUE);
    for(unsigned j=0;j<n;j++)q[x->end++%X_QUEUE]=src[j];
    return 0;
}
// Events use the receiving connection's sequence, even for a foreign MapWindow.
static int x_notify_one(XClient *owner,const XWin *w,unsigned type){
    u8 e[32];x_zero(e,sizeof e);
    e[0]=(u8)type;*(u16*)(e+2)=owner->seq;*(u32*)(e+4)=w->id;
    if(type==12){
        if(!(w->selected[owner->qi]&(1u<<15)) || w->cls!=1)return 0;
        *(u16*)(e+12)=w->w;*(u16*)(e+14)=w->h;
    }else{
        if(!(w->selected[owner->qi]&(1u<<17)))return 0;
        *(u32*)(e+8)=w->id;
        if(type==22){
            *(u16*)(e+20)=w->w;*(u16*)(e+22)=w->h;*(u16*)(e+24)=w->border;
        }
    }
    return x_reply(owner,e,sizeof e);
}
static int x_notify(LinuxState *l,const XWin *w,unsigned type){
    for(unsigned i=0;i<X_CLIENTS;i++){
        if(l->x[i].slot && x_notify_one(l->x+i,w,type))return -11;
    }
    return 0;
}
static int x_setup(XClient *x){
    u8 data[128]={0};
    data[0]=1;data[2]=11;data[6]=30;
    *(u32*)(data+8)=1;*(u32*)(data+12)=0x200000u+x->qi*0x200000u;*(u32*)(data+16)=0x1fffff;
    data[24]=6;*(u16*)(data+26)=x_capacity(x)/4;
    data[28]=data[29]=1;data[32]=data[33]=32;data[34]=8;data[35]=255;
    copy(data+40,"Statky",6);
    data[48]=24;data[49]=data[50]=32;
    u8 *s=data+56;
    s[0]=1;s[4]=2;*(u32*)(s+8)=0xffffff;
    *(u16*)(s+20)=FB_WIDTH;*(u16*)(s+22)=X_HEIGHT;
    s[24]=212;s[26]=123;s[28]=s[30]=1;s[32]=3;s[38]=24;s[39]=1;
    s[40]=24;s[42]=1;s[48]=3;s[52]=4;s[53]=8;s[55]=1;
    s[58]=s[61]=s[64]=255;
    x->ready=1;return x_reply(x,data,sizeof data);
}
static int x_request(XClient *x,const u8 *p,unsigned n){
    unsigned m=MM(current);
    LinuxState *l=&linux_state[m];
    u8 r[44];x_zero(r,sizeof r);r[0]=1;
    *(u16*)(r+2)=++x->seq;
    u32 id=n>=8?*(const u32*)(p+4):0;
    // Request volume is high during frame presentation; log only key milestones.
    if(p[0]==1){
        loghex("X11 CW hdr/id/parent",*(const u32*)(p),id,n>=12?*(const u32*)(p+8):0);
        if(n>=32)loghex("X11 CW xy/w/h/cls",*(const u32*)(p+12),*(const u32*)(p+16),*(const u32*)(p+20));
    }
    switch(p[0]){
    case 1:{ // CreateWindow
        if(n<32 || *(const u32*)(p+8)!=1 || !id || l->nwin>=12)return -22;
        for(unsigned k=0;k<l->nwin;k++)if(l->wins[k].id==id)return -22;
        u16 w=*(const u16*)(p+16),h=*(const u16*)(p+18);
        if(!w || !h || w>4096 || h>4096)return -22;
        u32 mask=0;u32 attrs=*(const u32*)(p+28);unsigned off=32;
        for(unsigned bit=1;bit<=0x4000;bit<<=1)if(attrs&bit){
            if(off+4>n)return -22;
            if(bit==0x800)mask=*(const u32*)(p+off);off+=4;
        }
        XWin *nw=&l->wins[l->nwin++];
        x_zero(nw,sizeof *nw);nw->id=id;nw->w=w;nw->h=h;nw->selected[x->qi]=mask;
        nw->border=*(const u16*)(p+20);nw->cls=p[22]==2?2:1;nw->mapped=0;nw->owner=(u8)x->qi;
        loghex("X11 create win/w/h/cls",id,((u64)w<<16)|h,p[22]);
        return 0;
    }
    case 2:{ // ChangeWindowAttributes
        if(n<12)return -22;
        if(id==1)return 0;
        XClient *owner=0;XWin *w=x_win(l,id,&owner);if(!w)return -22;
        u32 attrs=*(const u32*)(p+8);unsigned off=12;u32 mask=w->selected[x->qi];
        for(unsigned bit=1;bit<=0x4000;bit<<=1)if(attrs&bit){
            if(off+4>n)return -22;
            if(bit==0x800)mask=*(const u32*)(p+off);off+=4;
        }
        // XSelectInput changes only this connection. A compositor selecting
        // StructureNotify must not unsubscribe the UI from button events.
        w->selected[x->qi]=mask;
        if(owner==x && owner->win==id)owner->mask=mask;
        return 0;
    }
    case 3:{ // GetWindowAttributes
        XWin *w=0;u32 mask=0,border=0,wclass=1;u8 mapped=0;u32 colormap=2;
        if(id==1){border=0;mask=0;}else{
            XClient *owner=0;w=x_win(l,id,&owner);if(!w)return -22;
            border=w->border;for(unsigned i=0;i<X_CLIENTS;i++)mask|=w->selected[i];wclass=w->cls;mapped=w->mapped;
        }
        static unsigned adbg;if(adbg<10){adbg++;loghex("X11 attr port/id/cls/map",((u64)x->qi<<32)|id,((u64)wclass<<8)|mapped,mask);}
        x_zero(xrep,44);xrep[0]=1;*(u16*)(xrep+2)=x->seq;*(u32*)(xrep+4)=3;
        *(u32*)(xrep+8)=3;*(u16*)(xrep+12)=wclass;xrep[14]=1;xrep[15]=1;
        *(u32*)(xrep+20)=0xffffff;xrep[25]=1;xrep[26]=mapped?2:0;xrep[27]=0;
        *(u32*)(xrep+28)=colormap;*(u32*)(xrep+32)=mask;*(u32*)(xrep+36)=w?w->selected[x->qi]:0;
        *(u16*)(xrep+40)=border;*(u16*)(xrep+42)=0;
        return x_reply(x,xrep,44);
    }
    case 4: // DestroyWindow
    case 10:{ // UnmapWindow
        XClient *owner=0;XWin *w=x_win(l,id,&owner);
        if(w){if(w->mapped && x_notify(l,w,18))return -11;w->mapped=0;
            if(p[0]==4){unsigned k=(unsigned)(w-l->wins);for(unsigned j=k;j+1<l->nwin;j++)l->wins[j]=l->wins[j+1];l->nwin--;}
        }
        if(l->input_win==id){l->input_win=0;loghex("X11 unmap",id,p[0],0);}
        if(owner && owner->win==id){owner->mapped=0;owner->win=0;owner->mask=0;}
        if(x->win==id){x->mapped=0;x->win=0;x->mask=0;}
        return 0;
    }
    case 8:{ // MapWindow
        XClient *owner=0;XWin *w=x_win(l,id,&owner);if(!w||!owner)return -22;
        if(w->mapped)return 0;
        if(owner->end-owner->start>X_QUEUE-64)return -11;
        w->mapped=1;w->painted=0;
        x_notify(l,w,19);
        x_notify(l,w,12);
        if(w->cls==1){
            unsigned ww=w->w,hh=w->h;
            if(ww>FB_WIDTH)ww=FB_WIDTH;hh=x_visible_height(ww,hh);
            owner->win=id;owner->w=ww;owner->h=hh;owner->mapped=1;owner->mask=w->selected[owner->qi];
            l->input_win=id;l->pointer_inside=0;
            WindowSpec spec={ww,hh,5,{0}};linux_window_spec(m,&spec);
            copy(&apps.slot[m].window,&spec,sizeof spec);
            for(unsigned k=0;k<ww*hh;k++)((u32*)PKGSURF)[k]=0;
            stats.proc[m].updates++;tasks[0].sleeping=0;
            loghex("X11 map win/w/h",id,((u64)ww<<16)|hh,owner->mask);
        }
        return 0;
    }
    case 12:{ // ConfigureWindow
        if(n<12)return -22;
        XClient *owner=0;XWin *w=x_win(l,id,&owner);if(!w)return -22;
        u32 vm=*(const u16*)(p+8);unsigned off=12;
        unsigned width=w->w,height=w->h;
        for(unsigned bit=1;bit<=64;bit<<=1)if(vm&bit){
            if(off+4>n)return -22;
            u32 v=*(const u32*)(p+off);off+=4;
            if(bit==4)width=v;
            if(bit==8)height=v;
        }
        if(!width || !height || width>4096 || height>4096)return -22;
        if(width==w->w && height==w->h)return 0;
        if(owner->end-owner->start>X_QUEUE-64)return -11;
        w->w=width;w->h=height;w->painted=0;
        x_notify(l,w,22);
        if(w->mapped)x_notify(l,w,12);
        if(owner->win==id && w->mapped){
            unsigned ww=w->w,hh=w->h;
            if(ww>FB_WIDTH)ww=FB_WIDTH;hh=x_visible_height(ww,hh);
            owner->w=ww;owner->h=hh;
            if(x->win==id){x->w=ww;x->h=hh;}
            WindowSpec spec={ww,hh,5,{0}};linux_window_spec(m,&spec);copy(&apps.slot[m].window,&spec,sizeof spec);
        }
        return 0;
    }
    case 14:{ // GetGeometry
        u16 w=FB_WIDTH,h=X_HEIGHT,border=0,depth=24;
        if(id!=1){XClient *owner=0;XWin *win=x_win(l,id,&owner);if(!win)return -22;w=win->w;h=win->h;border=win->border;depth=win->cls==2?0:24;}
        r[1]=(u8)depth;*(u32*)(r+8)=1;
        *(u16*)(r+12)=0;*(u16*)(r+14)=0;*(u16*)(r+16)=w;*(u16*)(r+18)=h;*(u16*)(r+20)=border;
        return x_reply(x,r,32);
    }
    case 15:{ // QueryTree
        x_zero(xrep,32);xrep[0]=1;*(u16*)(xrep+2)=x->seq;
        *(u32*)(xrep+8)=1;*(u32*)(xrep+12)=id==1?0:1;*(u16*)(xrep+16)=0;
        return x_reply(x,xrep,32);
    }
    case 16:{ // InternAtom
        if(n<8)return -22;
        unsigned len=*(const u16*)(p+4);if(8+len>n)return -22;
        u32 h=2166136261u;for(unsigned k=0;k<len;k++)h=(h^p[8+k])*16777619u;
        h&=0x01ffffffu;if(h<4096)h+=4096;
        *(u32*)(r+8)=h;
        return x_reply(x,r,32);
    }
    case 18: // ChangeProperty
        if(n<24)return -22;
        for(unsigned k=0;k<l->nwin;k++)if(l->wins[k].id==id && (!l->input_win || l->input_win==id)){
            x_art(m,p,n);break;
        }
        return 0;
    case 19: // DeleteProperty
        return 0;
    case 20: // GetProperty: absent
        return x_reply(x,r,32);
    case 23: // GetSelectionOwner: none
        return x_reply(x,r,32);
    case 38:{ // QueryPointer
        x_zero(xrep,32);xrep[0]=1;xrep[1]=1;*(u16*)(xrep+2)=x->seq;
        *(u32*)(xrep+8)=1;*(u32*)(xrep+12)=id==1?l->input_win:0;
        *(u16*)(xrep+16)=*(u16*)(xrep+20)=l->pointer_x;
        *(u16*)(xrep+18)=*(u16*)(xrep+22)=l->pointer_y;
        return x_reply(x,xrep,32);
    }
    case 42: // SetInputFocus
        return 0;
    case 43: // GetInputFocus
        *(u32*)(r+8)=l->input_win;
        return x_reply(x,r,32);
    case 45: // OpenFont
        return n>=12?0:-22;
    case 55: // CreateGC
        if(n<12 || !id || x->ngc>=4)return -22;
        {static unsigned gdbg;if(gdbg<10){gdbg++;loghex("X11 gc cid/draw/port",id,*(const u32*)(p+8),x->qi);}}
        x->gcs[x->ngc++]=id;x->gc=id;
        return 0;
    case 56: // ChangeGC
        return 0;
    case 60:{ // FreeGC
        for(unsigned k=0;k<x->ngc;k++)if(x->gcs[k]==id){x->gcs[k]=x->gcs[--x->ngc];break;}
        return 0;
    }
    case 72:{ // PutImage, ZPixmap
        XClient *owner=0;XWin *wi=x_win(l,id,&owner);
        if(n<24)return -22;
        if(p[1]!=2 || !wi || !wi->mapped || !x_has_gc(x,*(const u32*)(p+8))){
            loghex("X11 PI hdr n/fmt/map/pad",n,((u64)p[1]<<16)|((u64)(wi?wi->mapped:0)<<8)|p[20],p[21]);
            loghex("X11 PI draw/gc/win",id,*(const u32*)(p+8),wi?wi->id:0);
            loghex("X11 PI wh/xy/winwh",((u64)*(const u16*)(p+12)<<16)|*(const u16*)(p+14),((u64)*(const u16*)(p+16)<<16)|*(const u16*)(p+18),wi?((u64)wi->w<<16)|wi->h:0);
            loghex("X11 PI gcok/same",x_has_gc(x,*(const u32*)(p+8)),wi?wi->id==id:0,x->qi);
            return -22;
        }
        if(p[20] || (p[21]!=24 && p[21]!=32))return -22;
        unsigned w=*(const u16*)(p+12),h=*(const u16*)(p+14);
        int a=*(const short*)(p+16),b=*(const short*)(p+18);
        unsigned sw=wi->w,sh=wi->h;
        if(sw>FB_WIDTH)sw=FB_WIDTH;sh=x_visible_height(sw,sh);
        if(!w || !h || n!=24+4ull*w*h)return -22;
        // Clip signed destination coordinates while retaining the original row stride.
        int x0=a<0?0:a,y0=b<0?0:b,x1=a+(int)w,y1=b+(int)h;
        if(x1>(int)sw)x1=sw;
        if(y1>(int)sh)y1=sh;
        if(x0>=x1 || y0>=y1)return 0;
        for(int y=y0;y<y1;y++)
            copy((u32*)PKGSURF+y*sw+x0,p+24+4*((y-b)*w+(x0-a)),4*(x1-x0));
        if(x1==(int)sw && y1==(int)sh){
            if(!wi->painted)loghex("X11 PutImage bottom row",id,sw,sh);
            wi->painted=1;
        }
        heartbeat[m]=ticks;pending[m]=0;stats.proc[m].updates++;tasks[0].sleeping=0;
        return 0;
    }
    case 94: // CreateGlyphCursor: accepted; no visible cursor needed
        return 0;
    case 95: // FreeCursor
        return 0;
    case 98:{ // QueryExtension: log names; core only for now
        unsigned nl=n>=8?*(const u16*)(p+4):0;
        if(nl>0 && nl<31 && 8+nl<=n){
            static unsigned qdbg;if(qdbg<24){qdbg++;
                char nm[32];copy(nm,p+8,nl);nm[nl]=0;logline(nm);
            }
        }
        return x_reply(x,r,32);
    }
    case 101:{ // GetKeyboardMapping
        if(n<8)return -22;
        unsigned count=p[5];if(!count)return -22;if(count>256)count=256;
        x_zero(xrep,32+4*count);xrep[0]=1;xrep[1]=1;*(u16*)(xrep+2)=x->seq;*(u32*)(xrep+4)=count;
        return x_reply(x,xrep,32+4*count);
    }
    case 117:{ // GetPointerMapping
        x_zero(xrep,36);xrep[0]=1;xrep[1]=1;*(u16*)(xrep+2)=x->seq;*(u32*)(xrep+4)=1;xrep[32]=1;
        return x_reply(x,xrep,36);
    }
    case 119:{ // GetModifierMapping
        x_zero(xrep,96);xrep[0]=1;xrep[1]=8;*(u16*)(xrep+2)=x->seq;*(u32*)(xrep+4)=16;
        return x_reply(x,xrep,96);
    }
    case 127:return 0;
    default:loghex("X11 unsupported",((u64)x->qi<<24)|p[0],n,id);r[0]=0;r[1]=1;r[10]=p[0];break;
    }
    return x_reply(x,r,32);
}
static s64 x_send(XClient *x,u64 ptr,u64 len){
    if(!len)return 0;
    if(!linux_range(ptr,len,0))return -14;
    u8 *p=(void*)(PKGSURF+x_offset(x));
    unsigned done=0;
    for(;;){
        unsigned header=x->ready?4:12,need=header;
        if(x->have>=header){
            if(x->ready)need=4u*(*(u16*)(p+2));
            else{
                if(p[0]!='l' || *(u16*)(p+2)!=11)return -22;
                need=12+((*(u16*)(p+6)+3)&~3)+((*(u16*)(p+8)+3)&~3);
            }
            if(need<header || need>x_capacity(x) || need<x->have)return -22;
            if(need==x->have){
                int err=x->ready?x_request(x,p,need):x_setup(x);
                if(err)loghex("X11 request err",((u64)x->qi<<24)|p[0],err,x->seq);
                x->have=0;if(err)return err;
                continue;
            }
        }
        if(done==len)break;
        unsigned part=need-x->have;
        if(part>len-done)part=(unsigned)(len-done);
        copy(p+x->have,(void*)(ptr+done),part);
        x->have+=part;done+=part;
    }
    return done;
}
static int x_input_ready(LinuxState *l,XClient *x){
    unsigned m=MM(current);
    return l==linux_state+m && x->mapped && x->win==l->input_win && head[m]!=tail[m];
}
static s64 x_recv(XClient *x,u64 ptr,u64 len){
    if(!len)return 0;
    unsigned m=MM(current);
    LinuxState *l=linux_state+m;
    while(x_input_ready(l,x) && x->end-x->start<=X_QUEUE-128){
        unsigned e=events[m][head[m]];
        head[m]=(head[m]+1)&63;
        pending[m]=0;heartbeat[m]=ticks;
        if(!(e&CLICK))continue;
        u8 r[32]={0};
        *(u16*)(r+2)=x->seq;*(u32*)(r+4)=ticks*10;
        r[8]=1;*(u32*)(r+12)=x->win;
        *(u16*)(r+20)=*(u16*)(r+24)=e&4095;
        *(u16*)(r+22)=*(u16*)(r+26)=(e>>12)&4095;
        l->pointer_x=e&4095;l->pointer_y=(e>>12)&4095;
        if(!l->pointer_inside && (x->mask&16)){
            r[0]=7;r[31]=3;
            x_reply(x,r,32);
        }
        l->pointer_inside=1;r[31]=0;r[30]=1;
        if(x->mask&64){r[0]=6;x_reply(x,r,32);}
        r[0]=4;r[1]=(e&RIGHT)?3:1;
        if(x->mask&4)x_reply(x,r,32);
        r[0]=5;r[29]=1u<<(r[1]-1);
        if(x->mask&8)x_reply(x,r,32);
        loghex("X11 button win/port/mask",x->win,x->qi,x->mask);
    }
    unsigned n=x->end-x->start;
    if(!n)return -11;
    if(n>len)n=(unsigned)len;
    if(!linux_range(ptr,n,1))return -14;
    u8 *q=(void*)(PKGSURF+0x190000+x->qi*X_QUEUE);
    for(unsigned k=0;k<n;k++)((u8*)ptr)[k]=q[x->start++%X_QUEUE];
    return n;
}