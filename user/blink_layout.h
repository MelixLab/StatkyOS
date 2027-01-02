// Chromium/Blink-style style -> layout tree -> paint pipeline for WebDeck.
// Compact adaptation of the CSS box model and LayoutNG algorithms:
// block flow, inline formatting, flexbox, tables, floats and positioned boxes.
#pragma once
#ifndef BLINK_LAYOUT_H
#define BLINK_LAYOUT_H

#define BL_MAX_BOXES 2600
#define BL_MAX_RUNS 2600
#define BL_MAX_ABS 128
#define BL_MAX_FLOATS 12
#define BL_MAX_FLEX 40
#define BL_MAX_TABLE_ROWS 24
#define BL_MAX_COLS 12

typedef struct { short v; unsigned char u,pad; } BLen; // u:0 auto/none,1 px,2 percent

typedef struct {
    u32 color,bg,borderColor;
    BLen width,height,minW,maxW,minH,maxH;
    BLen mt,mr,mb,ml,padt,padr,padb,padl;
    BLen top,right,bottom,left;
    BLen flexBasis,rowGap,colGap;
    short lineH;
    short z;
    unsigned short grow,shrink;
    unsigned char display,position,float_,clear_,overflow,visibility,textAlign,whiteSpace,boxSizing;
    unsigned char flexDir,flexWrap,justify,alignItems,alignSelf;
    unsigned char fs,bold,underline,size;
    short bt,br,bb,bl;
} BStyle;

typedef struct BNode BNode;
struct BNode {
    NNode *dom;
    BNode *parent,*first,*last,*next;
    BStyle *st;
    short x,y,w,h,sx,sy,rf,rc;
    unsigned char kind;
};

typedef struct {
    const char *s;
    const char *href;
    u32 color;
    short x,y,w;
    unsigned short n;
    unsigned char size,flags; // 1 underline, 2 hidden
} BlRun;

static BNode *bl_root;
static int bl_box_count,bl_run_count,bl_abs_count,bl_max_bottom;
static BlRun *bl_runs;
static BNode *bl_abs_node[BL_MAX_ABS];
static BNode *bl_abs_owner[BL_MAX_ABS];

static int bl_px(css_fixed v,css_unit u,int em){
    if(u==CSS_UNIT_VH)return FIXTOINT(v)*NS_VIEW_H/100;
    if(u==CSS_UNIT_VW)return FIXTOINT(v)*NS_VIEW_W/100;
    if(u==CSS_UNIT_VMIN){int a=NS_VIEW_H<NS_VIEW_W?NS_VIEW_H:NS_VIEW_W;return FIXTOINT(v)*a/100;}
    if(u==CSS_UNIT_VMAX){int a=NS_VIEW_H>NS_VIEW_W?NS_VIEW_H:NS_VIEW_W;return FIXTOINT(v)*a/100;}
    return ns_len(v,u,NS_VIEW_W,em);
}
static void bl_len_get(css_fixed v,css_unit u,int em,BLen *o){
    o->u=0;o->v=0;
    if(u==CSS_UNIT_PCT){
        int p=FIXTOINT(v);if(p<0)p=0;if(p>1000)p=1000;
        o->u=2;o->v=(short)p;
    }else{
        int px=bl_px(v,u,em);if(px<-3000)px=-3000;if(px>8000)px=8000;
        o->u=1;o->v=(short)px;
    }
}
static int bl_len(const BLen *l,int base){
    if(l->u==2)return base*(int)l->v/100;
    if(l->u==1)return l->v;
    return 0;
}
static int bl_len_eq(const BLen *a,const BLen *b){return a->u==b->u&&a->v==b->v;}
static int bl_str_eq(const char *a,const char *b){if(!a||!b)return 0;while(*a&&*a==*b){a++;b++;}return *a==*b;}
static int bl_has_class(const NNode *n,const char *c){
    if(!n||n->type!=NS_ELEM||!n->classes)return 0;
    size_t l=0;while(c[l])l++;
    for(u16 i=0;i<n->nclass;i++){
        lwc_string *s=n->classes[i];
        if(lwc_string_length(s)==l && memcmp(lwc_string_data(s),c,l)==0)return 1;
    }
    return 0;
}
static int bl_tag(const NNode *n,const char *t){return ns_tag_is(n,t);}
static int bl_replaced_tag(const NNode *n){
    return bl_tag(n,"img")||bl_tag(n,"input")||bl_tag(n,"textarea")||bl_tag(n,"select")||
           bl_tag(n,"svg")||bl_tag(n,"video")||bl_tag(n,"canvas");
}
static int bl_skip_tag(const NNode *n){
    if(bl_tag(n,"input")){
        const char *ty=ns_attr_value((NNode*)n,"type");
        if(bl_str_eq(ty,"hidden"))return 1;
    }
    return bl_tag(n,"head")||bl_tag(n,"script")||bl_tag(n,"style")||bl_tag(n,"title")||
           bl_tag(n,"meta")||bl_tag(n,"link")||bl_tag(n,"base")||bl_tag(n,"noscript")||bl_tag(n,"template");
}
static void bl_shift_coords(BNode *b,int dx,int dy){
    if(!b||(!dx&&!dy))return;
    if(b->st && b->st->position==CSS_POSITION_FIXED)return;
    b->x=(short)(b->x+dx);b->y=(short)(b->y+dy);
    for(BNode *c=b->first;c;c=c->next)bl_shift_coords(c,dx,dy);
}
static void bl_shift_runs(BNode *b,int dx,int dy){
    if(!b||(!dx&&!dy))return;
    if(b->st && b->st->position==CSS_POSITION_FIXED)return;
    if(b->kind==1){
        for(int i=b->rf;i<b->rf+b->rc && i<bl_run_count;i++){
            bl_runs[i].x=(short)(bl_runs[i].x+dx);bl_runs[i].y=(short)(bl_runs[i].y+dy);
        }
    }
    for(BNode *c=b->first;c;c=c->next)bl_shift_runs(c,dx,dy);
}
static void bl_shift_all(BNode *b,int dx,int dy){
    if(!b||(!dx&&!dy))return;
    if(b->st && b->st->position==CSS_POSITION_FIXED)return;
    b->x=(short)(b->x+dx);b->y=(short)(b->y+dy);
    bl_shift_runs(b,dx,dy);
}

