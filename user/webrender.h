// StatkyOS WebDeck - generic HTML/CSS engine built on NetSurf libcss + hubbub.
// hubbub builds a compact arena DOM, libcss performs selector matching and the
// full cascade/inheritance, and this file turns computed styles into the WdPage
// display list (block/inline flow, colours, borders, wrapping, links).
#pragma once
#include <hubbub/parser.h>
#include <libcss/libcss.h>
#include <libwapcaplet/libwapcaplet.h>

#ifndef NS_ARENA_SIZE
#define NS_ARENA_SIZE (432u * 1024u)
#endif
#ifndef NS_MAX_NODES
#define NS_MAX_NODES 4000
#endif
#ifndef NS_CSS_INLINE
#define NS_CSS_INLINE 87040u
#endif
// Logical WebDeck viewport; updated when the Browser window is resized so CSS
// layout, media queries, vw/vh and flex/grid reflow at native resolution.
static int ns_view_w=840;
static int ns_view_h=476;
#define NS_VIEW_W ns_view_w
#define NS_VIEW_H ns_view_h

enum { NS_DOC=0, NS_ELEM=1, NS_TEXT=2, NS_OTHER=3 };

typedef struct NNode NNode;
struct NNode {
    NNode *parent,*first,*last,*next,*prev;
    void *lcdata;
    lwc_string *name,*id,**classes;
    char *href,*style,*text;
    char *value,*placeholder,*itype; // form-control attributes kept for rendering
    u32 len;
    u16 nclass;
    u8 type,skip,refs,pad;
    short attr_w,attr_h;
};

typedef struct {
    NNode *doc;
    int nodes;
    char *style_css;
    size_t style_len,style_cap;
    char title[64];
    int title_set;
} NsParse;

typedef struct { char *code; size_t len,cap; } NsScript;
#define NS_MAX_SCRIPTS 32
static NsScript ns_scripts[NS_MAX_SCRIPTS];
static int ns_script_n,ns_cur_script;
static char ns_css_warn[96];
static int ns_skip_scripts;
static int ns_skip_inline_css;
static void wd_set_css_warning(const char *s){ if(!s)s=""; int i=0;for(;s[i]&&i<95;i++)ns_css_warn[i]=s[i];ns_css_warn[i]=0; }

static unsigned char ns_arena[NS_ARENA_SIZE] __attribute__((aligned(16)));
static unsigned ns_arena_used;
static NsParse ns_parse;
static void ns_aux_free(void){
    if(ns_parse.style_css){free(ns_parse.style_css);ns_parse.style_css=0;}
    ns_parse.style_len=ns_parse.style_cap=0;
    for(int i=0;i<ns_script_n;i++){if(ns_scripts[i].code)free(ns_scripts[i].code);ns_scripts[i].code=0;ns_scripts[i].len=ns_scripts[i].cap=0;}
    ns_script_n=0;ns_cur_script=-1;
}
static int ns_style_append(const char *p,size_t n){
    if(!p||!n)return 1;
    if(ns_parse.style_len+n+1>ns_parse.style_cap){
        size_t nc=ns_parse.style_cap?ns_parse.style_cap:4096;
        while(nc<ns_parse.style_len+n+1)nc*=2;
        char *np=(char*)realloc(ns_parse.style_css,nc);
        if(!np){wd_set_css_warning("样式表过大，超出可用内存，部分 CSS 未加载");return 0;}
        ns_parse.style_css=np;ns_parse.style_cap=nc;
    }
    memcpy(ns_parse.style_css+ns_parse.style_len,p,n);
    ns_parse.style_len+=n;ns_parse.style_css[ns_parse.style_len]=0;
    return 1;
}
static void ns_script_append(const char *p,size_t n){
    if(!p||!n||ns_cur_script<0||ns_cur_script>=ns_script_n)return;
    NsScript *s=&ns_scripts[ns_cur_script];
    if(s->len+n+1>s->cap){
        size_t nc=s->cap?s->cap:4096;
        while(nc<s->len+n+1)nc*=2;
        char *np=(char*)realloc(s->code,nc);
        if(!np)return;
        s->code=np;s->cap=nc;
    }
    memcpy(s->code+s->len,p,n);s->len+=n;s->code[s->len]=0;
}
static NNode ns_discard;
static NNode *ns_html,*ns_body;
static lwc_string *ns_lang_null;

// libcss objects keep lifecycle simple: one render at a time, no threads.
static css_select_ctx *ns_ctx;
static css_select_handler *ns_handler_ptr;
static css_stylesheet *ns_default_sheet;
static css_stylesheet *ns_author_sheets[2];
static css_computed_style *ns_default_style;
static css_media ns_media;
static css_unit_ctx ns_uctx;

static void *ar_alloc(size_t n){
    n=(n+15u)&~(size_t)15u;
    if(ns_arena_used+n>NS_ARENA_SIZE)return 0;
    void *p=ns_arena+ns_arena_used;
    ns_arena_used+=(unsigned)n;
    return p;
}
static char *ar_copy(const void *p,size_t n){
    char *d=(char*)ar_alloc(n+1);
    if(!d)return 0;
    if(n)memcpy(d,p,n);
    d[n]=0;
    return d;
}
static int ns_streq(const char *a,const char *b){
    if(!a||!b)return 0;
    while(*a&&*b){if(*a!=*b)return 0;a++;b++;}
    return !*a&&!*b;
}
static int ns_tag_is(const NNode *n,const char *tag){
    if(!n||n->type!=NS_ELEM||!n->name)return 0;
    const char *s=(const char*)lwc_string_data(n->name);
    size_t l=lwc_string_length(n->name),tl=strlen(tag);
    if(l!=tl)return 0;
    for(size_t i=0;i<l;i++){
        int c=(unsigned char)s[i];if(c>='A'&&c<='Z')c+=32;
        if(c!=tag[i])return 0;
    }
    return 1;
}
static NNode *ns_new_node(u8 type){
    if(ns_parse.nodes>=NS_MAX_NODES)return &ns_discard;
    NNode *n=(NNode*)ar_alloc(sizeof(NNode));
    if(!n)return &ns_discard;
    memset(n,0,sizeof *n);
    n->type=type;n->refs=1;ns_parse.nodes++;
    return n;
}

