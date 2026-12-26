// StatkyOS WebDeck - user-mode Web runtime (StatkyWeb lightweight backend).
//
// WebDeck stays out of the kernel. The kernel only provides the same primitives
// every GUI app uses: a window surface, input events, shared memory and the
// filesystem. This header is the embed API used by the Browser host; other
// applications can include it to host a local HTML view as well.
//
// StatkyWeb 0.2: box-model HTML layout with a CSS subset (class/id/tag
// selectors, colours, backgrounds, borders, radius, padding, margin, width,
// alignment, typography) and a small safe JavaScript preprocessor
// (document.title / document.write / getElementById(...).innerHTML).
#pragma once
#include "ui.h"

#define WD_MAX_ITEMS 320
#define WD_POOL 14336
enum { WD_TEXT=1, WD_LINK=2, WD_RULE=3, WD_RECT=4, WD_UTEXT=5, WD_ICON=6, WD_LIBICON=7 };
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
    u32 bgColor;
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
    p->title[0]=0;p->bgColor=0xffffff;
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
static int wd_reserve(WdPage *p){
    if(p->count>=WD_MAX_ITEMS)return -1;
    WdItem *it=&p->item[p->count];
    it->x=it->y=it->w=it->h=0;it->text=it->href=0;
    it->kind=WD_RECT;it->size=0;it->radius=0;it->pad=0;it->color=WHITE;
    return p->count++;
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
static void wd_add_icon(WdPage *p,int x,int y,int id,int size){
    WdItem *it=wd_new(p);if(!it)return;
    it->kind=WD_ICON;it->x=(short)x;it->y=(short)y;it->w=(short)size;it->h=(short)size;
    it->href=(u16)id;it->pad=(u8)size;
}
// System icon library glyph (build/iconlib.bin), tinted to any colour.
static void wd_add_libicon(WdPage *p,int x,int y,int id,int size,u32 color){
    WdItem *it=wd_new(p);if(!it)return;
    it->kind=WD_LIBICON;it->x=(short)x;it->y=(short)y;it->w=(short)size;it->h=(short)size;
    it->href=(u16)id;it->pad=(u8)size;it->color=color;
}
static void wd_add_link_rect(WdPage *p,int x,int y,int w,int h,const char *href){
    WdItem *it=wd_new(p);if(!it)return;
    it->kind=WD_LINK;it->x=(short)x;it->y=(short)y;it->w=(short)w;it->h=(short)h;
    it->href=(u16)wd_str(p,href);it->text=0;
}
// Copy a run of text plus its link target (taken from an existing pool entry).
static void wd_emit(WdPage *p,int x0,int y,const char *s,int n,u32 color,int size,int href,int underline,int *hasLine){
    int off=wd_put(p,s,n);
    if(!off || p->count>=WD_MAX_ITEMS)return;
    int hoff=0;
    if(href){
        const char *hs=p->pool+href;
        int hn=0;while(hs[hn])hn++;
        hoff=wd_str(p,hs);
    }
    WdItem *it=wd_new(p);if(!it)return;
    it->kind=href?WD_LINK:(underline?WD_UTEXT:WD_TEXT);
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
static void wd_run(WdPage *p,const char *s,int size,u32 color,int href,int underline,int align,
                   int left,int right,int lineH,int *lx,int *ly,int *lineHas){
    char line[320];int ln=0;
    int total=wd_measure(s,size);
    if(align && total<=right-left && *lx<=left){
        if(align==1)*lx=left+(right-left-total)/2;
        else if(align==2)*lx=right-total;
    }
    if(*lx>left && *lx>=right-2){*lx=left;*ly+=lineH;}
    int x0=*lx;
    for(int i=0;s[i];){
        unsigned char c=(unsigned char)s[i];int cl=1;
        if(c>=0xF0)cl=4;else if(c>=0xE0)cl=3;else if(c>=0xC0)cl=2;
        int j=1;while(j<cl && s[i+j])j++;
        if(c==' ' && ln==0){i+=j;continue;}
        if(ln+j>=318){
            wd_emit(p,x0,*ly,line,ln,color,size,href,underline,lineHas);
            *lx=left;*ly+=lineH;x0=left;ln=0;
        }
        for(int k=0;k<j;k++)line[ln++]=(char)s[i+k];
        line[ln]=0;
        int w=wd_measure(line,size);
        if(w>right-x0 && ln>j){
            int old=ln-j;
            int cp=wd_cp(s+i,j);
            if(wd_close_punct(cp) && old>0){i+=j;continue;}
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
                            wd_emit(p,x0,*ly,line,pw,color,size,href,underline,lineHas);
                            *lx=left;*ly+=lineH;x0=left;
                            for(int k=0;k<tl;k++)line[k]=tail[k];
                            ln=tl;line[ln]=0;
                            i+=j;continue;
                        }
                    }
                }
            }
            line[old]=0;
            wd_emit(p,x0,*ly,line,old,color,size,href,underline,lineHas);
            *lx=left;*ly+=lineH;x0=left;
            if(c==' '){ln=0;i+=j;continue;}
            for(int k=0;k<j;k++)line[k]=(char)s[i+k];
            ln=j;line[ln]=0;
        }
        i+=j;
    }
    if(ln){
        wd_emit(p,x0,*ly,line,ln,color,size,href,underline,lineHas);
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
    if(wd_starts(s,"&mdash;")){out[0]='-';return 7;}
    if(wd_starts(s,"&copy;")){out[0]='(';return 6;}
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

// ---- CSS style model -------------------------------------------------------
typedef struct {
    int color,bg,border,size,bold,underline,align;
    int padT,padR,padB,padL,marT,marR,marB,marL,radius,width,lineH,hidden,center;
} WdStyle;
static void wd_style_clear(WdStyle *s){
    s->color=s->bg=s->border=-1;
    s->size=s->bold=s->underline=s->align=-1;
    s->padT=s->padR=s->padB=s->padL=-1;
    s->marT=s->marR=s->marB=s->marL=-1;
    s->radius=s->width=s->lineH=-1;s->hidden=0;s->center=0;
}
static int wd_isdigit(int c){return c>='0'&&c<='9';}
static int wd_hex(int c){
    if(c>='0'&&c<='9')return c-'0';
    c=wd_lower(c);
    if(c>='a'&&c<='f')return c-'a'+10;
    return -1;
}
static int wd_color_at(const char *s,int *used){
    while(*s==' ' || *s=='\t')s++;
    int v=-1,n=0;
    if(*s=='#'){
        int vals[6];int k=0;
        for(k=0;k<6;k++){int h=wd_hex(s[1+k]);if(h<0)break;vals[k]=h;}
        if(k>=3){
            if(k>=6){
                v=(vals[0]<<20)|(vals[1]<<16)|(vals[2]<<12)|(vals[3]<<8)|(vals[4]<<4)|vals[5];
                n=7;
            }else{
                v=((vals[0]*17)<<16)|((vals[1]*17)<<8)|(vals[2]*17);
                n=4;
            }
        }
    }else if(wd_starts(s,"white")){v=0xffffff;n=5;}
    else if(wd_starts(s,"black")){v=0x000000;n=5;}
    else if(wd_starts(s,"red")){v=0xc42b1c;n=3;}
    else if(wd_starts(s,"green")){v=0x107c41;n=5;}
    else if(wd_starts(s,"blue")){v=0x0067c0;n=4;}
    else if(wd_starts(s,"gray") || wd_starts(s,"grey")){v=0x5d5d5d;n=4;}
    else if(wd_starts(s,"orange")){v=0xca5010;n=6;}
    else if(wd_starts(s,"purple")){v=0x8764b8;n=6;}
    else if(wd_starts(s,"teal")){v=0x038387;n=4;}
    else if(wd_starts(s,"navy")){v=0x003a8c;n=4;}
    else if(wd_starts(s,"transparent")){v=0x7ffffffe;n=11;}
    if(used)*used=n;
    return v;
}
static int wd_num_at(const char *s,int *used){
    while(*s==' ' || *s=='\t')s++;
    int v=0,n=0,any=0;
    while(wd_isdigit(s[n])){v=v*10+(s[n]-'0');n++;any=1;}
    if(!any){if(used)*used=0;return -1;}
    if(s[n]=='p' && s[n+1]=='x')n+=2;
    if(used)*used=n;
    return v;
}
static void wd_parse_padding(const char *val,int *t,int *r,int *b,int *l,int needPx){
    int v[4]={-1,-1,-1,-1},n=0,pos=0;
    while(val[pos] && n<4){
        while(val[pos]==' ')pos++;
        if(!val[pos])break;
        int used=0;int x=wd_num_at(val+pos,&used);
        if(used<=0)break;
        v[n++]=x;pos+=used;
        if(needPx && val[pos]=='%'){/* percentages unsupported: ignore */pos++;v[n-1]=-1;}
    }
    if(n==1){*t=*r=*b=*l=v[0];}
    else if(n==2){*t=*b=v[0];*r=*l=v[1];}
    else if(n>=3){
        *t=v[0];*r=v[1];*b=v[2];
        *l=n>=4?v[3]:v[1];
    }
}
static void wd_apply_css_decl(const char *prop,int propLen,const char *val,WdStyle *st){
    while(*val==' ' || *val=='\t')val++;
    if(propLen==5 && wd_starts(prop,"color")){
        int u=0,c=wd_color_at(val,&u);if(u)st->color=c;
    }else if(propLen==10 && wd_starts(prop,"background")){
        int u=0;int c=wd_color_at(val,&u);if(!u && !wd_starts(val,"#"))c=wd_color_at(val,&u);
        if(u && c!=0x7ffffffe){st->bg=c;}
    }else if(propLen==16 && wd_starts(prop,"background-color")){
        int u=0;int c=wd_color_at(val,&u);if(u && c!=0x7ffffffe)st->bg=c;
    }else if(propLen==9 && wd_starts(prop,"font-size")){
        int used=0;int px=wd_num_at(val,&used);
        if(used>0){
            st->size=px<=13?0:px<=18?1:px<=26?2:3;
        }else if(wd_starts(val,"small"))st->size=0;
        else if(wd_starts(val,"large"))st->size=2;
        else if(wd_starts(val,"x-large"))st->size=3;
        else if(wd_starts(val,"medium") || wd_starts(val,"normal"))st->size=1;
    }else if(propLen==11 && wd_starts(prop,"font-weight")){
        if(wd_starts(val,"bold"))st->bold=1;
        else if(wd_starts(val,"normal"))st->bold=0;
        else {int used=0;int w=wd_num_at(val,&used);if(used)st->bold=w>=600;}
    }else if(propLen==10 && wd_starts(prop,"text-align")){
        if(wd_starts(val,"center"))st->align=1;
        else if(wd_starts(val,"right"))st->align=2;
        else if(wd_starts(val,"left"))st->align=0;
    }else if(propLen==7 && wd_starts(prop,"padding")){
        int t=-1,r=-1,b=-1,l=-1;wd_parse_padding(val,&t,&r,&b,&l,1);
        if(t>=0)st->padT=t;if(r>=0)st->padR=r;if(b>=0)st->padB=b;if(l>=0)st->padL=l;
    }else if(propLen==11 && wd_starts(prop,"padding-top")){
        int used=0;int x=wd_num_at(val,&used);if(used)st->padT=x;
    }else if(propLen==12 && wd_starts(prop,"padding-left")){
        int used=0;int x=wd_num_at(val,&used);if(used)st->padL=x;
    }else if(propLen==13 && wd_starts(prop,"padding-right")){
        int used=0;int x=wd_num_at(val,&used);if(used)st->padR=x;
    }else if(propLen==14 && wd_starts(prop,"padding-bottom")){
        int used=0;int x=wd_num_at(val,&used);if(used)st->padB=x;
    }else if(propLen==6 && wd_starts(prop,"margin")){
        if(wd_starts(val,"auto")){st->center=1;st->marT=st->marB=0;st->marL=st->marR=0;}
        else{
            int t=-1,r=-1,b=-1,l=-1;
            // detect "Npx auto" common centering form
            char tmp[80];int n=0;for(;val[n] && n<79;n++)tmp[n]=val[n];tmp[n]=0;
            int used=0;int first=wd_num_at(tmp,&used);
            if(first>=0 && used>0){
                char *q=tmp+used;while(*q==' ')q++;
                if(wd_starts(q,"auto")){st->marT=first;st->marB=first;st->center=1;st->marL=st->marR=0;return;}
            }
            wd_parse_padding(val,&t,&r,&b,&l,1);
            if(t>=0)st->marT=t;if(r>=0)st->marR=r;if(b>=0)st->marB=b;if(l>=0)st->marL=l;
        }
    }else if(propLen==10 && wd_starts(prop,"margin-top")){
        int used=0;int x=wd_num_at(val,&used);if(used)st->marT=x;
    }else if(propLen==11 && wd_starts(prop,"margin-left")){
        int used=0;int x=wd_num_at(val,&used);if(used)st->marL=x;
    }else if(propLen==12 && wd_starts(prop,"margin-right")){
        int used=0;int x=wd_num_at(val,&used);if(used)st->marR=x;
    }else if(propLen==13 && wd_starts(prop,"margin-bottom")){
        int used=0;int x=wd_num_at(val,&used);if(used)st->marB=x;
    }else if(propLen==13 && wd_starts(prop,"border-radius")){
        int used=0;int x=wd_num_at(val,&used);if(used)st->radius=x;
    }else if(propLen==6 && wd_starts(prop,"border")){
        int u=0;int c=wd_color_at(val,&u);
        if(c<0 || c==0x7ffffffe){
            const char *p=val;while(*p){if(*p=='#'){c=wd_color_at(p,&u);break;}p++;}
        }
        if(c>=0 && c!=0x7ffffffe)st->border=c;
    }else if(propLen==9 && wd_starts(prop,"max-width")){
        int used=0;int x=wd_num_at(val,&used);if(used)st->width=x;
    }else if(propLen==5 && wd_starts(prop,"width")){
        int used=0;int x=wd_num_at(val,&used);
        if(used && !(x>=0 && val[used]=='%'))st->width=x;
    }else if(propLen==15 && wd_starts(prop,"text-decoration")){
        if(wd_starts(val,"underline"))st->underline=1;
        else if(wd_starts(val,"none"))st->underline=0;
    }else if(propLen==7 && wd_starts(prop,"display")){
        if(wd_starts(val,"none"))st->hidden=1;
    }else if(propLen==11 && wd_starts(prop,"line-height")){
        int used=0;int x=wd_num_at(val,&used);
        if(used){
            if(val[used]=='p' && val[used+1]=='x')st->lineH=x;
        }
    }
}
static void wd_parse_style_attr(const char *css,WdStyle *st){
    const char *p=css;
    while(p && *p){
        while(*p==' ' || *p==';' || *p=='\t')p++;
        if(!*p)break;
        const char *ps=p;
        while(*p && *p!=':' && *p!=';')p++;
        int pl=(int)(p-ps);
        while(pl>0 && ps[pl-1]==' ')pl--;
        if(*p!=':'){while(*p && *p!=';')p++;continue;}
        p++;
        const char *vs=p;
        while(*p && *p!=';')p++;
        int vl=(int)(p-vs);
        while(vl>0 && (vs[vl-1]==' ' || vs[vl-1]=='\t'))vl--;
        char vb[100];int n=vl<99?vl:99;for(int i=0;i<n;i++)vb[i]=vs[i];vb[n]=0;
        wd_apply_css_decl(ps,pl,vb,st);
    }
}

#define WD_CSS_MAX 40
typedef struct { char sel[24]; u8 kind; WdStyle st; } WdCssRule;
typedef struct { WdPage *p; WdCssRule rules[WD_CSS_MAX]; int ruleN; } WdCtx;
static void wd_add_rule(WdCtx *c,const char *sel,const char *decl,int declLen){
    if(c->ruleN>=WD_CSS_MAX)return;
    while(*sel==' ' || *sel=='\t')sel++;
    int sl=0;while(sel[sl] && sel[sl]!=' ' && sel[sl]!='\t' && sl<23)sl++;
    if(!sl)return;
    WdCssRule *r=&c->rules[c->ruleN];
    for(int i=0;i<sl;i++)r->sel[i]=sel[i];r->sel[sl]=0;
    if(r->sel[0]=='.'){r->kind=2;}
    else if(r->sel[0]=='#'){r->kind=3;}
    else if(r->sel[0]=='*'){r->kind=0;}
    else r->kind=1;
    wd_style_clear(&r->st);
    char db[200];int n=declLen<199?declLen:199;for(int i=0;i<n;i++)db[i]=decl[i];db[n]=0;
    wd_parse_style_attr(db,&r->st);
    c->ruleN++;
}
static void wd_collect_css(WdCtx *c,const char *html){
    const char *p=html;
    while(p && *p){
        if(*p=='<' && wd_starts(p,"<style")){
            p+=6;while(*p && *p!='>')p++;if(*p=='>')p++;
            const char *s=p;
            while(*p && !wd_starts(p,"</style"))p++;
            const char *e=p;
            // parse rules selector { declarations }
            const char *q=s;
            while(q<e){
                while(q<e && (*q==' '||*q=='\n'||*q=='\r'||*q=='\t'||*q=='>'||*q=='}'))q++;
                if(q>=e)break;
                if(*q=='/' && q+1<e && q[1]=='*'){q+=2;while(q+1<e && !(q[0]=='*'&&q[1]=='/'))q++;q+=2;continue;}
                const char *sel=q;
                while(q<e && *q!='{')q++;
                if(q>=e)break;
                int sLen=(int)(q-sel);
                const char *ds=q+1;
                while(q<e && *q!='}')q++;
                const char *de=q;
                // support comma-separated selectors
                int start=0;
                for(int i=0;i<=sLen;i++){
                    if(i==sLen || sel[i]==','){
                        char one[24];int k=0;
                        for(int j=start;j<i && k<23;j++)if(sel[j]!=' '&&sel[j]!='\n'&&sel[j]!='\r'&&sel[j]!='\t')one[k++]=sel[j];
                        one[k]=0;
                        if(k)wd_add_rule(c,one,ds,(int)(de-ds));
                        start=i+1;
                    }
                }
            }
        }else p++;
    }
}
static void wd_style_overlay(WdStyle *dst,const WdStyle *src){
    if(src->color>=0)dst->color=src->color;
    if(src->bg>=0)dst->bg=src->bg;
    if(src->border>=0)dst->border=src->border;
    if(src->size>=0)dst->size=src->size;
    if(src->bold>=0)dst->bold=src->bold;
    if(src->underline>=0)dst->underline=src->underline;
    if(src->align>=0)dst->align=src->align;
    if(src->padT>=0)dst->padT=src->padT;
    if(src->padR>=0)dst->padR=src->padR;
    if(src->padB>=0)dst->padB=src->padB;
    if(src->padL>=0)dst->padL=src->padL;
    if(src->marT>=0)dst->marT=src->marT;
    if(src->marR>=0)dst->marR=src->marR;
    if(src->marB>=0)dst->marB=src->marB;
    if(src->marL>=0)dst->marL=src->marL;
    if(src->radius>=0)dst->radius=src->radius;
    if(src->width>=0)dst->width=src->width;
    if(src->lineH>=0)dst->lineH=src->lineH;
    if(src->hidden)dst->hidden=1;
    if(src->center)dst->center=1;
}
static void wd_match_classes(const char *classes,const char *name){
    (void)classes;(void)name;
}
static int wd_class_has(const char *classes,const char *want){
    int wn=0;while(want[wn])wn++;
    const char *p=classes;
    while(p && *p){
        while(*p==' '||*p=='\t')p++;
        const char *s=p;while(*p && *p!=' ' && *p!='\t')p++;
        int n=(int)(p-s);
        if(n==wn){int ok=1;for(int i=0;i<n;i++)if(s[i]!=want[i]){ok=0;break;}if(ok)return 1;}
    }
    return 0;
}
static void wd_compute_style(WdCtx *c,const char *name,const char *tag,WdStyle *st){
    wd_style_clear(st);
    // Tag defaults (Fluent / Chromium-like documents).
    if(wd_eq(name,"body")){st->color=INK;st->size=1;st->padL=28;st->padR=28;st->padT=18;st->padB=18;}
    else if(wd_eq(name,"h1")){st->size=3;st->marT=6;st->marB=10;}
    else if(wd_eq(name,"h2")){st->size=2;st->marT=16;st->marB=6;}
    else if(wd_eq(name,"h3") || wd_eq(name,"h4")){st->size=1;st->bold=1;st->marT=10;st->marB=4;}
    else if(wd_eq(name,"p")){st->marB=8;}
    else if(wd_eq(name,"ul") || wd_eq(name,"ol")){st->padL=26;st->marT=4;st->marB=8;}
    else if(wd_eq(name,"li")){st->marB=3;}
    else if(wd_eq(name,"blockquote")){st->padL=14;st->padT=8;st->padB=8;st->marT=6;st->marB=8;st->bg=0xf3f6fb;st->radius=6;}
    else if(wd_eq(name,"a")){st->color=0x0067c0;st->underline=1;}
    else if(wd_eq(name,"code")){st->color=0x7a3e9d;}
    else if(wd_eq(name,"strong") || wd_eq(name,"b")){st->bold=1;}
    else if(wd_eq(name,"u")){st->underline=1;}
    char classes[80];wd_attr(tag,"class",classes,sizeof classes);
    char id[32];wd_attr(tag,"id",id,sizeof id);
    for(int i=0;i<c->ruleN;i++){
        WdCssRule *r=&c->rules[i];
        int hit=0;
        if(r->kind==0)hit=1;
        else if(r->kind==1)hit=wd_eq(r->sel,name);
        else if(r->kind==2)hit=wd_class_has(classes,r->sel+1);
        else if(r->kind==3)hit=wd_eq(r->sel+1,id);
        if(hit)wd_style_overlay(st,&r->st);
    }
    char inl[160];wd_attr(tag,"style",inl,sizeof inl);
    if(inl[0])wd_parse_style_attr(inl,st);
}

// ---- tiny JavaScript preprocessor -----------------------------------------
static char wd_js_src[6144];
static char wd_js_dst[6144];
typedef struct { char name[12]; char val[72]; } WdVar;
typedef struct { char id[20]; char val[220]; } WdMut;

static int wd_js_var_get(WdVar *vars,int n,const char *name,char *out,int max){
    for(int i=0;i<n;i++)if(wd_eq(vars[i].name,name)){
        int k=0;for(;vars[i].val[k] && k<max-1;k++)out[k]=vars[i].val[k];out[k]=0;return k;
    }
    out[0]=0;return 0;
}
static void wd_js_var_set(WdVar *vars,int *n,const char *name,const char *val){
    for(int i=0;i<*n;i++)if(wd_eq(vars[i].name,name)){
        int k=0;for(;val[k] && k<71;k++)vars[i].val[k]=val[k];vars[i].val[k]=0;return;
    }
    if(*n>=8)return;
    int k=0;for(;name[k] && k<11;k++)vars[*n].name[k]=name[k];vars[*n].name[k]=0;
    for(k=0;val[k] && k<71;k++)vars[*n].val[k]=val[k];vars[*n].val[k]=0;(*n)++;
}
static int wd_js_eval(const char *e,const char *end,WdVar *vars,int vn,char *out,int max);
static int wd_js_eval(const char *e,const char *end,WdVar *vars,int vn,char *out,int max){
    int o=0;const char *p=e;
    while(p<end){
        while(p<end && (*p==' '||*p=='\t'))p++;
        if(p>=end)break;
        const char *q=p;int inS=0,quote=0;
        // find top-level '+'
        while(q<end){
            char c=*q;
            if(inS){if(c=='\\' && q+1<end)q+=2;else if(c==quote)inS=0;}
            else if(c=='\'' || c=='"'){inS=1;quote=c;}
            else if(c=='+')break;
            q++;
        }
        const char *a=p,*b=q;
        while(a<b && (*a==' '||*a=='\t'||*a=='('))a++;
        while(b>a && (b[-1]==' '||b[-1]=='\t'))b--;
        if(b>a && a[0]=='(' && b[-1]==')'){a++;b--;}
        if(a<b && (a[0]=='"' || a[0]=='\'')){
            int qq=a[0];const char *s=a+1;
            while(s<b && *s!=qq){
                if(*s=='\\' && s+1<b){
                    s++;
                    char c=*s;
                    if(c=='n'||c=='t')c=' ';
                    else if(c=='"')c='"';
                    else if(c=='\'')c='\'';
                    if(o<max-1)out[o++]=c;
                    s++;
                }else{if(o<max-1)out[o++]=(char)*s;s++;}
            }
        }else if(a<b && wd_isdigit((unsigned char)*a)){
            while(a<b && (wd_isdigit((unsigned char)*a)||*a=='.')){
                if(o<max-1)out[o++]=*a;a++;
            }
        }else if(a<b && ((wd_lower((unsigned char)*a)>='a' && wd_lower((unsigned char)*a)<='z') || *a=='_')){
            char name[24];int n=0;const char *s=a;
            while(s<b && ((wd_lower((unsigned char)*s)>='a'&&wd_lower((unsigned char)*s)<='z') || wd_isdigit((unsigned char)*s) || *s=='_' || *s=='.')){
                if(n<23)name[n++]=*s;s++;
            }
            name[n]=0;
            if(wd_eq(name,"true")){if(o<max-4){out[o++]='t';out[o++]='r';out[o++]='u';out[o++]='e';}}
            else if(wd_eq(name,"false")){if(o<max-5){out[o++]='f';out[o++]='a';out[o++]='l';out[o++]='s';out[o++]='e';}}
            else{
                char tmp[80];int tn=wd_js_var_get(vars,vn,name,tmp,sizeof tmp);
                for(int k=0;k<tn && o<max-1;k++)out[o++]=tmp[k];
            }
        }
        if(q<end && *q=='+')p=q+1;else break;
    }
    out[o]=0;return o;
}
static void wd_js_append(char *out,int *ol,int max,const char *s,int n){
    for(int i=0;i<n && *ol<max-1;i++)out[(*ol)++]=s[i];
    out[*ol]=0;
}
static void wd_js_exec(WdPage *p,const char *code,int len,WdVar *vars,int *vn,WdMut *muts,int *mn,
                       char *out,int *ol,int max,int depth);

static void wd_js_exec(WdPage *p,const char *code,int len,WdVar *vars,int *vn,WdMut *muts,int *mn,
                       char *out,int *ol,int max,int depth){
    if(depth>3)return;
    int i=0;
    while(i<len){
        while(i<len && (code[i]==' '||code[i]=='\t'||code[i]=='\r'||code[i]=='\n'||code[i]==';'))i++;
        if(i>=len)break;
        if(code[i]=='/' && i+1<len && code[i+1]=='/'){while(i<len && code[i]!='\n')i++;continue;}
        if(code[i]=='/' && i+1<len && code[i+1]=='*'){i+=2;while(i+1<len && !(code[i]=='*'&&code[i+1]=='/'))i++;i+=2;continue;}
        int st=i;int inS=0,qq=0,paren=0;
        while(i<len){
            char c=code[i];
            if(inS){if(c=='\\'&&i+1<len)i+=2;else{if(c==qq)inS=0;i++;}}
            else if(c=='\''||c=='"'){inS=1;qq=c;i++;}
            else if(c=='('){paren++;i++;}
            else if(c==')'){if(paren)paren--;i++;}
            else if((c==';'||c=='\n') && !paren)break;
            else i++;
        }
        int se=i;if(i<len)i++;
        while(st<se && (code[st]==' '||code[st]=='\t'))st++;
        while(se>st && (code[se-1]==' '||code[se-1]=='\t'||code[se-1]=='\r'))se--;
        if(se<=st)continue;
        char s[400];int sl=se-st;if(sl>399)sl=399;for(int k=0;k<sl;k++)s[k]=code[st+k];s[sl]=0;

        // window.onload = function(){ ... }
        if(wd_starts(s,"window.onload") || wd_starts(s,"onload")){
            int l=0;while(l<sl && s[l]!='{')l++;
            if(l<sl){
                int r=sl-1;while(r>l && s[r]!='}')r--;
                if(r>l)wd_js_exec(p,s+l+1,r-l-1,vars,vn,muts,mn,out,ol,max,depth+1);
            }
            continue;
        }
        // document.title = expr
        if(wd_starts(s,"document.title")){
            int k=15;while(k<sl && (s[k]==' '||s[k]=='\t'))k++;
            if(k<sl && s[k]=='='){
                k++;char val[120];wd_js_eval(s+k,s+sl,vars,*vn,val,sizeof val);
                int t=0;while(val[t]==' '&&t<63)t++;
                int m=0;while(val[t+m] && m<63){p->title[m]=val[t+m];m++;}p->title[m]=0;
            }
            continue;
        }
        // document.write(...)
        if(wd_starts(s,"document.write") || wd_starts(s,"document.writeln")){
            int k=0;while(k<sl && s[k]!='(')k++;
            if(k<sl){
                int r=sl-1;while(r>k && s[r]!=')')r--;
                char val[300];wd_js_eval(s+k+1,s+r,vars,*vn,val,sizeof val);
                int vl=0;while(val[vl])vl++;
                wd_js_append(out,ol,max,val,vl);
                if(wd_starts(s,"document.writeln"))wd_js_append(out,ol,max," ",1);
            }
            continue;
        }
        // document.getElementById("id").innerHTML = expr
        if(wd_starts(s,"document.getElementById") || wd_starts(s,"getElementById")){
            int k=0;while(k<sl && s[k]!='(')k++;
            if(k<sl){
                const char *a=s+k+1,*b=s+sl;
                int r=k+1,inS=0,qq=0;
                while(r<sl){
                    char c=s[r];
                    if(inS){if(c==qq)inS=0;r++;}
                    else if(c=='\''||c=='"'){inS=1;qq=c;r++;}
                    else if(c==')'){b=s+r;break;}
                    else r++;
                }
                char id[24];int idn=0;
                for(const char *q=a;q<b && idn<23;q++)if(*q!='\''&&*q!='"'&&*q!=' '&&*q!='\t')id[idn++]=*q;
                id[idn]=0;
                int eq=r;while(eq<sl && s[eq]!='=')eq++;
                if(idn && eq<sl){
                    char val[220];wd_js_eval(s+eq+1,s+sl,vars,*vn,val,sizeof val);
                    if(*mn<6){
                        int m=0;for(;id[m] && m<19;m++)muts[*mn].id[m]=id[m];muts[*mn].id[m]=0;
                        for(m=0;val[m] && m<219;m++)muts[*mn].val[m]=val[m];muts[*mn].val[m]=0;
                        (*mn)++;
                    }
                }
            }
            continue;
        }
        // var/let/const name = expr
        if(wd_starts(s,"var ")||wd_starts(s,"let ")||wd_starts(s,"const ")){
            int k=wd_starts(s,"var ")?4:wd_starts(s,"let ")?4:6;
            while(k<sl && s[k]==' ')k++;
            char name[16];int nn=0;
            while(k<sl && ((wd_lower((unsigned char)s[k])>='a'&&wd_lower((unsigned char)s[k])<='z') || wd_isdigit((unsigned char)s[k]) || s[k]=='_')){
                if(nn<15)name[nn++]=s[k];k++;
            }
            name[nn]=0;
            while(k<sl && s[k]!='=')k++;
            if(nn && k<sl){k++;char val[72];wd_js_eval(s+k,s+sl,vars,*vn,val,sizeof val);wd_js_var_set(vars,vn,name,val);}
            continue;
        }
    }
}
static int wd_find_ci(const char *hay,int hlen,int start,const char *needle){
    int nl=0;while(needle[nl])nl++;
    for(int i=start;i+nl<=hlen;i++){
        int ok=1;for(int k=0;k<nl;k++)if(wd_lower((unsigned char)hay[i+k])!=wd_lower((unsigned char)needle[k])){ok=0;break;}
        if(ok)return i;
    }
    return -1;
}
static void wd_preprocess(WdPage *p,const char *in,char *out,int max){
    int o=0;WdVar vars[8];int vn=0;WdMut muts[6];int mn=0;
    int i=0,len=0;while(in && in[i]){len++;i++;}
    i=0;
    while(i<len && o<max-1){
        if(in[i]=='<' && wd_find_ci(in,len,i,"<script")==i && (i+7>=len || in[i+7]=='>'||in[i+7]==' ')){
            int openEnd=i+7;while(openEnd<len && in[openEnd]!='>')openEnd++;
            int bodyStart=openEnd<len?openEnd+1:len;
            int closeStart=wd_find_ci(in,len,bodyStart,"</script");
            int bodyEnd=closeStart>=0?closeStart:len;
            int closeEnd=bodyEnd;while(closeEnd<len && in[closeEnd]!='>')closeEnd++;if(closeEnd<len)closeEnd++;
            int bodyLen=bodyEnd-bodyStart;if(bodyLen>1200)bodyLen=1200;
            // external scripts are ignored (no network)
            int hasSrc=0;for(int k=i;k<openEnd;k++)if(wd_starts(in+k,"src="))hasSrc=1;
            if(!hasSrc && bodyLen>0){
                char sbuf[1210];for(int k=0;k<bodyLen;k++)sbuf[k]=in[bodyStart+k];sbuf[bodyLen]=0;
                int before=o;
                char *tmp=0;(void)tmp;
                // execute into a local output buffer then append
                char jout[1200];int jl=0;jout[0]=0;
                wd_js_exec(p,sbuf,bodyLen,vars,&vn,muts,&mn,jout,&jl,sizeof jout,0);
                // jout already null terminated; jl updated by wd_js_append
                for(int k=0;k<jl && o<max-1;k++)out[o++]=jout[k];
                (void)before;
            }
            i=closeEnd;
            continue;
        }
        out[o++]=in[i++];
    }
    out[o]=0;
    // Apply innerHTML/textContent mutations by replacing the element's content.
    for(int m=0;m<mn;m++){
        int len2=0;while(out[len2])len2++;
        char pat[28];int pn=0;pat[pn++]='i';pat[pn++]='d';pat[pn++]='=';pat[pn++]='"';
        for(int k=0;muts[m].id[k] && pn<27;k++)pat[pn++]=muts[m].id[k];pat[pn++]='"';pat[pn]=0;
        int pos=wd_find_ci(out,len2,0,pat);
        if(pos<0){pat[3]='\'';pat[pn-1]='\'';pos=wd_find_ci(out,len2,0,pat);}
        if(pos<0)continue;
        int openEnd=pos;while(openEnd<len2 && out[openEnd]!='>')openEnd++;
        if(openEnd>=len2)continue;
        int ns=pos;while(ns>0 && out[ns]!='<')ns--;
        char tn[16];int ti=0;int q=ns+1;
        if(q<len2 && out[q]=='/')continue;
        while(q<len2 && out[q]!=' ' && out[q]!='>' && ti<15)tn[ti++]=out[q++];
        tn[ti]=0;
        char closePat[20];closePat[0]='<';closePat[1]='/';int cp=2;
        for(int k=0;k<ti && cp<18;k++)closePat[cp++]=tn[k];closePat[cp]=0;
        int cs=wd_find_ci(out,len2,openEnd+1,closePat);
        if(cs<0)continue;
        int vlen=0;while(muts[m].val[vlen])vlen++;
        int newLen=openEnd+1+vlen+(len2-cs);
        if(newLen>=max)continue;
        int w=0;
        for(int k=0;k<=openEnd;k++)wd_js_dst[w++]=out[k];
        for(int k=0;k<vlen;k++)wd_js_dst[w++]=muts[m].val[k];
        for(int k=cs;k<len2;k++)wd_js_dst[w++]=out[k];
        wd_js_dst[w]=0;
        for(int k=0;k<=w;k++)out[k]=wd_js_dst[k];
    }
}

// ---- HTML subset renderer --------------------------------------------------
typedef struct {
    int left,right,boxX,boxW,y0,outerIdx,innerIdx,padB,marB,radius;
    int prevLeft,prevRight,prevSize,prevLineH,prevHasLine;
    int prevColor,prevBold,prevUnder,prevAlign;
} WdFrame;
typedef struct {
    int color,size,bold,under,href,align,lineH;
} WdTextState;

static int wd_block_tag(const char *n){
    return wd_eq(n,"body")||wd_eq(n,"div")||wd_eq(n,"p")||wd_eq(n,"h1")||wd_eq(n,"h2")||wd_eq(n,"h3")||
           wd_eq(n,"h4")||wd_eq(n,"ul")||wd_eq(n,"ol")||wd_eq(n,"li")||wd_eq(n,"blockquote")||
           wd_eq(n,"section")||wd_eq(n,"header")||wd_eq(n,"footer")||wd_eq(n,"main")||wd_eq(n,"article")||
           wd_eq(n,"nav")||wd_eq(n,"aside")||wd_eq(n,"form")||wd_eq(n,"table")||wd_eq(n,"tr")||
           wd_eq(n,"button")||wd_eq(n,"center")||wd_eq(n,"pre");
}
static void wd_render_html(WdPage *p,const char *html){
    WdCtx ctx;ctx.p=p;ctx.ruleN=0;
    wd_collect_css(&ctx,html);
    wd_preprocess(p,html,wd_js_src,sizeof wd_js_src);
    const char *src=wd_js_src;
    WdFrame stack[14];int depth=0;
    WdTextState ts;ts.color=INK;ts.size=1;ts.bold=0;ts.under=0;ts.href=0;ts.align=0;ts.lineH=26;
    WdTextState istack[14];int idepth=0;
    int left=28,right=804,lx=left,ly=18,hasLine=0;
    int i=0;
    while(src && src[i]){
        if(src[i]!='<'){
            char dec[420];int dn=0;
            int startSize=ts.size;
            while(src[i] && src[i]!='<' && dn<400){
                if(src[i]=='&'){char c;int k=wd_entity(src+i,&c);if(k){dec[dn++]=c;i+=k;continue;}}
                if(src[i]=='\n' || src[i]=='\r' || src[i]=='\t'){dec[dn++]=' ';i++;continue;}
                dec[dn++]=src[i++];
            }
            dec[dn]=0;
            if(dn){
                int sz=ts.size;
                int col=ts.color;
                wd_run(p,dec,sz,col,ts.href,ts.under,ts.align,left,right,ts.lineH,&lx,&ly,&hasLine);
                if(ts.align && lx>=left){/* aligned line stays shifted; next block resets lx */}
            }
            (void)startSize;
            continue;
        }
        if(wd_starts(src+i,"<!--")){
            i+=4;while(src[i] && !wd_starts(src+i,"-->"))i++;
            if(src[i])i+=3;continue;
        }
        int close=0;int j=i+1;
        if(src[j]=='/'){close=1;j++;}
        while(src[j]==' ')j++;
        char name[20];int nn=0;
        while(src[j] && src[j]!=' ' && src[j]!='>' && src[j]!='/' && nn<19)name[nn++]=src[j++];
        name[nn]=0;
        int tagStart=i+1;int t=j;
        while(src[t] && src[t]!='>')t++;
        int tagEnd=t;
        char tag[420];int tn=0;
        for(int k=tagStart;k<=tagEnd && k<tagStart+419;k++)tag[tn++]=(k<tagEnd?src[k]:0);
        tag[tn]=0;
        i=(src[tagEnd]=='>')?tagEnd+1:tagEnd;
        if(!nn)continue;
        // raw blocks
        if(!close && (wd_eq(name,"script") || wd_eq(name,"style"))){
            char end[24];end[0]='/';end[1]=0;int en=1;
            for(int k=0;name[k];k++)end[en++]=(char)wd_lower((unsigned char)name[k]);
            end[en]=0;
            while(src[i] && !wd_starts(src+i,end))i++;
            if(src[i]){while(src[i] && src[i]!='>')i++;if(src[i]=='>')i++;}
            continue;
        }
        if(wd_eq(name,"title")){
            if(!close){
                int s=i;while(src[i] && !wd_starts(src+i,"</title"))i++;
                char tbuf[256];int tl=i-s;if(tl>250)tl=250;
                wd_copy_decoded(tbuf,sizeof tbuf,src+s,tl);
                int k=0;while(tbuf[k]==' ')k++;
                int m=0;while(tbuf[k+m] && m<63){p->title[m]=tbuf[k+m];m++;}p->title[m]=0;
                if(src[i]){while(src[i] && src[i]!='>')i++;if(src[i]=='>')i++;}
            }
            continue;
        }
        if(wd_eq(name,"meta")||wd_eq(name,"link")||wd_eq(name,"head"))continue;
        if(wd_eq(name,"br")){
            if(hasLine){ly+=ts.lineH;hasLine=0;}else ly+=ts.lineH/2;
            lx=left;continue;
        }
        if(wd_eq(name,"hr")){
            if(hasLine){ly+=ts.lineH;hasLine=0;}
            wd_add_line(p,left,ly+6,right-left,0xdfe5ed);ly+=18;lx=left;continue;
        }
        if(wd_eq(name,"img")){
            char alt[120];wd_attr(tag,"alt",alt,sizeof alt);
            if(alt[0]){
                if(hasLine){ly+=ts.lineH;hasLine=0;lx=left;}
                WdStyle st;wd_compute_style(&ctx,name,tag,&st);
                int pad=4;int tw=wd_measure(alt,0)+16;
                wd_add_rect(p,left,ly,tw,26,6,0xeef2f7);
                wd_add_text(p,left+8,ly+5,alt,0x5d5d5d,0);
                ly+=32;lx=left;(void)pad;
            }
            continue;
        }
        // list item bullet before opening frame content
        if(wd_block_tag(name)){
            if(close){
                if(depth<=0)continue;
                WdFrame fr=stack[--depth];
                if(hasLine){ly+=ts.lineH;hasLine=0;}
                ly+=fr.padB;
                int h=ly-fr.y0;if(h<2)h=2;
                if(fr.outerIdx>=0){
                    WdItem *it=&p->item[fr.outerIdx];
                    it->x=(short)fr.boxX;it->y=(short)fr.y0;it->w=(short)fr.boxW;it->h=(short)h;
                    it->radius=(u8)clamp(fr.radius,0,255);
                }
                if(fr.innerIdx>=0){
                    WdItem *it=&p->item[fr.innerIdx];
                    it->x=(short)(fr.boxX+1);it->y=(short)(fr.y0+1);it->w=(short)(fr.boxW-2);it->h=(short)(h-2);
                    it->radius=(u8)clamp(fr.radius-1,0,255);
                }
                ly+=fr.marB;
                left=fr.prevLeft;right=fr.prevRight;lx=left;
                ts.color=fr.prevColor;ts.size=fr.prevSize;ts.bold=fr.prevBold;ts.under=fr.prevUnder;
                ts.align=fr.prevAlign;ts.lineH=fr.prevLineH;hasLine=0;
                if(depth==0 && wd_eq(name,"body")){/* done */}
                continue;
            }
            if(depth>=14)continue;
            WdStyle st;wd_compute_style(&ctx,name,tag,&st);
            if(st.hidden)continue;
            if(wd_eq(name,"body")||wd_eq(name,"html")){
                if(st.bg>=0)p->bgColor=st.bg;
            }
            if(hasLine){ly+=ts.lineH;hasLine=0;}
            // margins
            if(st.marT>0)ly+=st.marT;
            WdFrame fr;fr.prevLeft=left;fr.prevRight=right;fr.prevSize=ts.size;fr.prevLineH=ts.lineH;fr.prevHasLine=hasLine;
            fr.prevColor=ts.color;fr.prevBold=ts.bold;fr.prevUnder=ts.under;fr.prevAlign=ts.align;
            int avail=right-left;if(avail<60)avail=60;
            int bw=(st.width>0 && st.width<avail)?st.width:avail;
            int bx=left;
            if(st.center && bw<avail)bx=left+(avail-bw)/2;
            fr.boxX=bx;fr.boxW=bw;fr.y0=ly;fr.outerIdx=-1;fr.innerIdx=-1;
            fr.padB=st.padB>0?st.padB:0;fr.marB=st.marB>0?st.marB:0;fr.radius=st.radius>0?st.radius:0;
            if(st.bg>=0 || st.border>=0){
                if(st.border>=0){
                    fr.outerIdx=wd_reserve(p);
                    if(fr.outerIdx>=0){WdItem *it=&p->item[fr.outerIdx];it->color=(u32)st.border;it->radius=(u8)clamp(fr.radius,0,255);}
                    fr.innerIdx=wd_reserve(p);
                    if(fr.innerIdx>=0){WdItem *it=&p->item[fr.innerIdx];it->color=st.bg>=0?(u32)st.bg:p->bgColor;it->radius=(u8)clamp(fr.radius-1,0,255);}
                }else{
                    fr.innerIdx=wd_reserve(p);
                    if(fr.innerIdx>=0){WdItem *it=&p->item[fr.innerIdx];it->color=(u32)st.bg;it->radius=(u8)clamp(fr.radius,0,255);}
                }
            }
            // effective text style
            if(st.color>=0)ts.color=st.color;
            if(st.size>=0)ts.size=st.size;
            if(st.bold>=0)ts.bold=st.bold;
            if(st.underline>=0)ts.under=st.underline;
            if(st.align>=0)ts.align=st.align;
            if(ts.bold && ts.size==0)ts.size=1;
            if(st.lineH>0)ts.lineH=st.lineH;
            else ts.lineH=ts.size==0?20:ts.size==1?26:ts.size==2?34:44;
            int pl=st.padL>0?st.padL:0,pr=st.padR>0?st.padR:0,pt=st.padT>0?st.padT:0;
            left=bx+pl;right=bx+bw-pr;if(right<left+40)right=left+40;
            ly=fr.y0+pt;lx=left;
            stack[depth++]=fr;
            if(wd_eq(name,"li"))wd_add_rect(p,left-14,ly+(ts.lineH>18?8:5),6,6,3,0x0067c0);
            continue;
        }
        // inline tags
        if(wd_eq(name,"a")||wd_eq(name,"span")||wd_eq(name,"b")||wd_eq(name,"strong")||
           wd_eq(name,"i")||wd_eq(name,"em")||wd_eq(name,"u")||wd_eq(name,"code")||
           wd_eq(name,"small")||wd_eq(name,"mark")||wd_eq(name,"label")){
            if(close){
                if(idepth>0){ts=istack[--idepth];}
                continue;
            }
            if(idepth>=14)continue;
            istack[idepth++]=ts;
            WdStyle st;wd_compute_style(&ctx,name,tag,&st);
            if(st.color>=0)ts.color=st.color;
            if(st.size>=0)ts.size=st.size;
            if(st.bold>=0)ts.bold=st.bold;
            if(st.underline>=0)ts.under=st.underline;
            if(ts.bold && ts.size==0)ts.size=1;
            if(st.lineH>0)ts.lineH=st.lineH;
            if(wd_eq(name,"a")){
                char href[160];wd_attr(tag,"href",href,sizeof href);
                ts.href=href[0]?(int)wd_str(p,href):0;
                if(st.color<0)ts.color=0x0067c0;
                if(st.underline<0)ts.under=1;
            }else ts.href=0;
            continue;
        }
        // anything else ignored
    }
    if(hasLine){ly+=ts.lineH;hasLine=0;}
    p->contentH=ly+24;
}
static void wd_draw(WdPage *p,int viewY,int viewH,int scroll){
    for(int i=0;i<p->count;i++){
        WdItem *it=&p->item[i];
        int x=it->x,y=viewY+it->y-scroll;
        if(y+it->h<viewY || y>viewY+viewH)continue;
        if(it->kind==WD_RECT){if(it->w>0 && it->h>0)box(x,y,it->w,it->h,it->radius,it->color);}
        else if(it->kind==WD_ICON){icon(x,y,(int)it->href,(int)it->pad);}
        else if(it->kind==WD_LIBICON){lib_icon(x,y,(int)it->href,(int)it->pad,it->color);}
        else if(it->kind==WD_RULE)box(x,y,it->w,1,0,it->color);
        else{
            const char *t=p->pool+it->text;
            if(!*t)continue;
            label(x,y,t,it->color,it->size);
            if(it->kind==WD_LINK || it->kind==WD_UTEXT){
                int uy=y+(it->size==0?17:it->size==1?20:it->size==2?26:34);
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