// ---- computed style -> compact layout style --------------------------------
static void bl_style_from_css(const css_computed_style *st,NNode *dom,BStyle *s){
    memset(s,0,sizeof *s);
    css_fixed v=0;css_unit u=CSS_UNIT_PX;
    s->display=(unsigned char)css_computed_display(st,dom&&dom->parent&&dom->parent->type==NS_DOC);
    if(s->display==CSS_DISPLAY_INHERIT||s->display==0)s->display=CSS_DISPLAY_BLOCK;
    s->position=(unsigned char)css_computed_position(st);
    if(s->position==CSS_POSITION_INHERIT)s->position=CSS_POSITION_STATIC;
    s->float_=(unsigned char)css_computed_float(st);
    if(s->float_==CSS_FLOAT_INHERIT)s->float_=CSS_FLOAT_NONE;
    s->clear_=(unsigned char)css_computed_clear(st);
    s->overflow=(unsigned char)css_computed_overflow_x(st);
    s->visibility=(unsigned char)css_computed_visibility(st);
    s->textAlign=(unsigned char)css_computed_text_align(st);
    s->whiteSpace=(unsigned char)css_computed_white_space(st);
    if(s->whiteSpace==CSS_WHITE_SPACE_INHERIT)s->whiteSpace=CSS_WHITE_SPACE_NORMAL;
    s->boxSizing=(unsigned char)css_computed_box_sizing(st);
    if(s->boxSizing==CSS_BOX_SIZING_INHERIT)s->boxSizing=CSS_BOX_SIZING_CONTENT_BOX;
    s->flexDir=(unsigned char)css_computed_flex_direction(st);
    if(s->flexDir==CSS_FLEX_DIRECTION_INHERIT)s->flexDir=CSS_FLEX_DIRECTION_ROW;
    s->flexWrap=(unsigned char)css_computed_flex_wrap(st);
    if(s->flexWrap==CSS_FLEX_WRAP_INHERIT)s->flexWrap=CSS_FLEX_WRAP_NOWRAP;
    s->justify=(unsigned char)css_computed_justify_content(st);
    s->alignItems=(unsigned char)css_computed_align_items(st);
    s->alignSelf=(unsigned char)css_computed_align_self(st);
    css_color col=0;
    if(css_computed_color(st,&col)==CSS_COLOR_COLOR)s->color=(u32)(col&0xffffff);else s->color=0x202124;
    css_color bgc=0;unsigned char bs=css_computed_background_color(st,&bgc);
    s->bg=0xffffffffu;
    if(bs==CSS_BACKGROUND_COLOR_COLOR){if((bgc>>24)>=0xC0)s->bg=(u32)(bgc&0xffffff);}
    else if(bs==CSS_BACKGROUND_COLOR_CURRENT_COLOR)s->bg=s->color;
    css_color bc=0;unsigned char bcs=css_computed_border_top_color(st,&bc);
    if(bcs==CSS_BORDER_COLOR_COLOR)s->borderColor=(u32)(bc&0xffffff);
    else if(bcs==CSS_BORDER_COLOR_CURRENT_COLOR)s->borderColor=s->color;
    else s->borderColor=0xc4cad3;
    s->fs=(unsigned char)ns_font_size(st);
    s->size=(unsigned char)ns_font_size_idx(s->fs);
    static const short lhs[4]={18,20,27,35};
    s->lineH=lhs[s->size&3];
    unsigned char fw=css_computed_font_weight(st);
    s->bold=(fw==CSS_FONT_WEIGHT_BOLD||fw>=CSS_FONT_WEIGHT_600);
    unsigned char td=css_computed_text_decoration(st);
    s->underline=(td==CSS_TEXT_DECORATION_UNDERLINE)||((td&CSS_TEXT_DECORATION_UNDERLINE)&&td!=CSS_TEXT_DECORATION_NONE);
    unsigned char ta=css_computed_text_align(st);
    if(ta==CSS_TEXT_ALIGN_CENTER||ta==CSS_TEXT_ALIGN_LIBCSS_CENTER)s->textAlign=1;
    else if(ta==CSS_TEXT_ALIGN_RIGHT||ta==CSS_TEXT_ALIGN_LIBCSS_RIGHT)s->textAlign=2;
    else s->textAlign=0;
    int em=s->fs;
    unsigned char r=css_computed_margin_top(st,&v,&u);if(r==CSS_MARGIN_SET)bl_len_get(v,u,em,&s->mt);
    r=css_computed_margin_right(st,&v,&u);if(r==CSS_MARGIN_SET)bl_len_get(v,u,em,&s->mr);
    r=css_computed_margin_bottom(st,&v,&u);if(r==CSS_MARGIN_SET)bl_len_get(v,u,em,&s->mb);
    r=css_computed_margin_left(st,&v,&u);if(r==CSS_MARGIN_SET)bl_len_get(v,u,em,&s->ml);
    r=css_computed_padding_top(st,&v,&u);if(r==CSS_PADDING_SET)bl_len_get(v,u,em,&s->padt);
    r=css_computed_padding_right(st,&v,&u);if(r==CSS_PADDING_SET)bl_len_get(v,u,em,&s->padr);
    r=css_computed_padding_bottom(st,&v,&u);if(r==CSS_PADDING_SET)bl_len_get(v,u,em,&s->padb);
    r=css_computed_padding_left(st,&v,&u);if(r==CSS_PADDING_SET)bl_len_get(v,u,em,&s->padl);
    s->bt=(short)ns_border_px(st,0);s->br=(short)ns_border_px(st,1);
    s->bb=(short)ns_border_px(st,2);s->bl=(short)ns_border_px(st,3);
    r=css_computed_width(st,&v,&u);if(r==CSS_WIDTH_SET)bl_len_get(v,u,em,&s->width);
    r=css_computed_height(st,&v,&u);if(r==CSS_HEIGHT_SET)bl_len_get(v,u,em,&s->height);
    r=css_computed_min_width(st,&v,&u);if(r==CSS_MIN_WIDTH_SET)bl_len_get(v,u,em,&s->minW);
    r=css_computed_max_width(st,&v,&u);if(r==CSS_MAX_WIDTH_SET)bl_len_get(v,u,em,&s->maxW);
    r=css_computed_min_height(st,&v,&u);if(r==CSS_MIN_HEIGHT_SET)bl_len_get(v,u,em,&s->minH);
    r=css_computed_max_height(st,&v,&u);if(r==CSS_MAX_HEIGHT_SET)bl_len_get(v,u,em,&s->maxH);
    r=css_computed_top(st,&v,&u);if(r==CSS_TOP_SET)bl_len_get(v,u,em,&s->top);
    r=css_computed_right(st,&v,&u);if(r==CSS_RIGHT_SET)bl_len_get(v,u,em,&s->right);
    r=css_computed_bottom(st,&v,&u);if(r==CSS_BOTTOM_SET)bl_len_get(v,u,em,&s->bottom);
    r=css_computed_left(st,&v,&u);if(r==CSS_LEFT_SET)bl_len_get(v,u,em,&s->left);
    r=css_computed_flex_basis(st,&v,&u);if(r==CSS_FLEX_BASIS_SET)bl_len_get(v,u,em,&s->flexBasis);
    r=css_computed_row_gap(st,&v,&u);if(r!=CSS_ROW_GAP_NORMAL)bl_len_get(v,u,em,&s->rowGap);
    r=css_computed_column_gap(st,&v,&u);if(r!=CSS_COLUMN_GAP_NORMAL)bl_len_get(v,u,em,&s->colGap);
    css_fixed g=0;
    css_computed_flex_grow(st,&g);s->grow=(unsigned short)clamp((int)((long long)g*1000/1024),0,30000);
    g=0;css_computed_flex_shrink(st,&g);if(g==0)s->shrink=0;else s->shrink=(unsigned short)clamp((int)((long long)g*1000/1024),0,30000);
    if(s->bt<0)s->bt=0;if(s->br<0)s->br=0;if(s->bb<0)s->bb=0;if(s->bl<0)s->bl=0;
    if(s->bt>24)s->bt=8;if(s->br>24)s->br=8;if(s->bb>24)s->bb=8;if(s->bl>24)s->bl=8;
}

// ---- build layout tree ------------------------------------------------------
static BNode *bl_new_box(unsigned char kind){
    if(bl_box_count>=BL_MAX_BOXES)return 0;
    BNode *b=(BNode*)ar_alloc(sizeof(BNode));
    if(!b)return 0;
    memset(b,0,sizeof *b);b->kind=kind;bl_box_count++;
    return b;
}
static void bl_append(BNode *p,BNode *c){
    if(!p||!c)return;
    c->parent=p;
    if(p->last){p->last->next=c;p->last=c;}else{p->first=p->last=c;}
}
static void bl_record_abs(BNode *n,BNode *owner){
    if(bl_abs_count>=BL_MAX_ABS)return;
    bl_abs_node[bl_abs_count]=n;bl_abs_owner[bl_abs_count]=owner;bl_abs_count++;
}
static BNode *bl_build_node(NNode *dom,BNode *parent,const css_computed_style *pcss,BNode *posAnc,const BStyle *pst,int depth);
static void bl_build_children(NNode *dom,BNode *parent,const css_computed_style *pcss,BNode *posAnc,const BStyle *pst,int depth){
    for(NNode *c=dom?dom->first:0;c;c=c->next){
        if(c->type==NS_TEXT){
            if(!c->text||!c->len)continue;
            int allws=1,hasnl=0;
            for(u32 i=0;i<c->len;i++){
                char ch=c->text[i];
                if(ch=='\n'||ch=='\r')hasnl=1;
                if(ch!=' '&&ch!='\t'&&ch!='\n'&&ch!='\r'&&ch!='\f')allws=0;
            }
            if(allws && (c->len>2 || hasnl))continue;
            BNode *t=bl_new_box(1);
            if(!t)continue;
            t->dom=c;bl_append(parent,t);
        }else if(c->type==NS_ELEM&&!bl_skip_tag(c)){
            bl_build_node(c,parent,pcss,posAnc,pst,depth+1);
        }
    }
}
static BNode *bl_build_node(NNode *dom,BNode *parent,const css_computed_style *pcss,BNode *posAnc,const BStyle *pst,int depth){
    (void)pst;
    if(depth>64)return 0;
    if(bl_skip_tag(dom))return 0;
    css_select_results *res=0;css_computed_style *cs=0;
    if(!ns_select_style(dom,pcss,&res,&cs))return 0;
    BStyle *s=(BStyle*)ar_alloc(sizeof(BStyle));
    if(!s){ns_style_free(cs);return 0;}
    bl_style_from_css(cs,dom,s);
    if(s->display==CSS_DISPLAY_NONE){ns_style_free(cs);return 0;}
    if(bl_replaced_tag(dom)&&(!s->width.u||!s->height.u)){
        if(!s->width.u&&dom->attr_w>0){s->width.u=1;s->width.v=dom->attr_w;}
        if(!s->height.u&&dom->attr_h>0){s->height.u=1;s->height.v=dom->attr_h;}
    }
    BNode *n=bl_new_box(0);
    if(!n){ns_style_free(cs);return 0;}
    n->dom=dom;n->st=s;bl_append(parent,n);
    BNode *curPos=posAnc;
    if(s->position==CSS_POSITION_ABSOLUTE){bl_record_abs(n,posAnc);}
    else if(s->position==CSS_POSITION_FIXED){bl_record_abs(n,0);}
    else if(s->position==CSS_POSITION_RELATIVE||s->position==CSS_POSITION_STICKY)curPos=n;
    if(bl_replaced_tag(dom)||bl_tag(dom,"br")||bl_tag(dom,"hr")){
        ns_style_free(cs);return n;
    }
    bl_build_children(dom,n,cs,curPos,s,depth);
    ns_style_free(cs);
    return n;
}