// ---- hubbub tree builder -------------------------------------------------
static void ns_attr_set(NNode *n,const char *name,size_t nl,const char *val,size_t vl){
    // Lowercase attribute name.
    char nm[24];
    if(nl>=sizeof nm)return;
    for(size_t i=0;i<nl;i++){char c=name[i];if(c>='A'&&c<='Z')c+=32;nm[i]=c;}
    nm[nl]=0;
    if(ns_streq(nm,"href")){
        n->href=ar_copy(val,vl);
    }else if(ns_streq(nm,"value")){
        n->value=ar_copy(val,vl<96?vl:96);
    }else if(ns_streq(nm,"placeholder")){
        n->placeholder=ar_copy(val,vl<72?vl:72);
    }else if(ns_streq(nm,"type")){
        char tb[20];size_t tl=vl<19?vl:19;
        for(size_t i=0;i<tl;i++){char c=val[i];if(c>='A'&&c<='Z')c+=32;tb[i]=c;}
        tb[tl]=0;n->itype=ar_copy(tb,tl);
    }else if(ns_streq(nm,"style")){
        n->style=ar_copy(val,vl);
    }else if(ns_streq(nm,"id")){
        lwc_string *s=0;
        if(lwc_intern_string(val,vl,&s)==lwc_error_ok)n->id=s;
    }else if(ns_streq(nm,"width")||ns_streq(nm,"height")){
        int v=0,ok=0;
        for(size_t i=0;i<vl&&i<8;i++){
            if(val[i]>='0'&&val[i]<='9'){v=v*10+(val[i]-'0');ok=1;}
            else if(val[i]=='p'||val[i]=='P'){break;}
            else if(!ok)continue;else break;
        }
        if(ok&&v>0&&v<4096){if(nm[0]=='w')n->attr_w=(short)v;else n->attr_h=(short)v;}
    }else if(ns_streq(nm,"class")){
        size_t cnt=0;size_t i=0;
        while(i<vl){
            while(i<vl && (val[i]==' '||val[i]=='\t'||val[i]=='\n'||val[i]=='\r'))i++;
            if(i>=vl)break;
            while(i<vl && !(val[i]==' '||val[i]=='\t'||val[i]=='\n'||val[i]=='\r'))i++;
            cnt++;
        }
        if(cnt>32)cnt=32;
        if(cnt){
            lwc_string **arr=(lwc_string**)ar_alloc(cnt*sizeof(lwc_string*));
            if(arr){
                memset(arr,0,cnt*sizeof(lwc_string*));
                size_t k=0;i=0;
                while(i<vl && k<cnt){
                    while(i<vl && (val[i]==' '||val[i]=='\t'||val[i]=='\n'||val[i]=='\r'))i++;
                    size_t st=i;
                    while(i<vl && !(val[i]==' '||val[i]=='\t'||val[i]=='\n'||val[i]=='\r'))i++;
                    if(i>st){lwc_string *s=0;if(lwc_intern_string(val+st,i-st,&s)==lwc_error_ok)arr[k++]=s;}
                }
                n->classes=arr;n->nclass=(u16)k;
            }
        }
    }
}
static hubbub_error ns_add_attributes(void *ctx,NNode *n,const hubbub_attribute *a,uint32_t nattrs){
    (void)ctx;
    if(!n||n==&ns_discard||n->type!=NS_ELEM)return HUBBUB_OK;
    for(uint32_t i=0;i<nattrs;i++){
        if(a[i].name.ptr&&a[i].value.ptr)
            ns_attr_set(n,(const char*)a[i].name.ptr,a[i].name.len,(const char*)a[i].value.ptr,a[i].value.len);
    }
    return HUBBUB_OK;
}
static hubbub_error h_create_comment(void *ctx,const hubbub_string *data,void **result){
    (void)ctx;(void)data;
    NNode *n=ns_new_node(NS_OTHER);if(result)*result=n;return HUBBUB_OK;
}
static hubbub_error h_create_doctype(void *ctx,const hubbub_doctype *dt,void **result){
    (void)ctx;(void)dt;
    NNode *n=ns_new_node(NS_OTHER);if(result)*result=n;return HUBBUB_OK;
}
static hubbub_error h_create_element(void *ctx,const hubbub_tag *tag,void **result){
    (void)ctx;
    NNode *n=ns_new_node(NS_ELEM);
    if(result)*result=n;
    if(n==&ns_discard)return HUBBUB_OK;
    // HTML tag names are ASCII lowercase from the tokeniser.
    if(tag->name.ptr&&tag->name.len){
        char tmp[40];size_t l=tag->name.len<39?tag->name.len:39;
        for(size_t i=0;i<l;i++){char c=(char)tag->name.ptr[i];if(c>='A'&&c<='Z')c+=32;tmp[i]=c;}
        lwc_intern_string(tmp,l,&n->name);
        if(tag->n_attributes&&tag->attributes)ns_add_attributes(0,n,tag->attributes,tag->n_attributes);
        if(ns_tag_is(n,"script")||ns_tag_is(n,"noscript")||ns_tag_is(n,"template")||ns_tag_is(n,"svg"))n->skip=1;
        if(ns_tag_is(n,"script")){
            if(ns_script_n<NS_MAX_SCRIPTS){ns_cur_script=ns_script_n++;ns_scripts[ns_cur_script].len=0;}
            else ns_cur_script=-1;
        }
    }
    return HUBBUB_OK;
}
static hubbub_error h_create_text(void *ctx,const hubbub_string *data,void **result){
    (void)ctx;
    NNode *n=ns_new_node(NS_TEXT);
    if(result)*result=n;
    if(n==&ns_discard)return HUBBUB_OK;
    size_t l=data->len;
    // Keep text nodes bounded; huge inline script/style data is not needed.
    if(l>NS_CSS_INLINE)l=NS_CSS_INLINE;
    n->text=ar_copy(data->ptr,l);
    n->len=n->text?(u32)l:0;
    return HUBBUB_OK;
}
static hubbub_error h_ref_node(void *ctx,void *node){(void)ctx;(void)node;return HUBBUB_OK;}
static hubbub_error h_unref_node(void *ctx,void *node){(void)ctx;(void)node;return HUBBUB_OK;}
static void ns_unlink(NNode *parent,NNode *child);
static int ns_is_ancestor(NNode *a,NNode *b){
    if(!a||!b)return 0;
    int guard=0;
    while(b&&++guard<256){
        if(b==a)return 1;
        b=b->parent;
    }
    return 0;
}
static void ns_link_before(NNode *parent,NNode *child,NNode *ref){
    child->parent=parent;
    child->prev=ref?ref->prev:parent->last;
    child->next=ref;
    if(child->prev)child->prev->next=child;else parent->first=child;
    if(ref)ref->prev=child;else parent->last=child;
}
static hubbub_error h_append_child(void *ctx,void *pv,void *cv,void **result){
    NNode *child=(NNode*)cv;
    (void)ctx;
    NNode *parent=(NNode*)pv;
    if(result)*result=child;
    if(!parent||parent==&ns_discard||child==&ns_discard||child==parent||ns_is_ancestor(child,parent))return HUBBUB_OK;
    if(parent->skip||ns_tag_is(parent,"style")||ns_tag_is(parent,"script")||ns_tag_is(parent,"noscript")||ns_tag_is(parent,"template")){
        if(ns_tag_is(parent,"style")&&child->type==NS_TEXT&&child->text){
            if(!ns_skip_inline_css)ns_style_append(child->text,child->len);
            size_t ta=((size_t)child->len+1+15u)&~(size_t)15u;
            if((char*)child->text+ta==(char*)ns_arena+ns_arena_used){
                ns_arena_used-=(unsigned)ta;child->text=0;child->len=0;
            }
        }else if(ns_tag_is(parent,"script")&&child->type==NS_TEXT&&child->text){
            ns_script_append(child->text,child->len);
            size_t ta=((size_t)child->len+1+15u)&~(size_t)15u;
            if((char*)child->text+ta==(char*)ns_arena+ns_arena_used){
                ns_arena_used-=(unsigned)ta;child->text=0;child->len=0;
            }
        }
        child->skip=1;
        return HUBBUB_OK;
    }
    if(parent->type==NS_TEXT)return HUBBUB_OK;
    if(child->parent)ns_unlink(child->parent,child);
    ns_link_before(parent,child,0);
    return HUBBUB_OK;
}
static hubbub_error h_insert_before(void *ctx,void *pv,void *cv,void *rv,void **result){
    NNode *child=(NNode*)cv;NNode *ref=(NNode*)rv;
    (void)ctx;
    NNode *parent=(NNode*)pv;
    if(result)*result=child;
    if(!parent||parent==&ns_discard||child==&ns_discard||parent->skip||child==parent||child==ref||ns_is_ancestor(child,parent)){if(child)child->skip=1;return HUBBUB_OK;}
    if(ref&&(ref==&ns_discard||ref->parent!=parent))ref=0;
    if(child->parent)ns_unlink(child->parent,child);
    ns_link_before(parent,child,ref);
    return HUBBUB_OK;
}
static void ns_unlink(NNode *parent,NNode *child){
    if(child->prev)child->prev->next=child->next;else parent->first=child->next;
    if(child->next)child->next->prev=child->prev;else parent->last=child->prev;
    child->parent=0;child->prev=child->next=0;
}
static hubbub_error h_remove_child(void *ctx,void *pv,void *cv,void **result){
    NNode *child=(NNode*)cv;
    (void)ctx;
    NNode *parent=(NNode*)pv;
    if(result)*result=child;
    if(parent&&child&&child->parent==parent)ns_unlink(parent,child);
    return HUBBUB_OK;
}
static hubbub_error h_clone_node(void *ctx,void *sv,bool deep,void **result){
    NNode *src=(NNode*)sv;
    (void)ctx;
    if(!src||src==&ns_discard){if(result)*result=&ns_discard;return HUBBUB_OK;}
    NNode *n=ns_new_node(src->type);
    if(result)*result=n;
    if(n==&ns_discard)return HUBBUB_OK;
    if(src->name)n->name=lwc_string_ref(src->name);
    if(src->id)n->id=lwc_string_ref(src->id);
    if(src->classes&&src->nclass){
        lwc_string **arr=(lwc_string**)ar_alloc(src->nclass*sizeof(lwc_string*));
        if(arr){for(u32 i=0;i<src->nclass;i++)arr[i]=src->classes[i]?lwc_string_ref(src->classes[i]):0;n->classes=arr;n->nclass=src->nclass;}
    }
    n->href=src->href;n->style=src->style;
    if(src->text&&src->len){n->text=ar_copy(src->text,src->len);n->len=n->text?src->len:0;}
    n->skip=src->skip;
    if(deep)for(NNode *c=src->first;c;c=c->next){void *r=0;h_clone_node(0,c,true,&r);h_append_child(0,n,(NNode*)r,&r);}
    return HUBBUB_OK;
}
static hubbub_error h_reparent_children(void *ctx,void *nv,void *npv){
    NNode *node=(NNode*)nv;NNode *newparent=(NNode*)npv;
    (void)ctx;
    if(!node||!newparent||node==newparent||node==&ns_discard||newparent==&ns_discard||newparent->skip||ns_is_ancestor(newparent,node))return HUBBUB_OK;
    int guard=0;
    while(node->first&&++guard<NS_MAX_NODES){NNode *c=node->first;ns_unlink(node,c);if(!ns_is_ancestor(c,newparent))ns_link_before(newparent,c,0);}
    return HUBBUB_OK;
}
static hubbub_error h_get_parent(void *ctx,void *nv,bool element_only,void **result){
    NNode *node=(NNode*)nv;
    (void)ctx;
    NNode *p=node?node->parent:0;
    if(element_only)while(p&&p->type!=NS_ELEM)p=p->parent;
    if(result)*result=p;
    return HUBBUB_OK;
}
static hubbub_error h_has_children(void *ctx,void *nv,bool *result){
    NNode *node=(NNode*)nv;
    (void)ctx;if(result)*result=node&&node->first;return HUBBUB_OK;
}
static hubbub_error h_form_associate(void *ctx,void *form,void *node){(void)ctx;(void)form;(void)node;return HUBBUB_OK;}
static hubbub_error h_add_attributes(void *ctx,void *node,const hubbub_attribute *a,uint32_t n){
    return ns_add_attributes(ctx,(NNode*)node,a,n);
}
static hubbub_error h_set_quirks_mode(void *ctx,hubbub_quirks_mode m){(void)ctx;(void)m;return HUBBUB_OK;}
static hubbub_error h_encoding_change(void *ctx,const char *enc){(void)ctx;(void)enc;return HUBBUB_OK;}
static hubbub_error h_complete_script(void *ctx,void *s){(void)ctx;(void)s;return HUBBUB_OK;}
static hubbub_error h_complete_style(void *ctx,void *s){(void)ctx;(void)s;return HUBBUB_OK;}

