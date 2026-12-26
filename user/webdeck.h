// StatkyOS WebDeck - user-mode Web runtime (StatkyWeb lightweight backend).
//
// WebDeck stays out of the kernel. The kernel only provides the same primitives
// every GUI app uses: a window surface, input events, shared memory and the
// filesystem. This header is the embed API used by the Browser host; other
// applications can include it to host a local HTML view as well.
#pragma once
#include "ui.h"

#define WD_MAX_ITEMS 224
#define WD_POOL 12288
enum { WD_TEXT=1, WD_LINK=2, WD_RULE=3, WD_RECT=4 };
typedef struct {
    short x,y,w,h;
    u16 text,href;             // offsets into WdPage.pool (0 = none)
    u8 kind,size,radius,pad;
    u32 color;
} WdItem;
typedef struct {
    WdItem item[WD_MAX_ITEMS];
    int count,poolUsed,contentH;
    char pool[WD_POOL];
    char title[64];
} WdPage;

static int wd_measure(const char *s,int size){
    static const int heights[]={14,16,22,30};
    unsigned count=*(const u32*)font,n=0;
    const u8 *p=font+4+2*count;
    for(int i=0;i<size;i++)p+=count*(1+(heights[i]+4)*(heights[i]+8)/2);
    unsigned stride=1+(heights[size]+4)*(heights[size]+8)/2;
    while(*s)n+=p[glyph(&s)*stride];
    return (int)n;
}
static void wd_reset(WdPage *p,const char *title){
    p->count=0;p->poolUsed=0;p->contentH=0;p->pool[0]=0;p->poolUsed=1;
    p->title[0]=0;
    if(title){int n=0;for(;title[n] && n<63;n++)p->title[n]=title[n];p->title[n]=0;}
}
static int wd_put(WdPage *p,const char *s,int n){
    if(!s || n<=0)return 0;
    if(p->poolUsed+n+1>WD_POOL)return 0;
    int off=p->poolUsed;
    for(int i=0;i<n;i++)p->pool[p->poolUsed++]=s[i];
    p->pool[p->poolUsed]=0;p->poolUsed++;
    return off;
}
static int wd_str(WdPage *p,const char *s){
    int n=0;while(s && s[n])n++;
    return wd_put(p,s,n);
}
static WdItem *wd_new(WdPage *p){
    if(p->count>=WD_MAX_ITEMS)return 0;
    WdItem *it=&p->item[p->count++];
    it->x=it->y=it->w=it->h=0;it->text=it->href=0;
    it->kind=WD_TEXT;it->size=0;it->radius=0;it->pad=0;it->color=INK;
    return it;
}
static void wd_add_rect(WdPage *p,int x,int y,int w,int h,int r,u32 color){
    WdItem *it=wd_new(p);if(!it)return;
    it->kind=WD_RECT;it->x=(short)x;it->y=(short)y;it->w=(short)w;it->h=(short)h;
    it->radius=(u8)clamp(r,0,255);it->color=color;
}
static void wd_add_line(WdPage *p,int x,int y,int w,u32 color){
    WdItem *it=wd_new(p);if(!it)return;
    it->kind=WD_RULE;it->x=(short)x;it->y=(short)y;it->w=(short)w;it->h=1;it->color=color;
}
static void wd_add_text(WdPage *p,int x,int y,const char *s,u32 color,int size){
    WdItem *it=wd_new(p);if(!it)return;
    it->kind=WD_TEXT;it->x=(short)x;it->y=(short)y;it->size=(u8)size;
    it->color=color;it->text=(u16)wd_str(p,s);it->w=(short)wd_measure(s,size);it->h=18;
}
static void wd_add_link_rect(WdPage *p,int x,int y,int w,int h,const char *href){
    WdItem *it=wd_new(p);if(!it)return;
    it->kind=WD_LINK;it->x=(short)x;it->y=(short)y;it->w=(short)w;it->h=(short)h;
    it->href=(u16)wd_str(p,href);it->text=0;
}
// Copy a run of text plus its link target (taken from an existing pool entry).
static void wd_emit(WdPage *p,int x0,int y,const char *s,int n,u32 color,int size,int href,int *hasLine){
    int off=wd_put(p,s,n);
    if(!off || p->count>=WD_MAX_ITEMS)return;
    int hoff=0;
    if(href){
        const char *hs=p->pool+href;
        int hn=0;while(hs[hn])hn++;
        hoff=wd_str(p,hs);
    }
    WdItem *it=wd_new(p);if(!it)return;
    it->kind=href?WD_LINK:WD_TEXT;
    it->size=(u8)size;it->color=color;it->text=(u16)off;it->href=(u16)hoff;
    it->x=(short)x0;it->y=(short)y;it->h=18;
    it->w=(short)wd_measure(p->pool+off,size);
    if(hasLine)*hasLine=1;
}
static int wd_word_ch(unsigned char c){
    return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='@';
}
static int wd_cp(const char *s,int cl){
    unsigned char c=(unsigned char)s[0];
    if(cl<=1)return c;
    if(cl==2)return ((c&0x1F)<<6)|((unsigned char)s[1]&0x3F);
    if(cl==3)return ((c&0x0F)<<12)|(((unsigned char)s[1]&0x3F)<<6)|((unsigned char)s[2]&0x3F);
    return ((c&0x07)<<18)|(((unsigned char)s[1]&0x3F)<<12)|(((unsigned char)s[2]&0x3F)<<6)|((unsigned char)s[3]&0x3F);
}
static int wd_close_punct(int cp){
    if(cp<128)return cp==','||cp=='.'||cp==';'||cp==':'||cp=='!'||cp=='?'||cp==')'||cp==']'||cp=='}';
    return cp==0x3001||cp==0x3002||cp==0xFF0C||cp==0xFF1B||cp==0xFF1A||cp==0xFF01||cp==0xFF1F
        ||cp==0xFF09||cp==0x300B||cp==0x300D||cp==0x300F||cp==0x201D||cp==0x2019||cp==0x2026;
}
// Runs one UTF-8 text node through the line wrapper. href is the pool offset
// of the target URL, or 0 for ordinary text. lx/ly/lineHas are updated.
static void wd_run(WdPage *p,const char *s,int size,u32 color,int href,
                   int left,int right,int lineH,int *lx,int *ly,int *lineHas){
    char line[320];int ln=0;
    if(*lx>left && *lx>=right-2){*lx=left;*ly+=lineH;}
    int x0=*lx;
    for(int i=0;s[i];){
        unsigned char c=(unsigned char)s[i];int cl=1;
        if(c>=0xF0)cl=4;else if(c>=0xE0)cl=3;else if(c>=0xC0)cl=2;
        int j=1;while(j<cl && s[i+j])j++;
        if(c==' ' && ln==0){i+=j;continue;}
        if(ln+j>=318){
            wd_emit(p,x0,*ly,line,ln,color,size,href,lineHas);
            *lx=left;*ly+=lineH;x0=left;ln=0;
        }
        for(int k=0;k<j;k++)line[ln++]=(char)s[i+k];
        line[ln]=0;
        int w=wd_measure(line,size);
        if(w>right-x0 && ln>j){
            int old=ln-j;
            int cp=wd_cp(s+i,j);
            // Closing punctuation stays on the previous line instead of dangling.
            if(wd_close_punct(cp) && old>0){i+=j;continue;}
            // Keep an ASCII word together when the back part fits on a new line.
            if(c<128 && wd_word_ch(c)){
                int ws=old;
                while(ws>0 && wd_word_ch((unsigned char)line[ws-1]))ws--;
                if(ws>0){
                    int pw=ws;while(pw>0 && line[pw-1]==' ')pw--;
                    if(pw>0){
                        char tail[220];int tl=0;
                        for(int k=ws;k<old && tl<200;k++)tail[tl++]=line[k];
                        for(int k=0;k<j && tl<210;k++)tail[tl++]=(char)s[i+k];
                        tail[tl]=0;
                        if(wd_measure(tail,size)<=right-left){
                            line[pw]=0;
                            wd_emit(p,x0,*ly,line,pw,color,size,href,lineHas);
                            *lx=left;*ly+=lineH;x0=left;
                            for(int k=0;k<tl;k++)line[k]=tail[k];
                            ln=tl;line[ln]=0;
                            i+=j;continue;
                        }
                    }
                }
            }
            line[old]=0;
            wd_emit(p,x0,*ly,line,old,color,size,href,lineHas);
            *lx=left;*ly+=lineH;x0=left;
            if(c==' '){ln=0;i+=j;continue;}
            for(int k=0;k<j;k++)line[k]=(char)s[i+k];
            ln=j;line[ln]=0;
        }
        i+=j;
    }
    if(ln){
        wd_emit(p,x0,*ly,line,ln,color,size,href,lineHas);
        *lx=x0+wd_measure(line,size);
    }
}
static int wd_lower(int c){return c>='A'&&c<='Z'?c+32:c;}
static int wd_eq(const char *a,const char *b){
    while(*a && *b){if(wd_lower((unsigned char)*a)!=wd_lower((unsigned char)*b))return 0;a++;b++;}
    return !*a && !*b;
}
static int wd_starts(const char *s,const char *tag){
    for(int i=0;tag[i];i++)if(wd_lower((unsigned char)s[i])!=wd_lower((unsigned char)tag[i]))return 0;
    return 1;
}
static void wd_attr(const char *tag,const char *name,char *out,int max){
    out[0]=0;int nl=0;while(name[nl])nl++;
    for(int i=0;tag[i];i++){
        int ok=1;
        for(int k=0;k<nl;k++)if(wd_lower((unsigned char)tag[i+k])!=wd_lower((unsigned char)name[k])){ok=0;break;}
        if(!ok)continue;
        int j=i+nl;while(tag[j]==' ')j++;
        if(tag[j]!='=')continue;j++;while(tag[j]==' ')j++;
        if(tag[j]!='"' && tag[j]!='\'')continue;
        int q=tag[j++],n=0;
        while(tag[j] && tag[j]!=q && n<max-1)out[n++]=tag[j++];
        out[n]=0;return;
    }
}
static int wd_entity(const char *s,char *out){
    if(wd_starts(s,"&amp;")){out[0]='&';return 5;}
    if(wd_starts(s,"&lt;")){out[0]='<';return 4;}
    if(wd_starts(s,"&gt;")){out[0]='>';return 4;}
    if(wd_starts(s,"&quot;")){out[0]='"';return 6;}
    if(wd_starts(s,"&#39;")){out[0]='\'';return 5;}
    if(wd_starts(s,"&nbsp;")){out[0]=' ';return 6;}
    return 0;
}
static void wd_copy_decoded(char *dst,int max,const char *src,int n){
    int o=0;
    for(int i=0;i<n && src[i] && o<max-1;){
        if(src[i]=='&'){char c;int k=wd_entity(src+i,&c);if(k){dst[o++]=c;i+=k;continue;}}
        if(src[i]=='\n' || src[i]=='\r' || src[i]=='\t'){dst[o++]=' ';i++;continue;}
        dst[o++]=src[i++];
    }
    dst[o]=0;
}
// Minimal HTML subset renderer: title, headings, paragraphs, lists, links,
// rules, line breaks and entities. Unknown tags are ignored; layout stays
// linear and safe for untrusted local files.
static void wd_render_html(WdPage *p,const char *html){
    int left=36,right=804,lx=left,ly=24;
    int size=1,lineH=28,gap=0,hasLine=0;
    int link=0;char href[160];href[0]=0;
    int i=0;
    while(html && html[i]){
        if(html[i]!='<'){
            char dec[420];int dn=0;
            while(html[i] && html[i]!='<' && dn<410){
                if(html[i]=='&'){char c;int k=wd_entity(html+i,&c);if(k){dec[dn++]=c;i+=k;continue;}}
                if(html[i]=='\n' || html[i]=='\r' || html[i]=='\t'){dec[dn++]=' ';i++;continue;}
                dec[dn++]=html[i++];
            }
            dec[dn]=0;
            wd_run(p,dec,size,link?0x0b57d0:INK,link,left,right,lineH,&lx,&ly,&hasLine);
            continue;
        }
        if(wd_starts(html+i,"<!--")){
            i+=4;while(html[i] && !wd_starts(html+i,"-->"))i++;
            if(html[i])i+=3;continue;
        }
        int close=0;int j=i+1;
        if(html[j]=='/'){close=1;j++;}
        while(html[j]==' ')j++;
        char name[20];int nn=0;
        while(html[j] && html[j]!=' ' && html[j]!='>' && html[j]!='/' && nn<19)name[nn++]=html[j++];
        name[nn]=0;
        int tagStart=i+1;int t=j;
        while(html[t] && html[t]!='>')t++;
        int tagEnd=t;
        char tag[420];int tn=0;
        for(int k=tagStart;k<=tagEnd && k<tagStart+419;k++)tag[tn++]=(k<tagEnd?html[k]:0);
        tag[tn]=0;
        i=(html[tagEnd]=='>')?tagEnd+1:tagEnd;
        if(!nn)continue;
        if(!close && (wd_eq(name,"script") || wd_eq(name,"style"))){
            char end[24];end[0]='/';end[1]=0;int en=1;
            for(int k=0;name[k];k++)end[en++]=(char)wd_lower((unsigned char)name[k]);
            end[en]=0;
            while(html[i] && !wd_starts(html+i,end))i++;
            if(html[i]){while(html[i] && html[i]!='>')i++;if(html[i]=='>')i++;}
            continue;
        }
        if(wd_eq(name,"title")){
            if(!close){
                int s=i;while(html[i] && !wd_starts(html+i,"</title"))i++;
                char tbuf[256];int tl=i-s;if(tl>250)tl=250;
                wd_copy_decoded(tbuf,sizeof tbuf,html+s,tl);
                int k=0;while(tbuf[k]==' ')k++;
                int m=0;while(tbuf[k+m] && m<63){p->title[m]=tbuf[k+m];m++;}p->title[m]=0;
                if(html[i]){while(html[i] && html[i]!='>')i++;if(html[i]=='>')i++;}
            }
            continue;
        }
        if(wd_eq(name,"a")){
            if(close){link=0;href[0]=0;}
            else{wd_attr(tag,"href",href,sizeof href);link=href[0]?(int)wd_str(p,href):0;}
            continue;
        }
        if(wd_eq(name,"br")){
            if(hasLine){ly+=lineH;lx=left;hasLine=0;}
            continue;
        }
        if(wd_eq(name,"hr")){
            if(hasLine){ly+=lineH;lx=left;hasLine=0;}
            wd_add_line(p,left,ly+8,right-left,0xdfe4ea);ly+=20;continue;
        }
        if(wd_eq(name,"h1") || wd_eq(name,"h2") || wd_eq(name,"h3")){
            if(close){
                if(hasLine){ly+=lineH;hasLine=0;}
                lx=left;gap=12;size=1;lineH=28;
            }else{
                if(hasLine){ly+=lineH;hasLine=0;}
                if(gap)ly+=gap;gap=0;
                size=wd_eq(name,"h1")?3:2;lineH=size==3?44:34;
                if(size==3){wd_add_rect(p,left,ly+6,4,28,2,0x0b57d0);lx=left+14;}
                else lx=left;
                ly+=4;
            }
            continue;
        }
        if(wd_eq(name,"p") || wd_eq(name,"div")){
            if(close){
                if(hasLine){ly+=lineH;hasLine=0;lx=left;}
                gap=10;
            }else{
                if(hasLine){ly+=lineH;hasLine=0;lx=left;}
                if(gap)ly+=gap;gap=0;lx=left;
            }
            continue;
        }
        if(wd_eq(name,"li")){
            if(close){
                if(hasLine){ly+=lineH;hasLine=0;}
                lx=left;gap=2;
            }else{
                if(hasLine){ly+=lineH;hasLine=0;}
                if(gap)ly+=gap;gap=0;
                wd_add_rect(p,left+4,ly+9,6,6,3,0x0b57d0);
                lx=left+22;
            }
            continue;
        }
        if(wd_eq(name,"ul") || wd_eq(name,"ol")){
            if(close){if(hasLine){ly+=lineH;hasLine=0;}lx=left;gap=8;}
            else{if(hasLine){ly+=lineH;hasLine=0;}if(gap)ly+=gap;gap=0;lx=left;}
            continue;
        }
        if(wd_eq(name,"img")){
            char alt[120];wd_attr(tag,"alt",alt,sizeof alt);
            if(alt[0]){
                if(hasLine){ly+=lineH;lx=left;hasLine=0;}
                wd_add_rect(p,left,ly,86,26,7,0xeef2f7);
                wd_add_text(p,left+8,ly+5,alt,0x5f6368,0);
                ly+=36;
            }
            continue;
        }
    }
    if(hasLine){ly+=lineH;hasLine=0;}
    p->contentH=ly+24;
}
static void wd_draw(WdPage *p,int viewY,int viewH,int scroll){
    for(int i=0;i<p->count;i++){
        WdItem *it=&p->item[i];
        int x=it->x,y=viewY+it->y-scroll;
        if(y+it->h<viewY || y>viewY+viewH)continue;
        if(it->kind==WD_RECT)box(x,y,it->w,it->h,it->radius,it->color);
        else if(it->kind==WD_RULE)box(x,y,it->w,1,0,it->color);
        else{
            const char *t=p->pool+it->text;
            if(!*t)continue;
            label(x,y,t,it->color,it->size);
            if(it->kind==WD_LINK){
                int uy=y+(it->size==0?17:it->size==1?20:24);
                box(x,uy,it->w,1,0,it->color);
            }
        }
    }
}
// Hit test for links. Returns the href string or 0.
static const char *wd_hit_link(WdPage *p,int x,int y,int viewY,int scroll){
    for(int i=p->count-1;i>=0;i--){
        WdItem *it=&p->item[i];
        if(it->kind!=WD_LINK || !it->href)continue;
        int iy=viewY+it->y-scroll;
        if(hit(x,y,it->x,iy,it->w,it->h))return p->pool+it->href;
    }
    return 0;
}