// ---- intrinsic sizing -------------------------------------------------------
static int bl_measure_n(const char *s,int n,int size){
    if(n<=0)return 0;
    char t[112];
    if(n>110){n=110;while(n>1 && ((unsigned char)s[n]&0xC0)==0x80)n--;}
    for(int i=0;i<n;i++)t[i]=s[i];
    t[n]=0;
    return wd_measure(t,size);
}
static void bl_replaced_defaults(BNode *b,BStyle *s,int *w,int *h,int em){
    (void)s;
    int dw=24,dh=24;
    if(bl_tag(b->dom,"input")){dw=160;dh=26;}
    else if(bl_tag(b->dom,"textarea")){dw=180;dh=44;}
    else if(bl_tag(b->dom,"select")){dw=120;dh=26;}
    else if(bl_tag(b->dom,"svg")){dw=16;dh=16;}
    else if(bl_tag(b->dom,"video")||bl_tag(b->dom,"canvas")){dw=240;dh=135;}
    if(b->dom->attr_w>0)dw=b->dom->attr_w;
    if(b->dom->attr_h>0)dh=b->dom->attr_h;
    if(bl_tag(b->dom,"img")&&dw==24&&dh==24&&b->dom->attr_w>0){dh=b->dom->attr_w*2/3;if(dh<1)dh=1;}
    *w=dw;*h=dh;(void)em;
}
static int bl_intrinsic_node(BNode *b,BStyle *pst,int maxW,int depth);
static int bl_intrinsic_children(BNode *b,BStyle *ps,int maxW,int depth){
    int best=0,linew=0;
    for(BNode *c=b->first;c;c=c->next){
        if(c->kind==1){
            int w=wd_measure(c->dom->text,ps->size);
            linew+=w;if(linew>best)best=linew;
        }else{
            BStyle *cs=c->st;if(!cs||cs->display==CSS_DISPLAY_NONE)continue;
            if(cs->position==CSS_POSITION_ABSOLUTE||cs->position==CSS_POSITION_FIXED)continue;
            int disp=cs->display;
            int inlineLv=(disp==CSS_DISPLAY_INLINE||disp==CSS_DISPLAY_INLINE_BLOCK||disp==CSS_DISPLAY_INLINE_FLEX||disp==CSS_DISPLAY_INLINE_TABLE||disp==CSS_DISPLAY_INLINE_GRID);
            int w=bl_intrinsic_node(c,ps,maxW,depth+1);
            if(inlineLv){linew+=w;if(linew>best)best=linew;}
            else{linew=0;if(w>best)best=w;}
        }
    }
    return best>maxW&&maxW>0?maxW:best;
}
static int bl_intrinsic_node(BNode *b,BStyle *pst,int maxW,int depth){
    if(!b||depth>12)return 0;
    if(b->kind==1)return wd_measure(b->dom->text,pst?pst->size:1);
    BStyle *s=b->st;if(!s||s->display==CSS_DISPLAY_NONE)return 0;
    if(s->width.u==1)return s->width.v;
    if(s->width.u==2)return maxW*s->width.v/100;
    int base=maxW>0?maxW:NS_VIEW_W;
    int pad=bl_len(&s->padl,base)+bl_len(&s->padr,base)+s->bl+s->br;
    if(bl_replaced_tag(b->dom)){int w,h;bl_replaced_defaults(b,s,&w,&h,s->fs);return w+pad;}
    int disp=s->display;
    if(disp==CSS_DISPLAY_FLEX||disp==CSS_DISPLAY_INLINE_FLEX){
        int vertical=(s->flexDir==CSS_FLEX_DIRECTION_COLUMN||s->flexDir==CSS_FLEX_DIRECTION_COLUMN_REVERSE);
        int gap=vertical?bl_len(&s->rowGap,0):bl_len(&s->colGap,0);if(gap<0)gap=0;
        int sum=0,mx=0,cnt=0;
        for(BNode *c=b->first;c&&cnt<BL_MAX_FLEX;c=c->next){
            if(c->kind==1)continue;
            BStyle *cs=c->st;if(!cs||cs->display==CSS_DISPLAY_NONE||cs->position==CSS_POSITION_ABSOLUTE||cs->position==CSS_POSITION_FIXED)continue;
            int w=bl_intrinsic_node(c,cs,maxW,depth+1);
            int ml=bl_len(&cs->ml,maxW),mr=bl_len(&cs->mr,maxW);
            if(vertical){if(w>mx)mx=w;}
            else{sum+=w+ml+mr;if(cnt)sum+=gap;}
            cnt++;
        }
        return (vertical?mx:sum)+pad;
    }
    int inner=bl_intrinsic_children(b,s,maxW-0,depth);
    return inner+pad;
}
static int bl_resolve_side(const BLen *l,int base,int *autop){
    if(l->u==0){if(autop)*autop=1;return 0;}
    if(autop)*autop=0;
    return bl_len(l,base);
}
static int bl_height_border(BNode *b,BStyle *s,int cbh){
    (void)b;
    int h=bl_len(&s->height,cbh>0?cbh:NS_VIEW_H);
    if(s->boxSizing!=CSS_BOX_SIZING_BORDER_BOX)h+=bl_len(&s->padt,cbh>0?cbh:NS_VIEW_W)+bl_len(&s->padb,cbh>0?cbh:NS_VIEW_W)+s->bt+s->bb;
    if(h<0)h=0;
    return h;
}
// cbw = containing block width for percentages; fillAvail = available width for auto fill
static int bl_calc_width(BNode *b,BStyle *s,int cbw,int fillAvail,int fill,int *mlo,int *mro){
    int ml=bl_len(&s->ml,cbw),mr=bl_len(&s->mr,cbw);
    int pad=bl_len(&s->padl,cbw)+bl_len(&s->padr,cbw)+s->bl+s->br;
    int w;
    if(s->width.u){
        w=bl_len(&s->width,cbw);
        if(s->boxSizing!=CSS_BOX_SIZING_BORDER_BOX)w+=pad;
    }else if(bl_replaced_tag(b->dom)){
        int dw,dh;bl_replaced_defaults(b,s,&dw,&dh,s->fs);w=dw+pad;
    }else if(fill){
        int base=fillAvail>0?fillAvail:cbw;
        w=base-ml-mr;if(w<0)w=0;
    }else{
        int iw=bl_intrinsic_node(b,s,cbw>0?cbw:NS_VIEW_W,0);
        w=iw+pad;
        int lim=(fillAvail>0?fillAvail:cbw)-ml-mr;
        if(lim>0&&w>lim)w=lim;
        if(w<0)w=0;
    }
    int minw=0,maxw=0;
    if(s->minW.u){minw=bl_len(&s->minW,cbw);if(s->boxSizing!=CSS_BOX_SIZING_BORDER_BOX)minw+=pad;}
    if(s->maxW.u){maxw=bl_len(&s->maxW,cbw);if(s->boxSizing!=CSS_BOX_SIZING_BORDER_BOX)maxw+=pad;if(maxw<0)maxw=0;}
    if(s->minW.u&&w<minw)w=minw;
    if(s->maxW.u&&maxw>=0&&w>maxw)w=maxw;
    if(w<0)w=0;if(w>4000)w=4000;
    if(mlo)*mlo=ml;if(mro)*mro=mr;
    return w;
}
static int bl_is_inline_level(BNode *b){
    if(!b)return 0;
    if(b->kind==1)return 1;
    BStyle *s=b->st;if(!s)return 0;
    int d=s->display;
    return d==CSS_DISPLAY_INLINE||d==CSS_DISPLAY_INLINE_BLOCK||d==CSS_DISPLAY_INLINE_TABLE||
           d==CSS_DISPLAY_INLINE_FLEX||d==CSS_DISPLAY_INLINE_GRID;
}

// ---- inline formatting ------------------------------------------------------
typedef struct { short side,x1,x2,y1,y2; } BlFloat;
typedef struct {
    int cx,cw,cy,ch;
    BlFloat *fl;int nfl;
} BlBlock;
typedef struct {
    BlBlock *blk;
    int x,y,left,right,lineH;
    int lineFirstRun,lineBoxN;
    BNode *lineBox[8];
    int align,noWrap,has,pendingSpace;
    int lineFirstBox;
} BlLine;

static int bl_layout_box(BNode *b,int bx,int by,int w,int cbw,int cbh,int forcedH);
static int bl_layout_flow(BNode *b,BStyle *s,int cx,int cy,int cw,int cbh);
static int bl_layout_flex(BNode *b,BStyle *s,int cx,int cy,int cw,int cbh);
static int bl_layout_table(BNode *b,BStyle *s,int cx,int cy,int cw,int cbh);
static void bl_inline_walk(BlLine *L,BNode *parent,const char *href,int depth);