static hubbub_tree_handler ns_tree={
    h_create_comment,h_create_doctype,h_create_element,h_create_text,
    h_ref_node,h_unref_node,h_append_child,h_insert_before,h_remove_child,
    h_clone_node,h_reparent_children,h_get_parent,h_has_children,h_form_associate,
    h_add_attributes,h_set_quirks_mode,h_encoding_change,h_complete_script,h_complete_style,0
};
static void *ns_hubbub_alloc(void *ptr,size_t size,void *pw){
    (void)pw;
    if(size==0){free(ptr);return 0;}
    return realloc(ptr,size);
}

// ---- libcss select handler ----------------------------------------------
static int ns_lwc_eq(lwc_string *a,lwc_string *b){
    if(a==b)return 1;
    bool m=false;
    lwc_string_caseless_isequal(a,b,&m);
    return m!=0;
}
static css_error sh_node_name(void *pw,void *node,css_qname *q){
    (void)pw;
    NNode *n=node;
    if(!n||n->type!=NS_ELEM||!n->name){q->name=0;q->ns=0;return CSS_OK;}
    q->name=lwc_string_ref(n->name);q->ns=0;
    return CSS_OK;
}
static css_error sh_node_classes(void *pw,void *node,lwc_string ***classes,uint32_t *ncl){
    (void)pw;
    NNode *n=node;
    if(n&&n->type==NS_ELEM && n->nclass){
        // libcss takes ownership of one reference per returned string and
        // releases it after selection, so hand out fresh references.
        for(u32 i=0;i<n->nclass;i++)if(n->classes[i])lwc_string_ref(n->classes[i]);
        *classes=n->classes;*ncl=n->nclass;
    }
    else{*classes=0;*ncl=0;}
    return CSS_OK;
}
static css_error sh_node_id(void *pw,void *node,lwc_string **id){
    (void)pw;
    NNode *n=node;
    *id=(n&&n->type==NS_ELEM&&n->id)?lwc_string_ref(n->id):0;
    return CSS_OK;
}
static int ns_name_match(NNode *n,const css_qname *q){
    if(!n||n->type!=NS_ELEM||!n->name||!q||!q->name)return 0;
    if(q->ns&&q->ns!=ns_lang_null){
        const char *ns=(const char*)lwc_string_data(q->ns);
        if(!(ns[0]=='*'&&ns[1]==0)){
            // Compact DOM has no foreign namespaces; only HTML matches.
            if(!(ns[0]=='h'&&ns[1]=='t'&&ns[2]=='t'&&ns[3]=='p'))return 0;
        }
    }
    return ns_lwc_eq(n->name,q->name);
}
static css_error sh_named_ancestor_node(void *pw,void *node,const css_qname *q,void **anc){
    (void)pw;
    NNode *n=node?((NNode*)node)->parent:0;
    while(n){if(ns_name_match(n,q)){*anc=n;return CSS_OK;}n=n->parent;}
    *anc=0;return CSS_OK;
}
static css_error sh_named_parent_node(void *pw,void *node,const css_qname *q,void **par){
    (void)pw;
    NNode *n=node?((NNode*)node)->parent:0;
    *par=(n&&ns_name_match(n,q))?n:0;
    return CSS_OK;
}
static NNode *ns_prev_elem(NNode *n){
    if(!n)return 0;
    for(NNode *p=n->prev;p;p=p->prev)if(p->type==NS_ELEM)return p;
    return 0;
}
static css_error sh_named_sibling_node(void *pw,void *node,const css_qname *q,void **sib){
    (void)pw;
    NNode *p=ns_prev_elem(node);
    *sib=(p&&ns_name_match(p,q))?p:0;
    return CSS_OK;
}
static css_error sh_named_generic_sibling_node(void *pw,void *node,const css_qname *q,void **sib){
    (void)pw;
    for(NNode *p=ns_prev_elem(node);p;p=ns_prev_elem(p))if(ns_name_match(p,q)){*sib=p;return CSS_OK;}
    *sib=0;return CSS_OK;
}
static css_error sh_parent_node(void *pw,void *node,void **par){
    (void)pw;
    NNode *p=node?((NNode*)node)->parent:0;
    *par=(p&&p->type==NS_ELEM)?p:0;
    return CSS_OK;
}
static css_error sh_sibling_node(void *pw,void *node,void **sib){
    (void)pw;
    *sib=ns_prev_elem(node);
    return CSS_OK;
}
static css_error sh_node_has_name(void *pw,void *node,const css_qname *q,bool *match){
    (void)pw;*match=ns_name_match(node,q)?true:false;return CSS_OK;
}
static css_error sh_node_has_class(void *pw,void *node,lwc_string *name,bool *match){
    (void)pw;
    NNode *n=node;*match=false;
    if(n&&n->type==NS_ELEM)
        for(uint32_t i=0;i<n->nclass;i++)if(ns_lwc_eq(n->classes[i],name)){*match=true;break;}
    return CSS_OK;
}
static css_error sh_node_has_id(void *pw,void *node,lwc_string *name,bool *match){
    (void)pw;
    NNode *n=node;*match=(n&&n->type==NS_ELEM&&n->id&&ns_lwc_eq(n->id,name))?true:false;
    return CSS_OK;
}
static const char *ns_attr_value(NNode *n,const char *name){
    if(!n||n->type!=NS_ELEM)return 0;
    if(ns_streq(name,"id"))return n->id?(const char*)lwc_string_data(n->id):0;
    if(ns_streq(name,"class"))return n->nclass?" ":0;
    if(ns_streq(name,"style"))return n->style;
    if(ns_streq(name,"href"))return n->href;
    if(ns_streq(name,"value"))return n->value;
    if(ns_streq(name,"placeholder"))return n->placeholder;
    if(ns_streq(name,"type"))return n->itype;
    return 0;
}
static const char *ns_qname_cstr(const css_qname *q){
    if(!q||!q->name)return 0;
    return (const char*)lwc_string_data(q->name);
}
static int ns_val_eq(lwc_string *a,const char *b){
    if(!a||!b)return 0;
    const char *s=(const char*)lwc_string_data(a);size_t l=lwc_string_length(a),bl=strlen(b);
    if(l!=bl)return 0;
    for(size_t i=0;i<l;i++){int c=(unsigned char)s[i];if(c>='A'&&c<='Z')c+=32;if(c!=b[i])return 0;}
    return 1;
}
static css_error sh_node_has_attribute(void *pw,void *node,const css_qname *q,bool *match){
    (void)pw;
    const char *nm=ns_qname_cstr(q);
    NNode *n=node;
    *match=(nm && ns_attr_value(n,nm))?true:false;
    return CSS_OK;
}
static css_error sh_node_has_attribute_equal(void *pw,void *node,const css_qname *q,lwc_string *val,bool *match){
    (void)pw;
    const char *nm=ns_qname_cstr(q);NNode *n=node;*match=false;
    if(!nm||!n||n->type!=NS_ELEM)return CSS_OK;
    if(ns_streq(nm,"id"))*match=n->id&&ns_lwc_eq(n->id,val)?true:false;
    else if(ns_streq(nm,"href"))*match=n->href&&ns_val_eq(val,n->href)?true:false;
    else if(ns_streq(nm,"style"))*match=n->style&&ns_val_eq(val,n->style)?true:false;
    return CSS_OK;
}
static css_error sh_node_has_attribute_dashmatch(void *pw,void *node,const css_qname *q,lwc_string *val,bool *match){
    (void)pw;
    const char *nm=ns_qname_cstr(q),*v=ns_attr_value(node,nm);*match=false;
    if(!nm||!v)return CSS_OK;
    const char *vs=(const char*)lwc_string_data(val);size_t vl=lwc_string_length(val);
    if(strncmp(v,vs,vl)==0 && (v[vl]==0||v[vl]=='-'))*match=true;
    return CSS_OK;
}
static css_error sh_node_has_attribute_includes(void *pw,void *node,const css_qname *q,lwc_string *val,bool *match){
    (void)pw;
    const char *nm=ns_qname_cstr(q);NNode *n=node;*match=false;
    if(!nm||!n||n->type!=NS_ELEM)return CSS_OK;
    if(ns_streq(nm,"class")){
        for(uint32_t i=0;i<n->nclass;i++)if(ns_lwc_eq(n->classes[i],val)){*match=true;break;}
    }
    return CSS_OK;
}
static css_error sh_attr_prefix(void *pw,void *node,const css_qname *q,lwc_string *val,bool *match){
    (void)pw;
    const char *nm=ns_qname_cstr(q),*v=ns_attr_value(node,nm);*match=false;
    if(!nm||!v)return CSS_OK;
    const char *vs=(const char*)lwc_string_data(val);size_t vl=lwc_string_length(val);
    if(strncmp(v,vs,vl)==0)*match=true;return CSS_OK;
}
static css_error sh_attr_suffix(void *pw,void *node,const css_qname *q,lwc_string *val,bool *match){
    (void)pw;
    const char *nm=ns_qname_cstr(q),*v=ns_attr_value(node,nm);*match=false;
    if(!nm||!v)return CSS_OK;
    size_t vl=lwc_string_length(val),l=strlen(v);
    if(l>=vl && strcmp(v+l-vl,(const char*)lwc_string_data(val))==0)*match=true;return CSS_OK;
}
static css_error sh_attr_substring(void *pw,void *node,const css_qname *q,lwc_string *val,bool *match){
    (void)pw;
    const char *nm=ns_qname_cstr(q),*v=ns_attr_value(node,nm);*match=false;
    if(!nm||!v)return CSS_OK;
    const char *vs=(const char*)lwc_string_data(val);size_t vl=lwc_string_length(val);
    if(vl==0)*match=true;
    else for(const char *p=v;*p;p++){if(strncmp(p,vs,vl)==0){*match=true;break;}}
    return CSS_OK;
}
static css_error sh_node_is_root(void *pw,void *node,bool *match){
    (void)pw;
    NNode *n=node;*match=(n&&n->parent&&n->parent->type==NS_DOC)?true:false;return CSS_OK;
}
static css_error sh_node_count_siblings(void *pw,void *node,bool same_name,bool after,int32_t *count){
    (void)pw;
    NNode *n=node;*count=0;
    if(!n)return CSS_OK;
    for(NNode *p=after?n->next:n->prev;p;p=after?p->next:p->prev){
        if(p->type!=NS_ELEM)continue;
        if(!same_name || (n->name&&p->name&&ns_lwc_eq(n->name,p->name)))(*count)++;
    }
    return CSS_OK;
}
static css_error sh_node_is_empty(void *pw,void *node,bool *match){
    (void)pw;NNode *n=node;*match=(n&&!n->first)?true:false;return CSS_OK;
}
static css_error sh_node_is_link(void *pw,void *node,bool *match){
    (void)pw;NNode *n=node;*match=(n&&n->type==NS_ELEM&&ns_tag_is(n,"a")&&n->href)?true:false;return CSS_OK;
}
static css_error sh_bool_false(void *pw,void *node,bool *match){(void)pw;(void)node;*match=false;return CSS_OK;}
static css_error sh_presentational_hint(void *pw,void *node,uint32_t *nh,css_hint **h){
    (void)pw;(void)node;*nh=0;*h=0;return CSS_OK;
}
static css_error sh_ua_default(void *pw,uint32_t prop,css_hint *hint){
    (void)pw;
    if(!hint)return CSS_BADPARM;
    memset(hint,0,sizeof *hint);
    if(prop==CSS_PROP_COLOR){hint->status=CSS_COLOR_COLOR;hint->data.color=0xff000000;}
    else if(prop==CSS_PROP_FONT_FAMILY)hint->status=CSS_FONT_FAMILY_SANS_SERIF;else if(prop==CSS_PROP_QUOTES){hint->status=CSS_QUOTES_NONE;hint->data.strings=0;}
    return CSS_OK;
}
static css_error sh_set_node_data(void *pw,void *node,void *data){
    (void)pw;if(node&&node!=&ns_discard)((NNode*)node)->lcdata=data;return CSS_OK;
}
static css_error sh_get_node_data(void *pw,void *node,void **data){
    (void)pw;*data=(node&&node!=&ns_discard)?((NNode*)node)->lcdata:0;return CSS_OK;
}
static css_error sh_node_is_lang(void *pw,void *node,lwc_string *lang,bool *match){
    (void)pw;(void)node;(void)lang;*match=false;return CSS_OK;
}
static css_select_handler ns_sel_handler={
    CSS_SELECT_HANDLER_VERSION_1,
    sh_node_name,sh_node_classes,sh_node_id,
    sh_named_ancestor_node,sh_named_parent_node,sh_named_sibling_node,sh_named_generic_sibling_node,
    sh_parent_node,sh_sibling_node,sh_node_has_name,sh_node_has_class,sh_node_has_id,
    sh_node_has_attribute,sh_node_has_attribute_equal,sh_node_has_attribute_dashmatch,
    sh_node_has_attribute_includes,sh_attr_prefix,sh_attr_suffix,sh_attr_substring,
    sh_node_is_root,sh_node_count_siblings,sh_node_is_empty,
    sh_node_is_link,sh_bool_false,sh_bool_false,sh_bool_false,sh_bool_false,
    sh_bool_false,sh_bool_false,sh_bool_false,sh_bool_false,sh_node_is_lang,
    sh_presentational_hint,sh_ua_default,sh_set_node_data,sh_get_node_data
};