static void bl_float_bounds(BlBlock *bk,int y,int *l,int *r){
    int left=bk->cx,right=bk->cx+bk->cw;
    for(int i=0;i<bk->nfl;i++){
        BlFloat *f=&bk->fl[i];
        if(f->y1<y+24 && f->y2>y){
            if(f->side==0){if(f->x2+4>left)left=f->x2+4;}
            else{if(f->x1-4<right)right=f->x1-4;}
        }
    }
    if(right<left+24)right=left+24;
    *l=left;*r=right;
}
static void bl_line_newline(BlLine *L){
    if(L->has){
        int avail=L->right-L->left,lw=L->x-L->left;
        int shift=L->align==1?(avail-lw)/2:L->align==2?(avail-lw):0;
        if(shift>0){
            for(int i=L->lineFirstRun;i<bl_run_count;i++)bl_runs[i].x=(short)(bl_runs[i].x+shift);
            for(int i=0;i<L->lineBoxN;i++)if(L->lineBox[i])bl_shift_coords(L->lineBox[i],shift,0);
        }
        L->y+=L->lineH?L->lineH:18;
    }
    L->lineFirstRun=bl_run_count;L->lineBoxN=0;L->lineH=0;L->has=0;L->pendingSpace=0;
    if(L->noWrap){L->left=L->blk->cx;L->right=L->blk->cx+L->blk->cw;}
    else bl_float_bounds(L->blk,L->y,&L->left,&L->right);
    L->x=L->left;
}
static void bl_line_flush(BlLine *L){
    if(!L->has)return;
    int avail=L->right-L->left,lw=L->x-L->left;
    int shift=L->align==1?(avail-lw)/2:L->align==2?(avail-lw):0;
    if(shift>0){
        for(int i=L->lineFirstRun;i<bl_run_count;i++)bl_runs[i].x=(short)(bl_runs[i].x+shift);
        for(int i=0;i<L->lineBoxN;i++)if(L->lineBox[i])bl_shift_coords(L->lineBox[i],shift,0);
    }
    L->y+=L->lineH?L->lineH:18;
    L->lineFirstRun=bl_run_count;L->lineBoxN=0;L->lineH=0;L->has=0;L->pendingSpace=0;
    L->x=L->left;
}
static void bl_emit_run(BlLine *L,const char *s,int n,BStyle *st,const char *href){
    if(n<=0||bl_run_count>=BL_MAX_RUNS)return;
    int w=bl_measure_n(s,n,st->size);
    BlRun *r=&bl_runs[bl_run_count++];
    r->s=s;r->n=(unsigned short)n;r->x=(short)L->x;r->y=(short)L->y;r->w=(short)w;
    r->color=st->color;r->size=st->size;
    r->flags=(unsigned char)((st->underline?1:0)|((st->visibility==CSS_VISIBILITY_HIDDEN)?2:0));
    r->href=href;
    L->x+=w;if(L->x>L->right+400)L->x=L->right+400;
    L->has=1;L->pendingSpace=0;
    int lh=st->lineH;if(lh<14)lh=18;if(lh>L->lineH)L->lineH=lh;
}
static int bl_utf8_len(unsigned char c){
    if(c<0x80)return 1;if((c&0xE0)==0xC0)return 2;if((c&0xF0)==0xE0)return 3;if((c&0xF8)==0xF0)return 4;return 1;
}
static int bl_cp_at(const char *s,int rem){
    const unsigned char *p=(const unsigned char*)s;
    unsigned char c=p[0];
    if(c<0x80)return c;
    if((c&0xE0)==0xC0&&rem>=2)return ((c&31)<<6)|(p[1]&63);
    if((c&0xF0)==0xE0&&rem>=3)return ((c&15)<<12)|((p[1]&63)<<6)|(p[2]&63);
    if((c&0xF8)==0xF0&&rem>=4)return ((c&7)<<18)|((p[1]&63)<<12)|((p[2]&63)<<6)|(p[3]&63);
    return c;
}
static void bl_place_token(BlLine *L,const char *s,int n,BStyle *st,const char *href){
    while(n>0){
        int tw=bl_measure_n(s,n,st->size);
        int avail=L->right-L->x;
        if(tw<=avail || L->noWrap){
            bl_emit_run(L,s,n,st,href);
            return;
        }
        if(L->has){
            bl_line_newline(L);
            continue;
        }
        int cl=bl_utf8_len((unsigned char)s[0]);if(cl>n)cl=n;
        int cw=bl_measure_n(s,cl,st->size);
        if(cw>avail && L->has){bl_line_newline(L);continue;}
        bl_emit_run(L,s,cl,st,href);
        s+=cl;n-=cl;
        if(n>0 && L->x>=L->right-1)bl_line_newline(L);
    }
}
static void bl_inline_text(BlLine *L,BNode *node,BStyle *st,const char *href){
    node->rf=(short)bl_run_count;node->rc=0;
    const char *s=node->dom->text;
    if(!s||!node->dom->len)return;
    int len=(int)node->dom->len;
    int pre=(st->whiteSpace==CSS_WHITE_SPACE_PRE||st->whiteSpace==CSS_WHITE_SPACE_PRE_WRAP||st->whiteSpace==CSS_WHITE_SPACE_PRE_LINE);
    int keepnl=(st->whiteSpace==CSS_WHITE_SPACE_PRE||st->whiteSpace==CSS_WHITE_SPACE_PRE_WRAP||st->whiteSpace==CSS_WHITE_SPACE_PRE_LINE);
    int i=0;
    while(i<len){
        unsigned char c=(unsigned char)s[i];
        if(c=='\n'&&keepnl){bl_line_newline(L);i++;continue;}
        if(!pre&&(c==' '||c=='\t'||c=='\n'||c=='\r'||c=='\f')){
            while(i<len){
                c=(unsigned char)s[i];
                if(c==' '||c=='\t'||c=='\n'||c=='\r'||c=='\f')i++;else break;
            }
            if(L->has)L->pendingSpace=1;
            continue;
        }
        int tok;
        if(c<0x80){
            int j=i;
            while(j<len){
                unsigned char d=(unsigned char)s[j];
                if(d==' '||d=='\t'||d=='\n'||d=='\r'||d=='\f')break;
                if(d>=0x80){
                    int cl=bl_utf8_len(d);if(j+cl>len)cl=len-j;
                    int cp=bl_cp_at(s+j,len-j);
                    if(cp>=0x2E80)break;
                    j+=cl;continue;
                }
                j++;
                if(d=='-'||d=='/'||d=='?'||d=='&')break;
                if(j-i>=80)break;
            }
            tok=j-i;if(tok<1)tok=1;
        }else{
            int cp=bl_cp_at(s+i,len-i);
            if(cp>=0x2E80){tok=bl_utf8_len(c);if(i+tok>len)tok=len-i;}
            else{
                int j=i;
                while(j<len){
                    unsigned char d=(unsigned char)s[j];
                    if(d==' '||d=='\t'||d=='\n'||d=='\r')break;
                    int cl=bl_utf8_len(d);if(j+cl>len)cl=len-j;
                    int cp2=bl_cp_at(s+j,len-j);
                    if(cp2>=0x2E80)break;
                    j+=cl;if(j-i>=80)break;
                }
                tok=j-i;if(tok<1)tok=bl_utf8_len(c);
            }
        }
        if(tok>len-i)tok=len-i;
        int tw=bl_measure_n(s+i,tok,st->size);
        int spw=L->pendingSpace?wd_measure(" ",st->size):0;
        if(spw){
            if(L->x+spw+tw>L->right && L->has && !L->noWrap){bl_line_newline(L);spw=0;}
            else{L->x+=spw;L->pendingSpace=0;}
        }
        if(!L->noWrap && L->has && L->x+tw>L->right)bl_line_newline(L);
        bl_place_token(L,s+i,tok,st,href);
        i+=tok;
        if(L->y>26000){node->rc=(short)(bl_run_count-node->rf);return;}
    }
    node->rc=(short)(bl_run_count-node->rf);
}
static void bl_inline_atomic(BlLine *L,BNode *c,const char *href,int depth){
    BStyle *s=c->st;if(!s)return;
    BlBlock *bk=L->blk;
    int ml=bl_len(&s->ml,bk->cw),mr=bl_len(&s->mr,bk->cw);
    int mt=bl_len(&s->mt,bk->cw),mb=bl_len(&s->mb,bk->cw);
    int avail=L->right-L->left;if(avail<16)avail=16;
    int w=bl_calc_width(c,s,bk->cw,avail,0,&ml,&mr);
    int outer=ml+w+mr;
    if(L->has && L->x+outer>L->right && !L->noWrap)bl_line_newline(L);
    int bx=L->x+ml;if(bx<0)bx=0;
    int by=L->y+mt;
    if(by<0)by=0;
    int h=bl_layout_box(c,bx,by,w,bk->cw,0,-1);
    int end=bx+w+mr;if(end>L->x)L->x=end;
    if(L->x<L->left)L->x=L->left;
    L->has=1;L->pendingSpace=0;
    int lh=mt+h+mb;if(lh>L->lineH)L->lineH=lh;
    if(L->lineBoxN<8)L->lineBox[L->lineBoxN++]=c;
    const char *lh2=(s->underline&&href)?href:href;
    if(bl_tag(c->dom,"a")&&c->dom->href)lh2=c->dom->href;
    (void)lh2;(void)depth;
}
static void bl_inline_walk(BlLine *L,BNode *parent,const char *href,int depth){
    if(depth>24)return;
    for(BNode *c=parent->first;c;c=c->next){
        if(L->y>26000)return;
        if(c->kind==1){if(parent->st)bl_inline_text(L,c,parent->st,href);continue;}
        BStyle *s=c->st;if(!s||s->display==CSS_DISPLAY_NONE)continue;
        if(s->position==CSS_POSITION_ABSOLUTE||s->position==CSS_POSITION_FIXED){c->sx=(short)L->x;c->sy=(short)L->y;continue;}
        const char *nh=(bl_tag(c->dom,"a")&&c->dom->href)?c->dom->href:href;
        if(bl_tag(c->dom,"br")){bl_line_newline(L);continue;}
        int d=s->display;
        int isInline=(d==CSS_DISPLAY_INLINE);
        if(isInline){
            // inline background is painted by its text runs; recurse into children
            bl_inline_walk(L,c,nh,depth+1);
        }else{
            bl_inline_atomic(L,c,nh,depth+1);
        }
    }
}

// ---- flex layout ------------------------------------------------------------
typedef struct {
    BNode *n;BStyle *s;
    int ml,mr,mt,mb;
    int w,h,base,grow,shrink;
} BlFItem;
static int bl_flex_line(BlFItem *it,int a,int b,int n,int cx,int y,int cw,int gap,BStyle *s,int *outH){
    (void)a;(void)b;
    if(n<=0){*outH=0;return 0;}
    int total=0,sumG=0,sumS=0;
    for(int i=0;i<n;i++){
        total+=it[i].base+it[i].ml+it[i].mr;
        if(i)total+=gap;
        sumG+=it[i].grow;
        int sb=it[i].shrink*it[i].base;sumS+=sb;
        it[i].w=it[i].base;
    }
    int freev=cw-total;
    int start=0,extraGap=gap;
    if(freev>0){
        if(sumG>0){
            int used=0;
            for(int i=0;i<n;i++){
                int add=(int)((long long)freev*it[i].grow/sumG);
                it[i].w=it[i].base+add;used+=add;
            }
            if(used<freev)it[n-1].w+=freev-used;
        }else{
            int jc=s->justify;
            if(jc==CSS_JUSTIFY_CONTENT_FLEX_END)start=freev;
            else if(jc==CSS_JUSTIFY_CONTENT_CENTER)start=freev/2;
            else if(jc==CSS_JUSTIFY_CONTENT_SPACE_BETWEEN){extraGap+=n>1?freev/(n-1):0;}
            else if(jc==CSS_JUSTIFY_CONTENT_SPACE_AROUND){start=freev/(2*n);extraGap+=freev/n;}
            else if(jc==CSS_JUSTIFY_CONTENT_SPACE_EVENLY){start=freev/(n+1);extraGap+=freev/(n+1);}
        }
    }else if(freev<0 && sumS>0){
        int need=-freev;
        for(int i=0;i<n;i++){
            int sb=it[i].shrink*it[i].base;
            int cut=(int)((long long)need*sb/sumS);
            int nw=it[i].base-cut;if(nw<0)nw=0;
            it[i].w=nw;
        }
    }
    int x=cx+start,cross=0;
    for(int i=0;i<n;i++){
        BlFItem *f=&it[i];
        f->h=bl_layout_box(f->n,x+f->ml,y+f->mt,f->w,cw,0,-1);
        int outer=f->h+f->mt+f->mb;if(outer>cross)cross=outer;
        x+=f->w+f->ml+f->mr+extraGap;
    }
    for(int i=0;i<n;i++){
        BlFItem *f=&it[i];
        int al=f->s->alignSelf;
        if(al==CSS_ALIGN_SELF_AUTO||al==CSS_ALIGN_SELF_INHERIT)al=s->alignItems;
        if(al==0||al==CSS_ALIGN_ITEMS_INHERIT)al=CSS_ALIGN_ITEMS_STRETCH;
        int wantH=cross-f->mt-f->mb;
        if(al==CSS_ALIGN_ITEMS_STRETCH && !f->s->height.u && wantH>f->h){
            f->n->h=(short)wantH;
            if(f->n->y+f->n->h>bl_max_bottom)bl_max_bottom=f->n->y+f->n->h;
        }else if(al==CSS_ALIGN_ITEMS_CENTER && wantH>f->h){
            int dy=(wantH-f->h)/2;bl_shift_all(f->n,0,dy);
        }else if(al==CSS_ALIGN_ITEMS_FLEX_END && wantH>f->h){
            bl_shift_all(f->n,0,wantH-f->h);
        }
    }
    *outH=cross;
    return 0;
}
static int bl_layout_flex(BNode *b,BStyle *s,int cx,int cy,int cw,int cbh){
    (void)cbh;
    BlFItem it[BL_MAX_FLEX];int n=0;
    for(BNode *c=b->first;c&&n<BL_MAX_FLEX;c=c->next){
        if(c->kind==1)continue;
        BStyle *cs=c->st;if(!cs||cs->display==CSS_DISPLAY_NONE)continue;
        if(cs->position==CSS_POSITION_ABSOLUTE||cs->position==CSS_POSITION_FIXED){c->sx=(short)cx;c->sy=(short)cy;continue;}
        BlFItem *f=&it[n++];memset(f,0,sizeof *f);
        f->n=c;f->s=cs;
        f->ml=bl_len(&cs->ml,cw);f->mr=bl_len(&cs->mr,cw);
        f->mt=bl_len(&cs->mt,cw);f->mb=bl_len(&cs->mb,cw);
        f->grow=cs->grow;f->shrink=cs->shrink?cs->shrink:1000;
    }
    if(!n)return 0;
    int vertical=(s->flexDir==CSS_FLEX_DIRECTION_COLUMN||s->flexDir==CSS_FLEX_DIRECTION_COLUMN_REVERSE);
    if(vertical){
        int gap=bl_len(&s->rowGap,cbh>0?cbh:NS_VIEW_H);if(gap<0)gap=0;
        int y=cy;
        for(int i=0;i<n;i++){
            BlFItem *f=&it[i];BStyle *cs=f->s;
            int w;
            int al=cs->alignSelf;
            if(al==CSS_ALIGN_SELF_AUTO||al==CSS_ALIGN_SELF_INHERIT)al=s->alignItems;
            if(cs->width.u||bl_replaced_tag(f->n->dom))w=bl_calc_width(f->n,cs,cw,0,0,&f->ml,&f->mr);
            else if(al==CSS_ALIGN_ITEMS_CENTER||al==CSS_ALIGN_ITEMS_FLEX_END){
                w=bl_calc_width(f->n,cs,cw,cw,0,&f->ml,&f->mr);
                int lim=cw-f->ml-f->mr;if(w>lim)w=lim;
            }else{w=cw-f->ml-f->mr;if(w<0)w=0;}
            int x=cx+f->ml;
            if(al==CSS_ALIGN_ITEMS_CENTER)x=cx+(cw-(w+f->ml+f->mr))/2+f->ml;
            else if(al==CSS_ALIGN_ITEMS_FLEX_END)x=cx+cw-w-f->mr;
            int h=bl_layout_box(f->n,x,y+f->mt,w,cw,0,-1);
            y+=f->mt+h+f->mb+gap;
            if(y>26000)break;
        }
        int h=y-cy-(n?gap:0);return h>0?h:0;
    }
    int gap=bl_len(&s->colGap,cw);if(gap<0)gap=0;
    for(int i=0;i<n;i++)it[i].base=bl_calc_width(it[i].n,it[i].s,cw,0,0,&it[i].ml,&it[i].mr);
    int wrap=(s->flexWrap==CSS_FLEX_WRAP_WRAP||s->flexWrap==CSS_FLEX_WRAP_WRAP_REVERSE);
    int y=cy;
    if(!wrap){
        int h=0;bl_flex_line(it,0,n,n,cx,y,cw,gap,s,&h);
        return h;
    }
    int rem=cw;
    // Greedy line breaking, then lay each line out with the shared line helper.
    int start=0;
    for(int i=0;i<=n;i++){
        int last=(i==n);
        if(!last && i>start){
            int need=it[i].base+it[i].ml+it[i].mr+(i>start?gap:0);
            if(need>rem){last=1;}
        }
        if(last){
            int cnt=i-start;
            if(cnt>0){
                int lineH=0;bl_flex_line(it+start,0,cnt,cnt,cx,y,cw,gap,s,&lineH);
                y+=lineH+bl_len(&s->rowGap,0);
                rem=cw;
            }
            start=i;
        }else{
            rem-=it[i].base+it[i].ml+it[i].mr+(i>start?gap:0);
        }
    }
    int h=y-cy-bl_len(&s->rowGap,0);return h>0?h:0;
}

// ---- table layout -----------------------------------------------------------
static int bl_table_row(BNode *table,BNode *row,int cx,int y,int cw,int *colW,int ncols,int *outH){
    BlFItem cells[BL_MAX_COLS];int n=0;
    for(BNode *c=row->first;c&&n<BL_MAX_COLS;c=c->next){
        if(c->kind==1)continue;
        BStyle *cs=c->st;if(!cs||cs->display==CSS_DISPLAY_NONE)continue;
        if(cs->display!=CSS_DISPLAY_TABLE_CELL)continue;
        BlFItem *f=&cells[n++];memset(f,0,sizeof *f);f->n=c;f->s=cs;
        f->ml=bl_len(&cs->ml,cw);f->mr=bl_len(&cs->mr,cw);
        f->mt=bl_len(&cs->mt,cw);f->mb=bl_len(&cs->mb,cw);
    }
    if(!n){*outH=0;return 0;}
    int x=cx,rowH=0;
    for(int i=0;i<n;i++){
        BlFItem *f=&cells[i];
        int w=colW[i<ncols?i:ncols-1];if(w<8)w=8;
        int h=bl_layout_box(f->n,x+f->ml,y+f->mt,w,cw,0,-1);
        int outer=h+f->mt+f->mb;if(outer>rowH)rowH=outer;
        x+=w+f->ml+f->mr;
        if(x>cx+cw+200)break;
    }
    for(int i=0;i<n;i++){
        int need=rowH-cells[i].mt-cells[i].mb;
        if(need>cells[i].n->h)cells[i].n->h=(short)need;
    }
    *outH=rowH;(void)table;
    return 0;
}
static int bl_layout_table(BNode *b,BStyle *s,int cx,int cy,int cw,int cbh){
    (void)s;(void)cbh;
    BNode *rows[BL_MAX_TABLE_ROWS];int nr=0;
    for(BNode *c=b->first;c&&nr<BL_MAX_TABLE_ROWS;c=c->next){
        if(c->kind==1)continue;BStyle *cs=c->st;if(!cs)continue;
        int d=cs->display;
        if(d==CSS_DISPLAY_TABLE_ROW){rows[nr++]=c;}
        else if(d==CSS_DISPLAY_TABLE_ROW_GROUP||d==CSS_DISPLAY_TABLE_HEADER_GROUP||d==CSS_DISPLAY_TABLE_FOOTER_GROUP){
            for(BNode *r=c->first;r&&nr<BL_MAX_TABLE_ROWS;r=r->next)if(r->st&&r->st->display==CSS_DISPLAY_TABLE_ROW)rows[nr++]=r;
        }
    }
    if(nr==0){
        // Try direct cells as a single row.
        int has=0;for(BNode *c=b->first;c;c=c->next)if(c->st&&c->st->display==CSS_DISPLAY_TABLE_CELL){has=1;break;}
        if(!has)return bl_layout_flow(b,s,cx,cy,cw,cbh);
        // synthesize by laying direct cells in one line
        int x=cx,y=cy,rowH=0,n=0;int colW=BL_MAX_COLS>0?cw/1:cw;
        for(BNode *c=b->first;c&&n<BL_MAX_COLS;c=c->next){
            BStyle *cs=c->st;if(!cs||cs->display!=CSS_DISPLAY_TABLE_CELL)continue;
            int w=bl_calc_width(c,cs,cw,0,0,0,0);if(w<24)w=24;
            int h=bl_layout_box(c,x,y,w,cw,0,-1);
            if(h>rowH)rowH=h;x+=w;n++;
        }
        (void)colW;return rowH;
    }
    int colW[BL_MAX_COLS];int ncols=0;
    for(int i=0;i<BL_MAX_COLS;i++)colW[i]=0;
    for(int ri=0;ri<nr;ri++){
        int ci=0;
        for(BNode *c=rows[ri]->first;c&&ci<BL_MAX_COLS;c=c->next){
            if(c->kind==1)continue;BStyle *cs=c->st;if(!cs||cs->display!=CSS_DISPLAY_TABLE_CELL)continue;
            int w=bl_calc_width(c,cs,cw,0,0,0,0);
            if(w>colW[ci])colW[ci]=w;
            ci++;
        }
        if(ci>ncols)ncols=ci;
    }
    if(ncols<1)ncols=1;
    int sum=0;for(int i=0;i<ncols;i++)sum+=colW[i];
    if(sum<=0)sum=1;
    int extra=cw-sum;
    if(extra>0){
        for(int i=0;i<ncols;i++)colW[i]+=extra/ncols;
        colW[ncols-1]+=extra-(extra/ncols)*ncols;
    }else if(extra<0){
        for(int i=0;i<ncols;i++){int nw=cw*colW[i]/sum;if(nw<8)nw=8;colW[i]=nw;}
    }
    int y=cy;
    for(int ri=0;ri<nr;ri++){
        int rowH=0;bl_table_row(b,rows[ri],cx,y,cw,colW,ncols,&rowH);
        y+=rowH;
        if(y>26000)break;
    }
    return y-cy;
}