// ---- style helpers -------------------------------------------------------
static int ns_len(css_fixed v,css_unit u,int base,int em){
    int p=FIXTOINT(v);
    if(u==CSS_UNIT_PCT)return p*base/100;
    if(u==CSS_UNIT_EM)return p*em;
    if(u==CSS_UNIT_REM)return p*16;
    if(u==CSS_UNIT_EX)return p*em/2;
    if(u==CSS_UNIT_PT)return p*96/72;
    if(u==CSS_UNIT_PC)return p*16;
    if(u==CSS_UNIT_IN)return p*96;
    if(u==CSS_UNIT_CM)return p*378/10;
    if(u==CSS_UNIT_MM)return p*378/100;
    return p;
}
static int ns_len_auto(css_fixed v,css_unit u,int base,int em,int *is_auto){
    (void)is_auto;return ns_len(v,u,base,em);
}
static int ns_border_px(const css_computed_style *st,int side){
    css_fixed v=0;css_unit u=CSS_UNIT_PX;uint8_t s=CSS_BORDER_STYLE_NONE,ws=0;
    if(side==0){s=css_computed_border_top_style(st);ws=css_computed_border_top_width(st,&v,&u);}
    else if(side==1){s=css_computed_border_right_style(st);ws=css_computed_border_right_width(st,&v,&u);}
    else if(side==2){s=css_computed_border_bottom_style(st);ws=css_computed_border_bottom_width(st,&v,&u);}
    else{s=css_computed_border_left_style(st);ws=css_computed_border_left_width(st,&v,&u);}
    if(s==CSS_BORDER_STYLE_NONE||s==CSS_BORDER_STYLE_HIDDEN)return 0;
    if(ws==CSS_BORDER_WIDTH_WIDTH)return ns_len(v,u,840,16);
    if(ws==CSS_BORDER_WIDTH_THIN)return 1;
    if(ws==CSS_BORDER_WIDTH_THICK)return 3;
    return 2;
}
static int ns_font_size(const css_computed_style *st){
    css_fixed v=0;css_unit u=CSS_UNIT_PX;
    uint8_t s=css_computed_font_size(st,&v,&u);
    int px=(s==CSS_FONT_SIZE_DIMENSION)?ns_len(v,u,16,16):16;
    if(px<8)px=8;if(px>40)px=40;
    return px;
}
static int ns_font_size_idx(int px){
    if(px<=14)return 0;
    if(px<=17)return 1;
    if(px<=22)return 2;
    return 3;
}