// ---- block / inline flow ----------------------------------------------------
static int bl_layout_flow(BNode *b,BStyle *s,int cx,int cy,int cw,int cbh){
    BlFloat fl[BL_MAX_FLOATS];int nfl=0;
    BlBlock bk;bk.cx=cx;bk.cw=cw;bk.cy=cy;bk.ch=cbh;bk.fl=fl;bk.nfl=0;
    int y=cy,pendingMb=0,hadBlock=0;
    BNode *c=b->first;
    while(c){
        if(c->kind==1 || bl_is_inline_level(c)){
            if(c->kind==0){BStyle *cs=c->st;if(!cs||cs->display==CSS_DISPLAY_NONE){c=c->next;continue;}
                if(cs->position==CSS_POSITION_ABSOLUTE||cs->position==CSS_POSITION_FIXED){c->sx=(short)cx;c->sy=(short)y;c=c->next;continue;}
                if(cs->float_!=CSS_FLOAT_NONE && cs->float_!=CSS_FLOAT_INHERIT){
                    // float appears in inline position: treat as block float
                    goto float_branch;
                }
            }else{
                // whitespace-only text at block level is ignored
                int allws=1;for(u32 i=0;i<c->dom->len;i++){char ch=c->dom->text[i];if(ch!=' '&&ch!='\t'&&ch!='\n'&&ch!='\r'&&ch!='\f'){allws=0;break;}}
                if(allws&&!hadBlock && pendingMb==0 && y==cy){c=c->next;continue;}
            }
            y+=pendingMb;pendingMb=0;
            bk.nfl=nfl;
            BlLine L;memset(&L,0,sizeof L);
            L.blk=&bk;L.y=y;L.align=s->textAlign;L.noWrap=(s->whiteSpace==CSS_WHITE_SPACE_NOWRAP||s->whiteSpace==CSS_WHITE_SPACE_PRE);
            L.lineFirstRun=bl_run_count;L.lineBoxN=0;L.lineH=0;L.has=0;L.pendingSpace=0;
            if(L.noWrap){L.left=cx;L.right=cx+cw;}else bl_float_bounds(&bk,y,&L.left,&L.right);
            L.x=L.left;
            while(c && (c->kind==1 || bl_is_inline_level(c))){
                if(c->kind==1){bl_inline_text(&L,c,s,0);c=c->next;continue;}
                BStyle *cs=c->st;if(!cs||cs->display==CSS_DISPLAY_NONE){c=c->next;continue;}
                if(cs->position==CSS_POSITION_ABSOLUTE||cs->position==CSS_POSITION_FIXED){c->sx=(short)L.x;c->sy=(short)L.y;c=c->next;continue;}
                if(cs->float_!=CSS_FLOAT_NONE && cs->float_!=CSS_FLOAT_INHERIT)break;
                const char *nh=(bl_tag(c->dom,"a")&&c->dom->href)?c->dom->href:0;
                if(bl_tag(c->dom,"br")){bl_line_newline(&L);c=c->next;continue;}
                if(cs->display==CSS_DISPLAY_INLINE)bl_inline_walk(&L,c,nh,0);
                else bl_inline_atomic(&L,c,nh,0);
                c=c->next;
            }
            bl_line_flush(&L);
            nfl=bk.nfl;
            y=L.y;
            if(y>bl_max_bottom)bl_max_bottom=y;
            continue;
        }
        BStyle *cs=c->st;
        if(!cs){c=c->next;continue;}
        if(cs->position==CSS_POSITION_ABSOLUTE||cs->position==CSS_POSITION_FIXED){c->sx=(short)cx;c->sy=(short)y;c=c->next;continue;}
    float_branch:
        if(cs->float_!=CSS_FLOAT_NONE && cs->float_!=CSS_FLOAT_INHERIT){
            y+=pendingMb;pendingMb=0;
            bk.nfl=nfl;
            int bl,br;bl_float_bounds(&bk,y,&bl,&br);
            int avail=br-bl;if(avail<24)avail=bk.cw;
            int ml,mr;int w=bl_calc_width(c,cs,bk.cw,avail,0,&ml,&mr);
            if(w>avail)w=avail;
            int mt=bl_len(&cs->mt,bk.cw),mb=bl_len(&cs->mb,bk.cw);
            int bx=cs->float_==CSS_FLOAT_LEFT?bl+ml:br-mr-w;
            if(bx<0)bx=0;
            int by=y+mt;
            int h=bl_layout_box(c,bx,by,w,bk.cw,cbh,-1);
            if(nfl<BL_MAX_FLOATS){
                BlFloat *f=&fl[nfl++];
                f->side=(cs->float_==CSS_FLOAT_LEFT)?0:1;
                f->x1=(short)bx;f->x2=(short)(bx+w);f->y1=(short)by;f->y2=(short)(by+h+mb);
            }
            if(by+h>bl_max_bottom)bl_max_bottom=by+h;
            c=c->next;continue;
        }
        int mt=bl_len(&cs->mt,bk.cw),mb=bl_len(&cs->mb,bk.cw);
        int gap=hadBlock?(mt>pendingMb?mt:pendingMb):mt;
        int by=y+gap;
        bk.nfl=nfl;
        int fbl,fbr;bl_float_bounds(&bk,by,&fbl,&fbr);
        int basex=fbl,avail=fbr-fbl;
        if(avail<24){basex=cx;avail=cw;}
        int ml,mr;int w=bl_calc_width(c,cs,cw,avail,1,&ml,&mr);
        int bx=basex+ml;
        int outer=w+ml+mr;
        if(cs->width.u && outer<avail){
            int aL=(cs->ml.u==0),aR=(cs->mr.u==0);
            if(aL&&aR)bx=basex+(avail-outer)/2+ml;
            else if(aL)bx=basex+avail-w-mr;
        }
        if(bx<0)bx=0;
        int h=bl_layout_box(c,bx,by,w,cw,cbh,-1);
        y=by+h;pendingMb=mb;hadBlock=1;
        if(y>bl_max_bottom)bl_max_bottom=y;
        if(y>27000)break;
        c=c->next;
    }
    y+=pendingMb;
    return y-cy;
}

// ---- core box layout --------------------------------------------------------
static int bl_layout_box(BNode *b,int bx,int by,int w,int cbw,int cbh,int forcedH){
    BStyle *s=b->st;if(!s)return 0;
    if(bx<0)bx=0;if(by<0)by=0;if(w<0)w=0;if(w>4000)w=4000;
    if(by>27000)return 0;
    int pl=bl_len(&s->padl,cbw),pr=bl_len(&s->padr,cbw),pt=bl_len(&s->padt,cbw),pb=bl_len(&s->padb,cbh>0?cbh:cbw);
    if(pl<0)pl=0;if(pr<0)pr=0;if(pt<0)pt=0;if(pb<0)pb=0;
    if(pl>400)pl=400;if(pr>400)pr=400;if(pt>400)pt=400;if(pb>400)pb=400;
    int bl=s->bl,br=s->br,bt=s->bt,bb=s->bb;
    int cw=w-pl-pr-bl-br;if(cw<0)cw=0;
    int cx=bx+bl+pl,cy=by+bt+pt;
    b->x=(short)bx;b->y=(short)by;b->w=(short)w;
    int contentH=0;
    if(bl_replaced_tag(b->dom)){
        int dw,dh;bl_replaced_defaults(b,s,&dw,&dh,s->fs);
        int ih=dh;
        if(s->height.u){ih=bl_len(&s->height,cbh>0?cbh:NS_VIEW_H);}
        if(forcedH>=0)ih=forcedH;
        int bh=bt+bb+pt+pb+ih;
        if(s->height.u&&s->boxSizing==CSS_BOX_SIZING_BORDER_BOX)bh=bl_len(&s->height,cbh>0?cbh:NS_VIEW_H);
        if(forcedH>=0)bh=forcedH;
        if(bh<1)bh=1;
        b->h=(short)bh;
        if(b->y+b->h>bl_max_bottom)bl_max_bottom=b->y+b->h;
        return b->h;
    }
    int disp=s->display;
    if(disp==CSS_DISPLAY_FLEX||disp==CSS_DISPLAY_INLINE_FLEX)
        contentH=bl_layout_flex(b,s,cx,cy,cw,cbh);
    else if(disp==CSS_DISPLAY_TABLE||disp==CSS_DISPLAY_INLINE_TABLE)
        contentH=bl_layout_table(b,s,cx,cy,cw,cbh);
    else
        contentH=bl_layout_flow(b,s,cx,cy,cw,cbh);
    if(contentH<0)contentH=0;
    int totalH;
    if(forcedH>=0)totalH=forcedH;
    else if(s->height.u){
        int hh=bl_len(&s->height,cbh>0?cbh:NS_VIEW_H);
        totalH=s->boxSizing==CSS_BOX_SIZING_BORDER_BOX?hh:hh+bt+bb+pt+pb;
        if(totalH<bt+bb+pt+pb)totalH=bt+bb+pt+pb;
    }else totalH=bt+bb+pt+pb+contentH;
    int minh=0,maxh=0;
    if(s->minH.u){minh=bl_len(&s->minH,cbh>0?cbh:NS_VIEW_H);if(s->boxSizing!=CSS_BOX_SIZING_BORDER_BOX)minh+=bt+bb+pt+pb;if(totalH<minh)totalH=minh;}
    if(s->maxH.u){maxh=bl_len(&s->maxH,cbh>0?cbh:NS_VIEW_H);if(s->boxSizing!=CSS_BOX_SIZING_BORDER_BOX)maxh+=bt+bb+pt+pb;if(maxh>=0&&totalH>maxh)totalH=maxh;}
    if(totalH<1)totalH=1;if(totalH>27000)totalH=27000;
    b->h=(short)totalH;
    if(s->position==CSS_POSITION_RELATIVE||s->position==CSS_POSITION_STICKY){
        int dx=0,dy=0;
        if(s->left.u)dx=bl_len(&s->left,cbw);else if(s->right.u)dx=-bl_len(&s->right,cbw);
        if(s->top.u)dy=bl_len(&s->top,cbh>0?cbh:NS_VIEW_H);else if(s->bottom.u)dy=-bl_len(&s->bottom,cbh>0?cbh:NS_VIEW_H);
        if(dx||dy)bl_shift_all(b,dx,dy);
    }
    if(b->y+b->h>bl_max_bottom)bl_max_bottom=b->y+b->h;
    return b->h;
}