static int ns_sel_err=0,ns_comp_err=0,ns_sel_state=0;
static css_error ns_css_resolve(void *pw,const char *base,lwc_string *rel,lwc_string **abs);
static int ns_select_style(NNode *n,const css_computed_style *parent,css_select_results **res,css_computed_style **composed){
    *res=0;*composed=0;ns_sel_err=0;ns_comp_err=0;ns_sel_state=0;
    if(!n||n->type!=NS_ELEM)return 0;
    css_stylesheet *inl=0;
    if(n->style&&n->style[0]){
        css_stylesheet_params p;
        memset(&p,0,sizeof p);
        p.params_version=CSS_STYLESHEET_PARAMS_VERSION_1;
        p.level=CSS_LEVEL_3;p.charset="UTF-8";p.url="";p.title="";
        p.inline_style=true;p.resolve=ns_css_resolve;
        if(css_stylesheet_create(&p,&inl)==CSS_OK){
            size_t l=strlen(n->style);
            if(css_stylesheet_append_data(inl,(const uint8_t*)n->style,l)!=CSS_OK){}
            css_stylesheet_data_done(inl);
        }else inl=0;
    }
    css_error e=css_select_style(ns_ctx,n,&ns_uctx,&ns_media,inl,&ns_sel_handler,0,res);
    ns_sel_err=(int)e;ns_sel_state=*res?1:0;
    if(inl)css_stylesheet_destroy(inl);
    if(e!=CSS_OK||!*res||!(*res)->styles[CSS_PSEUDO_ELEMENT_NONE]){
        if(*res){ns_sel_state=2;css_select_results_destroy(*res);}
        *res=0;return 0;
    }
    const css_computed_style *par=parent?parent:ns_default_style;
    e=css_computed_style_compose(par,(*res)->styles[CSS_PSEUDO_ELEMENT_NONE],&ns_uctx,composed);
    ns_comp_err=(int)e;ns_sel_state=3;
    css_select_results_destroy(*res);
    *res=0;
    /* Drop libcss per-node cached partial styles/bloom immediately after the
       node is styled. Otherwise every node keeps a full computed style until
       the end of the render (~350B x 2000 nodes blows the 896KB heap). */
    if(n->lcdata){css_libcss_node_data_handler(&ns_sel_handler,CSS_NODE_DELETED,0,n,0,n->lcdata);n->lcdata=0;}
    if(e!=CSS_OK||!*composed){*composed=0;return 0;}
    ns_sel_state=4;return 1;
}
static void ns_style_free(css_computed_style *s){if(s)css_computed_style_destroy(s);}

// ---- title + cleanup -----------------------------------------------------
static void ns_title_collect(NNode *n,char *out,int max,int *len){
    if(!n||*len>=max-1)return;
    if(n->type==NS_TEXT&&n->text){
        for(u32 i=0;i<n->len&&*len<max-1;i++){
            unsigned char c=(unsigned char)n->text[i];
            if(c=='\n'||c=='\r'||c=='\t')c=' ';
            out[(*len)++]= (char)c;
        }
        return;
    }
    for(NNode *c=n->first;c&&*len<max-1;c=c->next)ns_title_collect(c,out,max,len);
}
static NNode *ns_find_tag(NNode *root,const char *tag,int depth){
    (void)depth;
    if(!root)return 0;
    NNode *n=root;int guard=0;
    while(n&&++guard<200000){
        if(ns_tag_is(n,tag))return n;
        if(n->first){n=n->first;continue;}
        while(n&&n!=root&&!n->next)n=n->parent;
        if(!n||n==root)return 0;
        n=n->next;
    }
    return 0;
}
static void ns_unref_tree(NNode *n){
    if(!n)return;
    if(n->type==NS_ELEM){
        if(n->name)lwc_string_unref(n->name);
        if(n->id)lwc_string_unref(n->id);
        if(n->classes)for(u32 i=0;i<n->nclass;i++)if(n->classes[i])lwc_string_unref(n->classes[i]);
    }
    for(NNode *c=n->first;c;c=c->next)ns_unref_tree(c);
}
static void ns_drop_node_data(NNode *n){
    if(!n)return;
    if(n->lcdata){css_libcss_node_data_handler(&ns_sel_handler,CSS_NODE_DELETED,0,n,0,n->lcdata);n->lcdata=0;}
    for(NNode *c=n->first;c;c=c->next)ns_drop_node_data(c);
}