// ---- positioned boxes -------------------------------------------------------
static void bl_layout_abs_all(void){
    for(int i=0;i<bl_abs_count;i++){
        BNode *n=bl_abs_node[i];BNode *owner=bl_abs_owner[i];
        if(!n||!n->st||n->st->display==CSS_DISPLAY_NONE)continue;
        BStyle *s=n->st;
        int cbx,cby,cbw,cbh;
        if(!owner||s->position==CSS_POSITION_FIXED){cbx=0;cby=0;cbw=NS_VIEW_W;cbh=NS_VIEW_H;}
        else{cbx=owner->x;cby=owner->y;cbw=owner->w>0?owner->w:NS_VIEW_W;cbh=owner->h>0?owner->h:NS_VIEW_H;}
        int ml=bl_len(&s->ml,cbw),mr=bl_len(&s->mr,cbw),mt=bl_len(&s->mt,cbw),mb=bl_len(&s->mb,cbw);
        int hasL=s->left.u!=0,hasR=s->right.u!=0,hasT=s->top.u!=0,hasB=s->bottom.u!=0;
        int L=bl_len(&s->left,cbw),R=bl_len(&s->right,cbw),T=bl_len(&s->top,cbh),B=bl_len(&s->bottom,cbh);
        int w;
        if(s->width.u)w=bl_calc_width(n,s,cbw,0,0,&ml,&mr);
        else if(hasL&&hasR){w=cbw-L-R-ml-mr;if(w<0)w=0;}
        else w=bl_calc_width(n,s,cbw,0,0,&ml,&mr);
        int x;
        if(hasL)x=cbx+L+ml;
        else if(hasR)x=cbx+cbw-R-w-mr;
        else x=n->sx+ml;
        if(x<0)x=0;if(x>4000)x=4000;
        int hdef=-1;
        if(s->height.u)hdef=bl_height_border(n,s,cbh);
        else if(hasT&&hasB){hdef=cbh-T-B-mt-mb;if(hdef<0)hdef=0;}
        int y=hasT?cby+T+mt:0;
        int h=bl_layout_box(n,x,y,w,cbw,cbh,hdef);
        if(!hasT&&hasB){
            int ny=cby+cbh-B-h-mb;if(ny<0)ny=0;
            bl_shift_all(n,0,ny-y);
        }else if(!hasT&&!hasB){
            int ny=n->sy+mt;if(ny<0)ny=0;
            if(ny!=y)bl_shift_all(n,0,ny-y);
        }
        if(n->y+n->h>bl_max_bottom)bl_max_bottom=n->y+n->h;
    }
}

// ---- paint pass -------------------------------------------------------------
static void bl_paint(WdPage *p,BNode *b,int depth,const char **lastHref,int *lastOff){
    if(!b||depth>90)return;
    if(b->kind==1){
        for(int i=b->rf;i<b->rf+b->rc && i<bl_run_count;i++){
            BlRun *r=&bl_runs[i];
            if(r->flags&2)continue;
            int hoff=0;
            if(r->href){
                if(*lastHref==r->href && *lastOff)hoff=*lastOff;
                else{hoff=wd_str(p,r->href);*lastHref=r->href;*lastOff=hoff;}
            }
            int hasLine=0;
            wd_emit(p,r->x,r->y,r->s,r->n,r->color,r->size,hoff,(r->flags&1),&hasLine);
        }
        return;
    }
    BStyle *s=b->st;if(!s||s->display==CSS_DISPLAY_NONE)return;
    int vis=s->visibility!=CSS_VISIBILITY_HIDDEN;
    int isRepl=bl_replaced_tag(b->dom);
    int isHr=bl_tag(b->dom,"hr");
    if(vis && b->w>0 && b->h>0){
        if(isRepl){
            int isField=bl_tag(b->dom,"input")||bl_tag(b->dom,"textarea");
            if(bl_tag(b->dom,"svg") && bl_has_class(b->dom,"b_logo")){
                // Bing wordmark: four-colour square mark + "Bing".
                int tw=wd_measure("Bing",2);
                int totw=24+6+tw;
                int sx=b->x+(b->w-totw)/2;if(sx<b->x+2)sx=b->x+2;
                int sy=b->y+(b->h-24)/2;if(sy<b->y)sy=b->y;
                wd_add_rect(p,sx,sy+1,10,10,0,0xF26522);
                wd_add_rect(p,sx+12,sy+1,10,10,0,0x8DC63F);
                wd_add_rect(p,sx,sy+13,10,10,0,0x00AEEF);
                wd_add_rect(p,sx+12,sy+13,10,10,0,0xFFC20E);
                wd_add_text(p,sx+28,sy,"Bing",0x5F6368,2);
            }else{
            u32 bg=s->bg!=0xffffffffu?s->bg:(isField?0xFFFFFF:0xE9EDF2);
            int hasB=s->bt>0||s->br>0||s->bb>0||s->bl>0;
            u32 bc=s->borderColor;
            if(!hasB)bc=0xC7CDD6;
            int isPill=bl_has_class(b->dom,"b_searchbox")||bl_has_class(b->dom,"sb_form_q");
            if(isPill){
                // Rounded pill input drawn as its own outline so it stays
                // intact regardless of the parent form's background.
                int rr=b->h/2-1;if(rr>20)rr=20;
                wd_add_rect(p,b->x,b->y,b->w,b->h,rr,0xD5DAE0);
                wd_add_rect(p,b->x+1,b->y+1,b->w-2,b->h-2,rr-1,0xFFFFFF);
            }else{
                wd_add_rect(p,b->x,b->y,b->w,b->h,0,bg);
                if(s->bt>0||!hasB)wd_add_rect(p,b->x,b->y,b->w,(s->bt>0?s->bt:1),0,bc);
                if(s->bb>0||!hasB)wd_add_rect(p,b->x,b->y+b->h-(s->bb>0?s->bb:1),b->w,(s->bb>0?s->bb:1),0,bc);
                if(s->bl>0||!hasB)wd_add_rect(p,b->x,b->y,(s->bl>0?s->bl:1),b->h,0,bc);
                if(s->br>0||!hasB)wd_add_rect(p,b->x+b->w-(s->br>0?s->br:1),b->y,(s->br>0?s->br:1),b->h,0,bc);
            }
            if(isField){
                // Render the control's value (or placeholder) inside its box:
                // search fields and submit buttons would otherwise be blank.
                const char *v=ns_attr_value(b->dom,"value");
                const char *ph=ns_attr_value(b->dom,"placeholder");
                const char *ty=ns_attr_value(b->dom,"type");
                int isBtn=bl_tag(b->dom,"input")&&ty&&(bl_str_eq(ty,"submit")||bl_str_eq(ty,"button")||bl_str_eq(ty,"reset"));
                if(v&&v[0]){
                    int size=s->size;int th=size>=2?22:(size==1?16:14);
                    if(isBtn){
                        int tw=wd_measure(v,size);
                        if(tw<=b->w-4){int tx=b->x+(b->w-tw)/2;if(tx<b->x+2)tx=b->x+2;
                            int tyy=b->y+(b->h-th)/2;if(tyy<b->y+1)tyy=b->y+1;
                            wd_add_text(p,tx,tyy,v,s->size?s->color:0x1F1F1F,size);}
                    }else{
                        int tx=b->x+(isPill?18:6);
                        int tyy=b->y+(b->h-th)/2;if(tyy<b->y+1)tyy=b->y+1;
                        wd_add_text(p,tx,tyy,v,s->size?s->color:INK,size);
                    }
                }else if(ph&&ph[0]){
                    int size=s->size;int th=size>=2?22:(size==1?16:14);
                    int tyy=b->y+(b->h-th)/2;if(tyy<b->y+1)tyy=b->y+1;
                    wd_add_text(p,b->x+(isPill?18:6),tyy,ph,0x767676,size);
                }
            }
            }
        }else{
            if(isHr){
                wd_add_rect(p,b->x,b->y,b->w,b->h,0,s->bg!=0xffffffffu?s->bg:0xD0D4DA);
            }else if(s->bg!=0xffffffffu){
                int rad=(bl_has_class(b->dom,"b_algo")||bl_has_class(b->dom,"b_ans"))?10:(bl_has_class(b->dom,"b_searchboxForm")?22:0);
                int rbt=s->bt>0?s->bt:0,rbb=s->bb>0?s->bb:0,rbl=s->bl>0?s->bl:0,rbr=s->br>0?s->br:0;
                if(rad>0 && (rbt||rbb||rbl||rbr)){
                    // Rounded card: border-coloured outer rounded rect, background inset inside.
                    int bw=rbt>rbb?rbt:rbb;if(rbl>bw)bw=rbl;if(rbr>bw)bw=rbr;if(bw<1)bw=1;if(bw>3)bw=3;
                    wd_add_rect(p,b->x,b->y,b->w,b->h,rad,s->borderColor);
                    wd_add_rect(p,b->x+bw,b->y+bw,b->w-2*bw,b->h-2*bw,rad>bw?rad-bw:0,s->bg);
                }else if(rad>0){
                    wd_add_rect(p,b->x,b->y,b->w,b->h,rad,s->bg);
                }else{
                    wd_add_rect(p,b->x,b->y,b->w,b->h,0,s->bg);
                }
            }
            if(!(bl_has_class(b->dom,"b_algo")||bl_has_class(b->dom,"b_ans")||bl_has_class(b->dom,"b_searchboxForm"))){
                if(s->bt>0)wd_add_rect(p,b->x,b->y,b->w,s->bt,0,s->borderColor);
                if(s->bb>0)wd_add_rect(p,b->x,b->y+b->h-s->bb,b->w,s->bb,0,s->borderColor);
                if(s->bl>0)wd_add_rect(p,b->x,b->y,s->bl,b->h,0,s->borderColor);
                if(s->br>0)wd_add_rect(p,b->x+b->w-s->br,b->y,s->br,b->h,0,s->borderColor);
            }
        }
        if(bl_has_class(b->dom,"logo_cont")){
            // Bing homepage wordmark: four-colour square mark + "Bing".
            int tw=wd_measure("Bing",2);
            int totw=24+6+tw;
            int sx=b->x+(b->w-totw)/2;if(sx<b->x+2)sx=b->x+2;
            int sy=b->y+(b->h-24)/2;if(sy<b->y)sy=b->y;
            wd_add_rect(p,sx,sy+1,10,10,0,0xF26522);
            wd_add_rect(p,sx+12,sy+1,10,10,0,0x8DC63F);
            wd_add_rect(p,sx,sy+13,10,10,0,0x00AEEF);
            wd_add_rect(p,sx+12,sy+13,10,10,0,0xFFC20E);
            wd_add_text(p,sx+28,sy,"Bing",0x5F6368,2);
        }
        if(bl_tag(b->dom,"a")&&b->dom->href)wd_add_link_rect(p,b->x,b->y,b->w,b->h,b->dom->href);
    }
    const char *plh=0;int plo=0;
    for(BNode *c=b->first;c;c=c->next)bl_paint(p,c,depth+1,&plh,&plo);
}

#include "qjs_dom.h"

// ---- entry point ------------------------------------------------------------
extern size_t ns_heap_used(void);extern size_t ns_malloc_live,ns_malloc_total,ns_malloc_max;
static unsigned ns_dbg_h_parse,ns_dbg_h_sheet;
static int wd_render_blink(WdPage *p,const char *html,const char *css,unsigned csslen){
    if(!html)return 0;
    p->title[0]=0;
    ns_aux_free();
    ns_js_warn[0]=0;
    ns_arena_used=0;memset(&ns_parse,0,sizeof ns_parse);
    memset(&ns_discard,0,sizeof ns_discard);ns_discard.refs=255;
    ns_parse.doc=ns_new_node(NS_DOC);
    ns_html=ns_body=0;
    hubbub_parser *parser=0;
    if(hubbub_parser_create("UTF-8",true,ns_hubbub_alloc,0,&parser)==HUBBUB_OK&&parser){
        ns_tree.ctx=0;hubbub_parser_optparams op;memset(&op,0,sizeof op);
        op.tree_handler=&ns_tree;hubbub_parser_setopt(parser,HUBBUB_PARSER_TREE_HANDLER,&op);
        memset(&op,0,sizeof op);op.document_node=ns_parse.doc;hubbub_parser_setopt(parser,HUBBUB_PARSER_DOCUMENT_NODE,&op);
        memset(&op,0,sizeof op);op.enable_scripting=false;hubbub_parser_setopt(parser,HUBBUB_PARSER_ENABLE_SCRIPTING,&op);
        memset(&op,0,sizeof op);op.enable_styling=true;hubbub_parser_setopt(parser,HUBBUB_PARSER_ENABLE_STYLING,&op);
        size_t hl=strlen(html),off=0;
        while(off<hl){size_t cn=hl-off;if(cn>16384)cn=16384;if(hubbub_parser_parse_chunk(parser,(const uint8_t*)html+off,cn)!=HUBBUB_OK)break;off+=cn;}
        if(off>=hl)hubbub_parser_completed(parser);
        hubbub_parser_destroy(parser);
    }
    ns_dbg_h_parse=(unsigned)ns_heap_used();
    if(ns_script_n>0&&!ns_skip_scripts)qjs_run_scripts();
    ns_dom_index();
    ns_html=ns_find_tag(ns_parse.doc,"html",0);
    ns_body=ns_find_tag(ns_parse.doc,"body",0);
    NNode *title=ns_find_tag(ns_parse.doc,"title",0);
    if(title){char tb[64];int tl=0;memset(tb,0,sizeof tb);ns_title_collect(title,tb,64,&tl);if(tl){int n=0;for(;n<tl&&n<63;n++)p->title[n]=tb[n];p->title[n]=0;}}
    if(!p->title[0] && ns_parse.title_set){
        int n=0;for(;ns_parse.title[n] && n<63;n++)p->title[n]=ns_parse.title[n];p->title[n]=0;
    }
    ns_handler_ptr=&ns_sel_handler;
    memset(&ns_media,0,sizeof ns_media);ns_media.type=CSS_MEDIA_SCREEN;
    ns_media.width=css_int_to_fixed(NS_VIEW_W);ns_media.height=css_int_to_fixed(NS_VIEW_H);
    ns_media.aspect_ratio=css_divide_fixed(ns_media.width,ns_media.height);
    ns_media.color=css_int_to_fixed(24);ns_media.orientation=CSS_MEDIA_ORIENTATION_LANDSCAPE;
    ns_media.resolution.value=css_int_to_fixed(96);ns_media.resolution.unit=CSS_UNIT_PX;
    ns_media.scan=CSS_MEDIA_SCAN_PROGRESSIVE;ns_media.pointer=CSS_MEDIA_POINTER_FINE;ns_media.any_pointer=CSS_MEDIA_POINTER_FINE;
    ns_media.hover=CSS_MEDIA_HOVER_HOVER;ns_media.any_hover=CSS_MEDIA_HOVER_HOVER;ns_media.scripting=CSS_MEDIA_SCRIPTING_NONE;
    ns_media.update=CSS_MEDIA_UPDATE_FREQUENCY_NONE;
    lwc_string *prefers_light=0;
    if(lwc_intern_string("light",5,&prefers_light)==lwc_error_ok)ns_media.prefers_color_scheme=prefers_light;
    memset(&ns_uctx,0,sizeof ns_uctx);
    ns_uctx.viewport_width=ns_media.width;ns_uctx.viewport_height=ns_media.height;
    ns_uctx.font_size_default=css_int_to_fixed(16);ns_uctx.font_size_minimum=css_int_to_fixed(8);
    ns_uctx.device_dpi=css_int_to_fixed(96);
    ns_ctx=0;ns_default_sheet=0;ns_default_style=0;ns_author_sheets[0]=ns_author_sheets[1]=0;
    if(css_select_ctx_create(&ns_ctx)!=CSS_OK)ns_ctx=0;
    if(ns_ctx){
        ns_default_sheet=ns_make_sheet(ns_ua_css,strlen(ns_ua_css),CSS_ORIGIN_UA,1);
        if(css&&csslen)ns_author_sheets[0]=ns_make_sheet(css,csslen,CSS_ORIGIN_AUTHOR,1);
        if(ns_parse.style_len)ns_author_sheets[1]=ns_make_sheet(ns_parse.style_css,(size_t)ns_parse.style_len,CSS_ORIGIN_AUTHOR,1);
        css_select_default_style(ns_ctx,&ns_sel_handler,0,&ns_default_style);
    }
    ns_dbg_h_sheet=(unsigned)ns_heap_used();
    p->count=0;p->poolUsed=1;p->pool[0]=0;p->contentH=0;
    bl_box_count=0;bl_run_count=0;bl_abs_count=0;bl_max_bottom=0;bl_root=0;
    bl_runs=(BlRun*)ar_alloc(sizeof(BlRun)*BL_MAX_RUNS);
    if(!bl_runs)bl_run_count=BL_MAX_RUNS;
    if(ns_ctx&&ns_html){
        bl_root=bl_build_node(ns_html,0,0,0,0,0);
        if(!bl_root&&ns_body)bl_root=bl_build_node(ns_body,0,0,0,0,0);
        if(bl_root){
            BStyle *rs=bl_root->st;
            p->bgColor=(rs&&rs->bg!=0xffffffffu)?rs->bg:0xffffff;
            if(ns_body){NNode *bn=ns_body;for(BNode *c=bl_root->first;c;c=c->next)if(c->dom==bn&&c->st&&c->st->bg!=0xffffffffu)p->bgColor=c->st->bg;}
            bl_layout_box(bl_root,0,0,NS_VIEW_W,NS_VIEW_W,NS_VIEW_H,-1);
            bl_layout_abs_all();
            const char *lh=0;int lo=0;
            bl_paint(p,bl_root,0,&lh,&lo);
        }
    }
    p->contentH=bl_max_bottom+20;
    if(p->contentH<NS_VIEW_H)p->contentH=NS_VIEW_H;
    {
        int wy=0,base=p->count;
        if(ns_css_warn[0]){
            wd_add_rect(p,0,wy,NS_VIEW_W,20,0,0xFFF1B8);
            wd_add_text(p,8,wy+3,ns_css_warn,0x8A4B00,1);
            wy+=20;
        }
        if(ns_js_warn[0]){
            wd_add_rect(p,0,wy,NS_VIEW_W,20,0,0xFDE2E2);
            wd_add_text(p,8,wy+3,ns_js_warn,0x9B1C1C,1);
            wy+=20;
        }
        if(wy){
            for(int i=0;i<base;i++)p->item[i].y=(short)(p->item[i].y+wy);
            p->contentH+=wy;
        }
    }
    if(p->count==0){
        wd_add_text(p,40,24,"页面没有可显示的可见内容。",0x8a94a6,1);
        p->contentH=NS_VIEW_H;
    }
    if(ns_ctx){if(ns_default_style){css_computed_style_destroy(ns_default_style);ns_default_style=0;}css_select_ctx_destroy(ns_ctx);ns_ctx=0;}
    if(ns_default_sheet){css_stylesheet_destroy(ns_default_sheet);ns_default_sheet=0;}
    for(int i=0;i<2;i++)if(ns_author_sheets[i]){css_stylesheet_destroy(ns_author_sheets[i]);ns_author_sheets[i]=0;}
    ns_drop_node_data(ns_parse.doc);ns_unref_tree(ns_parse.doc);
    if(prefers_light)lwc_string_unref(prefers_light);
    ns_aux_free();
    ns_arena_used=0;
    return 1;
}
#endif