// ---- DOM name index + selector pruning (Blink-style rule filtering) ------
// Most real-world stylesheets contain rules for components that are not in
// this document at all. Building a small hash set of every tag/id/class used
// by the DOM lets us drop those rules before libcss allocates storage for them.
static unsigned ns_name_tbl[1024];
static void ns_name_reset(void){memset(ns_name_tbl,0,sizeof ns_name_tbl);}
static unsigned ns_name_hash(const char*s,int n){unsigned h=2166136261u;for(int i=0;i<n;i++){unsigned char ch=(unsigned char)s[i];if(ch>='A'&&ch<='Z')ch+=32;h^=ch;h*=16777619u;}return h?h:1u;}
static void ns_name_add(const char*s,int n){
    if(!s||n<=0||n>127)return;
    unsigned h=ns_name_hash(s,n),m=1023u,i=h&m;
    for(int k=0;k<1024;k++){unsigned v=ns_name_tbl[i];if(!v){ns_name_tbl[i]=h;return;}if(v==h)return;i=(i+1)&m;}
}
static int ns_name_has(const char*s,int n){
    if(!s||n<=0)return 0;if(n>127)return 1;
    unsigned h=ns_name_hash(s,n),m=1023u,i=h&m;
    for(int k=0;k<1024;k++){unsigned v=ns_name_tbl[i];if(!v)return 0;if(v==h)return 1;i=(i+1)&m;}
    return 0;
}
static void ns_dom_index_node(NNode*n,int depth){
    if(!n||depth>128)return;
    if(n->type==NS_ELEM){
        if(n->name)ns_name_add((const char*)lwc_string_data(n->name),(int)lwc_string_length(n->name));
        if(n->id)ns_name_add((const char*)lwc_string_data(n->id),(int)lwc_string_length(n->id));
        if(n->classes)for(u32 i=0;i<n->nclass;i++)if(n->classes[i])ns_name_add((const char*)lwc_string_data(n->classes[i]),(int)lwc_string_length(n->classes[i]));
    }
    for(NNode*c=n->first;c;c=c->next)ns_dom_index_node(c,depth+1);
}
static void ns_dom_index(void){ns_name_reset();ns_dom_index_node(ns_parse.doc,0);}
static int ns_ident_ch(unsigned char c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_'||c>=0x80;}
// Check one comma-free complex selector: every tag/id/class it requires must
// exist somewhere in the DOM. Returns 1 if usable, 0 if it can never match.
static int ns_selector_segment_ok(const char*s,int a,int b){
    int i=a,seen=0;
    while(i<b){
        unsigned char c=(unsigned char)s[i];
        if(c==' '||c=='\t'||c=='\n'||c=='\r'||c=='>'||c=='+'||c=='~'||c==')'){i++;continue;}
        if(c=='"'||c=='\''){
            unsigned char q=c;i++;while(i<b){unsigned char d=(unsigned char)s[i++];if(d=='\\'&&i<b)i++;else if(d==q)break;}continue;
        }
        if(c=='['){
            int pd=1,q=0;i++;while(i<b&&pd){unsigned char d=(unsigned char)s[i++];if(q){if(d=='\\'&&i<b)i++;else if(d==q)q=0;}else if(d=='"'||d=='\'')q=d;else if(d=='[')pd++;else if(d==']')pd--;}continue;
        }
        if(c==':'){
            i++;if(i<b&&s[i]==':')i++;
            while(i<b&&ns_ident_ch((unsigned char)s[i]))i++;
            if(i<b&&s[i]=='('){int pd=1;i++;while(i<b&&pd){unsigned char d=(unsigned char)s[i++];if(d=='\\'&&i<b)i++;else if(d=='(')pd++;else if(d==')')pd--;}}
            continue;
        }
        if(c=='*'){i++;continue;}
        if(c=='.'||c=='#'){
            i++;int st=i;while(i<b&&ns_ident_ch((unsigned char)s[i]))i++;
            if(i>st){seen++;if(!ns_name_has(s+st,i-st))return 0;}
            continue;
        }
        if(ns_ident_ch(c)){
            int st=i;while(i<b&&ns_ident_ch((unsigned char)s[i]))i++;
            seen++;if(!ns_name_has(s+st,i-st))return 0;continue;
        }
        i++;
    }
    return seen?1:1;
}
static int ns_selector_relevant(const char*s,size_t n){
    if(!n)return 1;
    int a=0,depth=0;int i=0;
    int any=0,allok=1,has_seg=0;
    while(i<=(int)n){
        char c=i<(int)n?s[i]:',';
        if(depth==0&&c==','){
            if(i>a){has_seg=1;if(ns_selector_segment_ok(s,a,i))return 1;}
            a=i+1;i++;continue;
        }
        if(c=='['||c=='(')depth++;
        else if((c==']'||c==')')&&depth>0)depth--;
        else if(c=='"'){i++;while(i<(int)n){char d=s[i++];if(d=='\\'&&i<(int)n)i++;else if(d=='"')break;}continue;}
        else if(c=='\''){i++;while(i<(int)n){char d=s[i++];if(d=='\\'&&i<(int)n)i++;else if(d=='\'')break;}continue;}
        if(c=='\0')break;
        i++;
    }
    (void)any;(void)allok;(void)has_seg;
    return 0;
}
static void ns_sel_add(char*sel,size_t*sn,int*over,const char*p,size_t n){
    for(size_t i=0;i<n;i++){if(*sn<2047)sel[(*sn)++]=p[i];else *over=1;}
}
static int ns_css_err[4]={0,0,0,0},ns_css_sheets=0,ns_san_vars=0,ns_san_out=0;static unsigned ns_dbg_last_len=0,ns_dbg_seq=0;static unsigned ns_san_hash=2166136261u;
static int ns_feed(css_stylesheet *s,const char *b,size_t n){for(size_t i=0;i<n;i++){ns_san_hash^=(unsigned char)b[i];ns_san_hash*=16777619u;}ns_san_out+=(int)n;return (int)css_stylesheet_append_data(s,(const uint8_t*)b,n);}
static css_error ns_css_resolve(void *pw,const char *base,lwc_string *rel,lwc_string **abs){
    (void)pw;(void)base;
    lwc_string_ref(rel);*abs=rel;return CSS_OK;
}
static int ns_css_at_skip(const char *n,int l){
#define NS_ATM(s) (l==(int)sizeof(s)-1&&!memcmp(n,s,sizeof(s)-1))
    if(NS_ATM("charset")||NS_ATM("namespace"))return 1;
    if(NS_ATM("keyframes")||NS_ATM("-webkit-keyframes")||NS_ATM("-moz-keyframes")||
       NS_ATM("font-face")||NS_ATM("supports")||NS_ATM("layer")||NS_ATM("container")||
       NS_ATM("property")||NS_ATM("page"))return 2;
#undef NS_ATM
    return 0;
}
static int ns_css_ident(int c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_';}

static int ns_ci_find(const char *h,size_t l,const char *pat){
    size_t pl=strlen(pat);if(pl==0||pl>l)return -1;
    for(size_t i=0;i+pl<=l;i++){
        size_t k=0;for(;k<pl;k++){char a=h[i+k];if(a>='A'&&a<='Z')a+=32;char b=pat[k];if(a!=b)break;}
        if(k==pl)return (int)i;
    }
    return -1;
}
static int ns_mq_num(const char *h,size_t l,const char *feat,const char *suffix,double *out){
    // find feat, optional spaces/colon, number, then suffix (e.g. "px")
    for(size_t i=0;i+strlen(feat)<=l;i++){
        size_t k=0;for(;k<strlen(feat);k++){char a=h[i+k];if(a>='A'&&a<='Z')a+=32;if(a!=feat[k])break;}
        if(k!=strlen(feat))continue;
        size_t j=i+strlen(feat);
        while(j<l&&(h[j]==' '||h[j]=='\t'||h[j]==':'))j++;
        double v=0;int any=0;while(j<l&&h[j]>='0'&&h[j]<='9'){v=v*10+(h[j]-'0');j++;any=1;}
        if(j<l&&h[j]=='.'){j++;double f=0.1;while(j<l&&h[j]>='0'&&h[j]<='9'){v+=(h[j]-'0')*f;f*=0.1;j++;any=1;}}
        if(!any)continue;
        while(j<l&&(h[j]==' '||h[j]=='\t'))j++;
        size_t sl=strlen(suffix);int ok=1;for(size_t z=0;z<sl;z++){char a=j+z<l?h[j+z]:0;if(a>='A'&&a<='Z')a+=32;if(a!=suffix[z]){ok=0;break;}}
        if(ok){*out=v;return 1;}
    }
    return 0;
}
static int ns_media_query_match(const char *h,size_t l){
    size_t a=0,b=l;
    while(a<b&&(h[a]==' '||h[a]=='\t'))a++;
    // media type before '(' or 'and'
    if(ns_ci_find(h+a,b-a,"print")>=0 && ns_ci_find(h+a,b-a,"screen")<0)return 0;
    if(ns_ci_find(h+a,b-a,"not screen")>=0)return 0;
    if(ns_ci_find(h+a,b-a,"-ms-high-contrast:black-on-white")>=0)return 0;
    if(ns_ci_find(h+a,b-a,"forced-colors:active")>=0)return 0;
    if(ns_ci_find(h+a,b-a,"prefers-color-scheme:dark")>=0)return 0;
    if(ns_ci_find(h+a,b-a,"prefers-reduced-motion:reduce")>=0)return 0;
    if(ns_ci_find(h+a,b-a,"hover:none")>=0)return 0;
    if(ns_ci_find(h+a,b-a,"pointer:coarse")>=0)return 0;
    double v;
    if(ns_mq_num(h+a,b-a,"max-width","px",&v)&&NS_VIEW_W>v+0.01)return 0;
    if(ns_mq_num(h+a,b-a,"min-width","px",&v)&&NS_VIEW_W+0.01<v)return 0;
    if(ns_mq_num(h+a,b-a,"max-height","px",&v)&&NS_VIEW_H>v+0.01)return 0;
    if(ns_mq_num(h+a,b-a,"min-height","px",&v)&&NS_VIEW_H+0.01<v)return 0;
    if(ns_mq_num(h+a,b-a,"max-device-width","px",&v)&&NS_VIEW_W>v+0.01)return 0;
    if(ns_mq_num(h+a,b-a,"min-device-width","px",&v)&&NS_VIEW_W+0.01<v)return 0;
    return 1;
}
static int ns_media_match(const char *h,size_t l){
    size_t i=0;
    while(i<l){
        size_t j=i;while(j<l&&h[j]!=',')j++;
        if(ns_media_query_match(h+i,j-i))return 1;
        i=j+1;
    }
    return 0;
}
static int ns_prop_allowed(const char *p,int n){
    static const char *al=
      "display position float clear overflow overflow-x overflow-y visibility text-align white-space box-sizing "
      "flex-direction flex-wrap justify-content align-items align-self color background background-color "
      "border border-color border-style border-width border-top border-right border-bottom border-left "
      "border-top-color border-right-color border-bottom-color border-left-color border-top-width border-right-width "
      "border-bottom-width border-left-width border-top-style border-right-style border-bottom-style border-left-style "
      "font font-size font-weight text-decoration text-decoration-line margin margin-top margin-right margin-bottom "
      "margin-left padding padding-top padding-right padding-bottom padding-left width height min-width max-width "
      "min-height max-height top right bottom left flex flex-basis flex-grow flex-shrink row-gap column-gap gap "
      "list-style list-style-type vertical-align ";
    const char *q=al;
    while(*q){
        int k=0;while(q[k]&&q[k]!=' ')k++;
        if(k==n){int ok=1;for(int i=0;i<n;i++){char ch=p[i];if(ch>='A'&&ch<='Z')ch+=32;if(ch!=q[i]){ok=0;break;}}if(ok)return 1;}
        q+=k;while(*q==' ')q++;
    }
    return 0;
}
static void ns_put(css_stylesheet *s,char *ob,size_t *on,const char *p,size_t n){
    for(size_t i=0;i<n;i++){
        ob[(*on)++]=p[i];
        if(*on==1024){ns_css_err[1]=ns_feed(s,ob,*on);*on=0;}
    }
}
static css_stylesheet *ns_make_sheet(const char *css,size_t len,css_origin origin,int add){
    css_stylesheet_params p;
    memset(&p,0,sizeof p);
    p.params_version=CSS_STYLESHEET_PARAMS_VERSION_1;
    p.level=CSS_LEVEL_3;p.charset="UTF-8";p.url="";p.title="";
    p.allow_quirks=true;p.inline_style=false;p.resolve=ns_css_resolve;
    ns_dbg_last_len=(unsigned)len;ns_dbg_seq++;
    css_stylesheet *s=0;
    css_error e=css_stylesheet_create(&p,&s);ns_css_err[0]=(int)e;
    if(e!=CSS_OK)return 0;
    if(len){
        int tvars=0;ns_san_hash=2166136261u;ns_san_out=0;
        char ob[1024];size_t on=0;
        char db[512];size_t dn=0;int dkeep=0,dparen=0;
        char sel[2048];size_t sn=0;int sel_over=0;
        size_t i=0;int st=0,cont=0,depth=0,q=0,cmt=0;
        while(i<len){
            char c=css[i];
            if(cmt){ if(c=='*'&&i+1<len&&css[i+1]=='/'){cmt=0;i+=2;} else i++; continue; }
            if(c=='/'&&i+1<len&&css[i+1]=='*'){cmt=1;i+=2;continue;}
            if(st==1){
                if(q){ if(dn<sizeof db)db[dn++]=c;i++; if(c=='\\'&&i<len&&dn<sizeof db)db[dn++]=css[i++]; else if(c==q)q=0; continue; }
                if(c=='"'||c=='\''){q=c;if(dkeep&&dn<sizeof db)db[dn++]=c;i++;continue;}
                if(c=='('){dparen++;if(dkeep&&dn<sizeof db)db[dn++]=c;i++;continue;}
                if(c==')'){if(dparen)dparen--;if(dkeep&&dn<sizeof db)db[dn++]=c;i++;continue;}
                if(dparen==0&&(c==';'||c=='}')){
                    if(dkeep&&dn>0){
                        int a0=0,a1=(int)dn;
                        while(a0<a1&&(unsigned char)db[a0]<=' ')a0++;
                        while(a1>a0&&(unsigned char)db[a1-1]<=' ')a1--;
                        int col=-1;
                        for(int z=a0;z<a1;z++){if(db[z]==':'){col=z;break;}}
                        if(col>a0&&ns_prop_allowed(db+a0,col-a0)){
                            int v0=col+1;while(v0<a1&&(unsigned char)db[v0]<=' ')v0++;
                            if(v0<a1){for(int z=a0;z<col;z++){char ch=db[z];if(ch>='A'&&ch<='Z')ch+=32;db[z]=ch;}
                                ns_put(s,ob,&on,db+a0,(size_t)(col-a0));ns_put(s,ob,&on,":",1);ns_put(s,ob,&on,db+v0,(size_t)(a1-v0));ns_put(s,ob,&on,";",1);}
                        }
                    }
                    dn=0;dkeep=(c==';')?1:0;dparen=0;
                    if(c=='}'){ns_put(s,ob,&on,"}",1);st=0;}
                    i++;continue;
                }
                if((c=='v'||c=='V')&&i+3<len&&(css[i+1]=='a'||css[i+1]=='A')&&(css[i+2]=='r'||css[i+2]=='R')&&css[i+3]=='('&&(i==0||!ns_css_ident((unsigned char)css[i-1]))){
                    size_t k=i+4;int pd=1,qq2=0;
                    while(k<len&&pd>0){char d=css[k];if(qq2){if(d=='\\')k++;else if(d==qq2)qq2=0;}else if(d=='"'||d=='\'')qq2=d;else if(d=='(')pd++;else if(d==')')pd--;k++;}
                    const char *rep="inherit";
                    for(int z=0;z<7;z++){char rc=rep[z];if(dkeep&&dn<sizeof db)db[dn++]=rc;else dkeep=0;}
                    tvars++;i=k;continue;
                }
                if(dkeep&&dn<sizeof db)db[dn++]=c;else if(dkeep&&dn>=sizeof db)dkeep=0;
                i++;continue;
            }
            if(st==2){
                // skip an at-rule block or statement (must run before state0 '}')
                if(c=='"'){
                    q=c;i++;while(i<len){char d=css[i++];if(d=='\\'&&i<len)i++;else if(d==q)break;}
                    q=0;i--;
                }
                if(c=='{'){depth++;i++;continue;}
                if(c=='}'){if(depth<=1){st=0;depth=0;}else depth--;i++;continue;}
                if(depth==0&&c==';'){st=0;i++;continue;}
                i++;continue;
            }
            // state 0: between rules / selecting prelude
            if(c=='}'){
                if(cont>0){ns_put(s,ob,&on,"}",1);cont--;}
                i++;continue;
            }
            if(c=='@'){
                size_t j=i+1;while(j<len&&ns_css_ident((unsigned char)css[j]))j++;
                int nl=(int)(j-i-1);
                if(nl==5&&!memcmp(css+i+1,"media",5)){
                    size_t k=j;int qq=0;
                    while(k<len){char d=css[k];if(qq){if(d=='\\')k++;else if(d==qq)qq=0;}else if(d=='"'||d=='\'')qq=d;else if(d=='{'||d==';')break;k++;}
                    if(k<len&&css[k]=='{'){
                        if(ns_media_match(css+j,k-j)){
                            ns_put(s,ob,&on,"@media all{",10);cont++;sn=0;sel_over=0;
                            i=k+1;st=0;continue;
                        }
                        st=2;depth=1;q=0;sn=0;sel_over=0;i=k+1;continue;
                    }
                    st=2;depth=0;sn=0;sel_over=0;i=j;continue;
                }
                int sk=ns_css_at_skip(css+i+1,nl);
                if(sk){st=2;depth=0;sn=0;sel_over=0;i=j;continue;}
                st=2;depth=0;sn=0;sel_over=0;i=j;continue;
            }
            if(c=='{'){
                int keep=(sel_over||sn==0||ns_selector_relevant(sel,sn));
                if(keep){
                    ns_put(s,ob,&on,sel,sn);ns_put(s,ob,&on,"{",1);
                    st=1;dn=0;dkeep=1;dparen=0;q=0;
                }else{
                    st=2;depth=1;q=0;
                }
                sn=0;sel_over=0;i++;continue;
            }
            if(c=='}'||c==';'){i++;continue;}
            if(c=='"'){ q=c; ns_sel_add(sel,&sn,&sel_over,&c,1); i++; while(i<len){char d=css[i];ns_sel_add(sel,&sn,&sel_over,&d,1);i++;if(d=='\\'&&i<len){char e=css[i];ns_sel_add(sel,&sn,&sel_over,&e,1);i++;}else if(d==q){q=0;break;}} continue; }
            if((c=='v'||c=='V')&&i+3<len&&(css[i+1]=='a'||css[i+1]=='A')&&(css[i+2]=='r'||css[i+2]=='R')&&css[i+3]=='('&&(i==0||!ns_css_ident((unsigned char)css[i-1]))){
                // at selector level var() rare; consume balanced
                size_t k=i+4;int pd=1,qq2=0;
                while(k<len&&pd>0){char d=css[k];if(qq2){if(d=='\\')k++;else if(d==qq2)qq2=0;}else if(d=='"'||d=='\'')qq2=d;else if(d=='(')pd++;else if(d==')')pd--;k++;}
                ns_sel_add(sel,&sn,&sel_over,"inherit",7);tvars++;i=k;continue;
            }
            ns_sel_add(sel,&sn,&sel_over,&c,1);i++;
        }
        // handle pending declaration at EOF
        if(st==1&&dkeep&&dn>0){
            int a0=0,a1=(int)dn;while(a0<a1&&(unsigned char)db[a0]<=' ')a0++;while(a1>a0&&(unsigned char)db[a1-1]<=' ')a1--;
            int col=-1;for(int z=a0;z<a1;z++){if(db[z]==':'){col=z;break;}}
            if(col>a0&&ns_prop_allowed(db+a0,col-a0)){
                int v0=col+1;while(v0<a1&&(unsigned char)db[v0]<=' ')v0++;
                if(v0<a1){for(int z=a0;z<col;z++){char ch=db[z];if(ch>='A'&&ch<='Z')ch+=32;db[z]=ch;}
                    ns_put(s,ob,&on,db+a0,(size_t)(col-a0));ns_put(s,ob,&on,":",1);ns_put(s,ob,&on,db+v0,(size_t)(a1-v0));ns_put(s,ob,&on,";",1);}
            }
        }
        while(cont>0){ns_put(s,ob,&on,"}",1);cont--;}
        if(on)ns_css_err[1]=ns_feed(s,ob,on);
        ns_san_vars=tvars;if(ns_san_out==0)ns_san_out=(int)len;
    }
    ns_css_err[2]=(int)css_stylesheet_data_done(s);
    if(add){ns_css_err[3]=(int)css_select_ctx_append_sheet(ns_ctx,s,origin,0);if(ns_css_err[3]==0)ns_css_sheets++;}
    return s;
}
static const char *ns_ua_css=
"html{display:block;color:#202124;background-color:#ffffff;font-size:16px;}"
"head,script,style,noscript,template,title,meta,link,base{display:none;}"
"body{display:block;margin:8px;color:#202124;background-color:#ffffff;font-size:16px;}"
"div,p,h1,h2,h3,h4,h5,h6,ul,ol,li,section,header,footer,nav,main,article,aside,figure,figcaption,form,fieldset,legend,blockquote,pre,dl,dt,dd,address,hr{display:block;}"
"h1{font-size:30px;font-weight:bold;margin:10px 0;}"
"h2{font-size:24px;font-weight:bold;margin:9px 0;}"
"h3{font-size:20px;font-weight:bold;margin:8px 0;}"
"h4{font-size:17px;font-weight:bold;margin:7px 0;}"
"h5,h6{font-size:14px;font-weight:bold;margin:6px 0;}"
"p{margin:8px 0;}"
"ul,ol{margin:8px 0;padding-left:32px;}"
"li{display:list-item;margin:2px 0;}"
"blockquote{margin:8px 20px;}"
"pre{white-space:pre;font-size:14px;margin:8px 0;}"
"code{font-size:14px;}"
"small{font-size:13px;}"
"a{color:#1a0dab;text-decoration:none;}"
"b,strong{font-weight:bold;}"
"i,em{font-style:italic;}"
"u{text-decoration:underline;}"
"center{display:block;text-align:center;}"
"hr{display:block;height:1px;background-color:#d0d4da;margin:8px 0;}"
"img{display:inline-block;}"
"svg,video,canvas{display:inline-block;}"
"span,label,font,time,mark,abbr,cite,q,s,sub,sup{display:inline;}"
"input,button,textarea,select{display:inline-block;font-size:14px;box-sizing:border-box;padding:3px 6px;border:1px solid #b8bec8;background-color:#ffffff;color:#202124;}"
"input{width:160px;height:28px;}"
"textarea{width:180px;height:46px;}"
"select{width:120px;height:28px;}"
"button{background-color:#f1f3f6;padding:4px 10px;}"
"table{display:table;}"
"thead{display:table-header-group;}"
"tbody{display:table-row-group;}"
"tfoot{display:table-footer-group;}"
"tr{display:table-row;}"
"td,th{display:table-cell;padding:3px 5px;}"
;
#include "blink_layout.h"

static void wd_render_html_css(WdPage *p,const char *html,const char *css,unsigned csslen){
    wd_render_blink(p,html,css,csslen);
}
static void wd_render_html(WdPage *p,const char *html){wd_set_css_warning("");wd_render_html_css(p,html,0,0);}
