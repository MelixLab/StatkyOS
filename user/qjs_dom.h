// StatkyOS WebDeck QuickJS DOM bridge. Native layer is intentionally small;
// the JavaScript-facing DOM surface lives in user/qjs_prelude.js.
#pragma once

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-parameter"
#include "quickjs.h"
#pragma clang diagnostic pop

static JSClassID qjs_node_class_id;
static char ns_js_warn[96];
static void wd_set_js_warning(const char *s){ if(!s)s=""; int i=0;for(;s[i]&&i<95;i++)ns_js_warn[i]=s[i];ns_js_warn[i]=0; }

static JSValue qjs_wrap(JSContext *ctx,NNode *n){
    if(!n||n==&ns_discard)return JS_NULL;
    JSValue o=JS_NewObjectClass(ctx,(int)qjs_node_class_id);
    if(JS_IsException(o))return o;
    JS_SetOpaque(o,n);
    return o;
}
static NNode *qjs_node(JSContext *ctx,JSValueConst v){
    NNode *n=(NNode*)JS_GetOpaque(v,qjs_node_class_id);
    if(!n||n==&ns_discard){JS_ThrowTypeError(ctx,"invalid DOM node");return 0;}
    return n;
}
static NNode *qjs_arg_node(JSContext *ctx,JSValueConst v){
    (void)ctx;
    return (NNode*)JS_GetOpaque(v,qjs_node_class_id);
}
static const char *qjs_arg_str(JSContext *ctx,JSValueConst v,size_t *plen){
    if(plen)*plen=0;
    if(JS_IsUndefined(v)||JS_IsNull(v))return 0;
    size_t l=0;const char *s=JS_ToCStringLen(ctx,&l,v);
    if(!s)return 0;
    if(plen)*plen=l;
    return s;
}

static NNode *qjs_new_text(const char *s,size_t l){
    NNode *n=ns_new_node(NS_TEXT);
    if(n==&ns_discard)return 0;
    n->text=ar_copy(s?s:"",l);
    n->len=n->text?(u32)l:0;
    return n;
}
static NNode *qjs_new_elem(const char *tag,size_t tl){
    NNode *n=ns_new_node(NS_ELEM);
    if(n==&ns_discard)return 0;
    if(!tl){tl=3;tag="div";}
    if(tl>39)tl=39;
    char tmp[40];
    for(size_t i=0;i<tl;i++){char c=tag[i];if(c>='A'&&c<='Z')c+=32;tmp[i]=c;}
    tmp[tl]=0;
    lwc_intern_string(tmp,tl,&n->name);
    if(ns_tag_is(n,"script")||ns_tag_is(n,"noscript")||ns_tag_is(n,"template")||ns_tag_is(n,"svg"))n->skip=1;
    return n;
}

// Native node primitives -----------------------------------------------------
static JSValue qjs_n_uid(JSContext *ctx,JSValueConst t,int argc,JSValueConst *argv){
    (void)argc;(void)argv;NNode *n=qjs_node(ctx,t);if(!n)return JS_EXCEPTION;
    return JS_NewFloat64(ctx,(double)(unsigned long long)(unsigned long)n);
}
static JSValue qjs_n_type(JSContext *ctx,JSValueConst t,int argc,JSValueConst *argv){
    (void)argc;(void)argv;NNode *n=qjs_node(ctx,t);if(!n)return JS_EXCEPTION;
    int ty=n->type==NS_ELEM?1:(n->type==NS_TEXT?3:(n->type==NS_DOC?9:8));
    return JS_NewInt32(ctx,ty);
}
static JSValue qjs_n_tag(JSContext *ctx,JSValueConst t,int argc,JSValueConst *argv){
    (void)argc;(void)argv;NNode *n=qjs_node(ctx,t);if(!n)return JS_EXCEPTION;
    if(n->type==NS_TEXT)return JS_NewString(ctx,"#text");
    if(n->type==NS_DOC)return JS_NewString(ctx,"#document");
    if(n->type!=NS_ELEM||!n->name)return JS_NewString(ctx,"");
    const char *s=(const char*)lwc_string_data(n->name);size_t l=lwc_string_length(n->name);
    char up[48];if(l>47)l=47;
    for(size_t i=0;i<l;i++){char c=s[i];if(c>='a'&&c<='z')c-=32;up[i]=c;}
    return JS_NewStringLen(ctx,up,l);
}
static JSValue qjs_n_owntext(JSContext *ctx,JSValueConst t,int argc,JSValueConst *argv){
    (void)argc;(void)argv;NNode *n=qjs_node(ctx,t);if(!n)return JS_EXCEPTION;
    if(n->type!=NS_TEXT||!n->text)return JS_NewStringLen(ctx,"",0);
    return JS_NewStringLen(ctx,n->text,n->len);
}
static JSValue qjs_n_settext(JSContext *ctx,JSValueConst t,int argc,JSValueConst *argv){
    (void)argc;NNode *n=qjs_node(ctx,t);if(!n)return JS_EXCEPTION;
    size_t l=0;const char *s=qjs_arg_str(ctx,argc>0?argv[0]:JS_UNDEFINED,&l);
    if(!s){if(argc>0&&!JS_IsUndefined(argv[0])&&!JS_IsNull(argv[0]))return JS_EXCEPTION;l=0;}
    if(n->type==NS_TEXT){
        n->text=ar_copy("",0);n->len=0;
        if(l&&l<60000){n->text=ar_copy(s,l);n->len=n->text?(u32)l:0;}
    }else if(n->type==NS_ELEM||n->type==NS_DOC){
        NNode *c=n->first;
        while(c){NNode *nx=c->next;ns_unlink(n,c);c=nx;}
        if(l&&l<60000){NNode *tn=qjs_new_text(s,l);if(tn)h_append_child(0,n,tn,0);}
    }
    if(s)JS_FreeCString(ctx,s);
    return JS_UNDEFINED;
}
static int qjs_attr_get_c(NNode *n,const char *name,size_t nl,char *out,size_t osz,size_t *ol,const char **heap){
    *ol=0;*heap=0;
    if(!n||n->type!=NS_ELEM)return 0;
    if(nl==2&&(name[0]=='i'||name[0]=='I')&&(name[1]=='d'||name[1]=='D')){
        if(!n->id)return 0;
        *heap=(const char*)lwc_string_data(n->id);*ol=lwc_string_length(n->id);return 1;
    }
    if(nl==5&&name[0]=='c'&&name[1]=='l'&&name[2]=='a'&&name[3]=='s'&&name[4]=='s'){
        if(!n->nclass)return 0;
        size_t k=0;
        for(u32 i=0;i<n->nclass;i++){
            if(!n->classes[i])continue;
            const char *cs=(const char*)lwc_string_data(n->classes[i]);size_t cl=lwc_string_length(n->classes[i]);
            if(k&&k+1<osz)out[k++]=' ';
            for(size_t j=0;j<cl&&k+1<osz;j++)out[k++]=cs[j];
        }
        out[k]=0;*ol=k;return 1;
    }
    if(nl==5&&name[0]=='s'&&name[1]=='t'&&name[2]=='y'&&name[3]=='l'&&name[4]=='e'){
        if(!n->style)return 0;*heap=n->style;*ol=strlen(n->style);return 1;
    }
    if(nl==4&&name[0]=='h'&&name[1]=='r'&&name[2]=='e'&&name[3]=='f'){
        if(!n->href)return 0;*heap=n->href;*ol=strlen(n->href);return 1;
    }
    if((nl==5&&name[0]=='w'&&name[1]=='i'&&name[2]=='d'&&name[3]=='t'&&name[4]=='h')&&n->attr_w>0){
        int v=n->attr_w;char rev[12];int rn=0;while(v>0&&rn<11){rev[rn++]=(char)('0'+v%10);v/=10;}
        size_t k=0;for(int i=rn-1;i>=0;i--)out[k++]=rev[i];out[k]=0;*ol=k;return 1;
    }
    if((nl==6&&name[0]=='h'&&name[1]=='e'&&name[2]=='i'&&name[3]=='g'&&name[4]=='h'&&name[5]=='t')&&n->attr_h>0){
        int v=n->attr_h;char rev[12];int rn=0;while(v>0&&rn<11){rev[rn++]=(char)('0'+v%10);v/=10;}
        size_t k=0;for(int i=rn-1;i>=0;i--)out[k++]=rev[i];out[k]=0;*ol=k;return 1;
    }
    return 0;
}
static JSValue qjs_n_getattr(JSContext *ctx,JSValueConst t,int argc,JSValueConst *argv){
    NNode *n=qjs_node(ctx,t);if(!n)return JS_EXCEPTION;
    size_t nl=0;const char *nm=qjs_arg_str(ctx,argc>0?argv[0]:JS_UNDEFINED,&nl);
    if(!nm)return JS_NULL;
    char low[32];if(nl>=sizeof low)nl=sizeof low-1;
    for(size_t i=0;i<nl;i++){char c=nm[i];if(c>='A'&&c<='Z')c+=32;low[i]=c;}low[nl]=0;
    char buf[256];size_t ol=0;const char *heap=0;
    JSValue ret=JS_NULL;
    if(qjs_attr_get_c(n,low,nl,buf,sizeof buf,&ol,&heap)){
        ret=JS_NewStringLen(ctx,heap?heap:buf,ol);
    }
    JS_FreeCString(ctx,nm);
    return ret;
}
static JSValue qjs_n_hasattr(JSContext *ctx,JSValueConst t,int argc,JSValueConst *argv){
    NNode *n=qjs_node(ctx,t);if(!n)return JS_EXCEPTION;
    size_t nl=0;const char *nm=qjs_arg_str(ctx,argc>0?argv[0]:JS_UNDEFINED,&nl);
    if(!nm)return JS_FALSE;
    char low[32];if(nl>=sizeof low)nl=sizeof low-1;
    for(size_t i=0;i<nl;i++){char c=nm[i];if(c>='A'&&c<='Z')c+=32;low[i]=c;}low[nl]=0;
    char buf[256];size_t ol=0;const char *heap=0;
    int has=qjs_attr_get_c(n,low,nl,buf,sizeof buf,&ol,&heap);
    JS_FreeCString(ctx,nm);
    return JS_NewBool(ctx,has);
}
static JSValue qjs_n_setattr(JSContext *ctx,JSValueConst t,int argc,JSValueConst *argv){
    NNode *n=qjs_node(ctx,t);if(!n)return JS_EXCEPTION;
    size_t nl=0,vl=0;const char *nm=qjs_arg_str(ctx,argc>0?argv[0]:JS_UNDEFINED,&nl);
    const char *v=qjs_arg_str(ctx,argc>1?argv[1]:JS_UNDEFINED,&vl);
    if(nm&&n->type==NS_ELEM)ns_attr_set(n,nm,nl,v?v:"",vl);
    if(nm)JS_FreeCString(ctx,nm);
    if(v)JS_FreeCString(ctx,v);
    return JS_UNDEFINED;
}
static JSValue qjs_n_removeattr(JSContext *ctx,JSValueConst t,int argc,JSValueConst *argv){
    NNode *n=qjs_node(ctx,t);if(!n)return JS_EXCEPTION;
    size_t nl=0;const char *nm=qjs_arg_str(ctx,argc>0?argv[0]:JS_UNDEFINED,&nl);
    if(nm&&n->type==NS_ELEM&&nl<32){
        char low[32];for(size_t i=0;i<nl;i++){char c=nm[i];if(c>='A'&&c<='Z')c+=32;low[i]=c;}low[nl]=0;
        if(ns_streq(low,"id"))n->id=0;
        else if(ns_streq(low,"class")){n->classes=0;n->nclass=0;}
        else if(ns_streq(low,"style"))n->style=0;
        else if(ns_streq(low,"href"))n->href=0;
        else if(ns_streq(low,"width"))n->attr_w=0;
        else if(ns_streq(low,"height"))n->attr_h=0;
    }
    if(nm)JS_FreeCString(ctx,nm);
    return JS_UNDEFINED;
}
static int qjs_prop_eq(const char *a,size_t al,const char *b,size_t bl){
    if(al!=bl)return 0;
    for(size_t i=0;i<al;i++){int c=(unsigned char)a[i];if(c>='A'&&c<='Z')c+=32;if(c!=(unsigned char)b[i])return 0;}
    return 1;
}
static JSValue qjs_n_styleget(JSContext *ctx,JSValueConst t,int argc,JSValueConst *argv){
    NNode *n=qjs_node(ctx,t);if(!n)return JS_EXCEPTION;
    size_t pl=0;const char *prop=qjs_arg_str(ctx,argc>0?argv[0]:JS_UNDEFINED,&pl);
    if(!n->style||!pl){JSValue r=JS_NewString(ctx,n->style?n->style:"");if(prop)JS_FreeCString(ctx,prop);return r;}
    char low[40];if(pl>=sizeof low)pl=sizeof low-1;
    for(size_t i=0;i<pl;i++){char c=prop[i];if(c>='A'&&c<='Z')c+=32;low[i]=c;}low[pl]=0;
    const char *s=n->style;size_t i=0;JSValue ret=0;int found=0;
    while(s[i]){
        size_t st=i;while(s[i]&&s[i]!=';')i++;
        size_t en=i;if(s[i]==';')i++;
        while(st<en&&(s[st]==' '||s[st]=='\t'||s[st]=='\r'||s[st]=='\n'))st++;
        while(en>st&&(s[en-1]==' '||s[en-1]=='\t'||s[en-1]=='\r'||s[en-1]=='\n'))en--;
        size_t c=st;while(c<en&&s[c]!=':')c++;
        if(c<en){
            size_t ne=c,vs=c+1;
            while(ne>st&&(s[ne-1]==' '||s[ne-1]=='\t'))ne--;
            while(vs<en&&(s[vs]==' '||s[vs]=='\t'))vs++;
            if(qjs_prop_eq(s+st,ne-st,low,pl)){ret=JS_NewStringLen(ctx,s+vs,en-vs);found=1;break;}
        }
    }
    if(prop)JS_FreeCString(ctx,prop);
    return found?ret:JS_NewStringLen(ctx,"",0);
}
static JSValue qjs_n_styleset(JSContext *ctx,JSValueConst t,int argc,JSValueConst *argv){
    NNode *n=qjs_node(ctx,t);if(!n)return JS_EXCEPTION;
    size_t pl=0,vl=0;const char *prop=qjs_arg_str(ctx,argc>0?argv[0]:JS_UNDEFINED,&pl);
    const char *val=qjs_arg_str(ctx,argc>1?argv[1]:JS_UNDEFINED,&vl);
    if(!val){val="";vl=0;}
    if(!pl){
        n->style=ar_copy(val,vl);
    }else if(pl<40){
        char low[40];for(size_t i=0;i<pl;i++){char c=prop[i];if(c>='A'&&c<='Z')c+=32;low[i]=c;}low[pl]=0;
        char buf[2048];size_t bl=0;
        const char *s=n->style;
        while(s&&*s){
            size_t st=0;while(s[st]&&s[st]!=';')st++;
            size_t en=st;const char *nx=s[st]==';'?s+st+1:s+st;
            while(en>0&&(s[en-1]==' '||s[en-1]=='\t'||s[en-1]=='\r'||s[en-1]=='\n'))en--;
            size_t c=0;while(c<en&&s[c]!=':')c++;
            int same=0;
            if(c<en){
                size_t ne=c;while(ne>0&&(s[ne-1]==' '||s[ne-1]=='\t'))ne--;
                same=qjs_prop_eq(s,ne,low,pl);
            }
            if(!same&&st>0&&bl+st+2<sizeof buf){
                memcpy(buf+bl,s,st);bl+=st;
                if(bl&&buf[bl-1]!=';')buf[bl++]=';';
            }
            s=nx;
        }
        if(vl>0&&bl+pl+vl+4<sizeof buf){
            memcpy(buf+bl,low,pl);bl+=pl;buf[bl++]=':';
            memcpy(buf+bl,val,vl);bl+=vl;buf[bl++]=';';
        }
        buf[bl]=0;n->style=ar_copy(buf,bl);
    }
    if(prop)JS_FreeCString(ctx,prop);
    if(val&&vl)JS_FreeCString(ctx,val);
    return JS_UNDEFINED;
}
static JSValue qjs_n_children(JSContext *ctx,JSValueConst t,int argc,JSValueConst *argv){
    int elems=argc>0&&JS_ToBool(ctx,argv[0])>0;
    NNode *n=qjs_node(ctx,t);if(!n)return JS_EXCEPTION;
    JSValue arr=JS_NewArray(ctx);if(JS_IsException(arr))return arr;
    uint32_t i=0;
    for(NNode *c=n->first;c;c=c->next){
        if(elems&&c->type!=NS_ELEM)continue;
        JS_SetPropertyUint32(ctx,arr,i++,qjs_wrap(ctx,c));
    }
    return arr;
}
static JSValue qjs_n_parent(JSContext *ctx,JSValueConst t,int argc,JSValueConst *argv){
    (void)argc;(void)argv;NNode *n=qjs_node(ctx,t);if(!n)return JS_EXCEPTION;
    if(!n->parent||n->parent->type==NS_DOC)return JS_NULL;
    return qjs_wrap(ctx,n->parent);
}
static JSValue qjs_n_next(JSContext *ctx,JSValueConst t,int argc,JSValueConst *argv){
    (void)argc;(void)argv;NNode *n=qjs_node(ctx,t);if(!n)return JS_EXCEPTION;
    return n->next?qjs_wrap(ctx,n->next):JS_NULL;
}
static JSValue qjs_n_prev(JSContext *ctx,JSValueConst t,int argc,JSValueConst *argv){
    (void)argc;(void)argv;NNode *n=qjs_node(ctx,t);if(!n)return JS_EXCEPTION;
    return n->prev?qjs_wrap(ctx,n->prev):JS_NULL;
}
static JSValue qjs_n_append(JSContext *ctx,JSValueConst t,int argc,JSValueConst *argv){
    NNode *n=qjs_node(ctx,t);if(!n)return JS_EXCEPTION;
    NNode *c=argc>0?qjs_arg_node(ctx,argv[0]):0;
    if(!c)return JS_NULL;
    h_append_child(0,n,c,0);
    return qjs_wrap(ctx,c);
}
static JSValue qjs_n_insertbefore(JSContext *ctx,JSValueConst t,int argc,JSValueConst *argv){
    NNode *n=qjs_node(ctx,t);if(!n)return JS_EXCEPTION;
    NNode *c=argc>0?qjs_arg_node(ctx,argv[0]):0;
    NNode *r=argc>1?qjs_arg_node(ctx,argv[1]):0;
    if(!c)return JS_NULL;
    h_insert_before(0,n,c,r,0);
    return qjs_wrap(ctx,c);
}
static JSValue qjs_n_removechild(JSContext *ctx,JSValueConst t,int argc,JSValueConst *argv){
    NNode *n=qjs_node(ctx,t);if(!n)return JS_EXCEPTION;
    NNode *c=argc>0?qjs_arg_node(ctx,argv[0]):0;
    if(!c)return JS_NULL;
    if(c->parent==n)ns_unlink(n,c);
    return qjs_wrap(ctx,c);
}
static JSValue qjs_n_remove(JSContext *ctx,JSValueConst t,int argc,JSValueConst *argv){
    (void)argc;(void)argv;NNode *n=qjs_node(ctx,t);if(!n)return JS_EXCEPTION;
    if(n->parent)ns_unlink(n->parent,n);
    return JS_UNDEFINED;
}

static NNode *qjs_parse_fragment(const char *html,size_t len){
    NNode *root=ns_new_node(NS_DOC);
    if(!root)return 0;
    hubbub_parser *parser=0;
    if(hubbub_parser_create("UTF-8",true,ns_hubbub_alloc,0,&parser)==HUBBUB_OK&&parser){
        ns_tree.ctx=0;hubbub_parser_optparams op;memset(&op,0,sizeof op);
        op.tree_handler=&ns_tree;hubbub_parser_setopt(parser,HUBBUB_PARSER_TREE_HANDLER,&op);
        memset(&op,0,sizeof op);op.document_node=root;hubbub_parser_setopt(parser,HUBBUB_PARSER_DOCUMENT_NODE,&op);
        memset(&op,0,sizeof op);op.enable_scripting=false;hubbub_parser_setopt(parser,HUBBUB_PARSER_ENABLE_SCRIPTING,&op);
        memset(&op,0,sizeof op);op.enable_styling=true;hubbub_parser_setopt(parser,HUBBUB_PARSER_ENABLE_STYLING,&op);
        size_t off=0;
        while(off<len){size_t cn=len-off;if(cn>8192)cn=8192;if(hubbub_parser_parse_chunk(parser,(const uint8_t*)html+off,cn)!=HUBBUB_OK)break;off+=cn;}
        if(off>=len)hubbub_parser_completed(parser);
        hubbub_parser_destroy(parser);
    }
    return root;
}
static JSValue qjs_n_sethtml(JSContext *ctx,JSValueConst t,int argc,JSValueConst *argv){
    NNode *n=qjs_node(ctx,t);if(!n)return JS_EXCEPTION;
    size_t l=0;const char *s=qjs_arg_str(ctx,argc>0?argv[0]:JS_UNDEFINED,&l);
    if(!s){if(argc>0&&!JS_IsUndefined(argv[0])&&!JS_IsNull(argv[0]))return JS_EXCEPTION;l=0;}
    if(n->type==NS_TEXT){return qjs_n_settext(ctx,t,argc,argv);}
    if(n->type==NS_ELEM||n->type==NS_DOC){
        NNode *c=n->first;
        while(c){NNode *nx=c->next;ns_unlink(n,c);c=nx;}
        if(l&&l<24000){
            NNode *frag=qjs_parse_fragment(s,l);
            if(frag){
                NNode *fc=frag->first;
                while(fc){NNode *nx=fc->next;ns_unlink(frag,fc);h_append_child(0,n,fc,0);fc=nx;}
            }
        }
    }
    if(s)JS_FreeCString(ctx,s);
    return JS_UNDEFINED;
}

// Document helpers -----------------------------------------------------------
static void qjs_byid_walk(NNode *n,const char *id,size_t il,NNode **out){
    if(*out)return;
    if(!n)return;
    if(n->type==NS_ELEM&&n->id&&lwc_string_length(n->id)==il){
        const char *s=(const char*)lwc_string_data(n->id);
        size_t i=0;while(i<il&&s[i]==id[i])i++;
        if(i==il){*out=n;return;}
    }
    for(NNode *c=n->first;c;c=c->next)qjs_byid_walk(c,id,il,out);
}
static JSValue qjs_dom_byid(JSContext *ctx,JSValueConst t,int argc,JSValueConst *argv){
    (void)t;size_t il=0;const char *id=qjs_arg_str(ctx,argc>0?argv[0]:JS_UNDEFINED,&il);
    if(!id)return JS_NULL;
    NNode *out=0;qjs_byid_walk(ns_parse.doc,id,il,&out);
    JS_FreeCString(ctx,id);
    return out?qjs_wrap(ctx,out):JS_NULL;
}
static void qjs_collect_walk(NNode *n,JSContext *ctx,JSValue arr,uint32_t *pi){
    if(!n)return;
    if(n->type==NS_ELEM)JS_SetPropertyUint32(ctx,arr,(*pi)++,qjs_wrap(ctx,n));
    for(NNode *c=n->first;c;c=c->next)qjs_collect_walk(c,ctx,arr,pi);
}
static JSValue qjs_dom_all(JSContext *ctx,JSValueConst t,int argc,JSValueConst *argv){
    (void)t;(void)argc;(void)argv;
    JSValue arr=JS_NewArray(ctx);if(JS_IsException(arr))return arr;
    uint32_t i=0;qjs_collect_walk(ns_parse.doc,ctx,arr,&i);
    return arr;
}
static JSValue qjs_dom_create(JSContext *ctx,JSValueConst t,int argc,JSValueConst *argv){
    (void)t;size_t l=0;const char *s=qjs_arg_str(ctx,argc>0?argv[0]:JS_UNDEFINED,&l);
    if(!s)return JS_NULL;
    NNode *n=qjs_new_elem(s,l);JS_FreeCString(ctx,s);
    return n?qjs_wrap(ctx,n):JS_NULL;
}
static JSValue qjs_dom_createtext(JSContext *ctx,JSValueConst t,int argc,JSValueConst *argv){
    (void)t;size_t l=0;const char *s=qjs_arg_str(ctx,argc>0?argv[0]:JS_UNDEFINED,&l);
    if(!s)return JS_NULL;
    NNode *n=qjs_new_text(s,l);JS_FreeCString(ctx,s);
    return n?qjs_wrap(ctx,n):JS_NULL;
}
static JSValue qjs_dom_write(JSContext *ctx,JSValueConst t,int argc,JSValueConst *argv){
    (void)t;size_t l=0;const char *s=qjs_arg_str(ctx,argc>0?argv[0]:JS_UNDEFINED,&l);
    if(!s)return JS_UNDEFINED;
    NNode *body=ns_body?ns_body:ns_find_tag(ns_parse.doc,"body",0);
    if(!body)body=ns_parse.doc;
    if(l&&l<24000){
        NNode *frag=qjs_parse_fragment(s,l);
        if(frag){NNode *fc=frag->first;while(fc){NNode *nx=fc->next;ns_unlink(frag,fc);h_append_child(0,body,fc,0);fc=nx;}}
    }
    JS_FreeCString(ctx,s);
    return JS_UNDEFINED;
}
static JSValue qjs_dom_title(JSContext *ctx,JSValueConst t,int argc,JSValueConst *argv){
    (void)t;(void)argc;(void)argv;
    NNode *title=ns_find_tag(ns_parse.doc,"title",0);
    char tb[128];int tl=0;memset(tb,0,sizeof tb);
    if(title)ns_title_collect(title,tb,128,&tl);
    if(!tl&&ns_parse.title_set){return JS_NewStringLen(ctx,ns_parse.title,strlen(ns_parse.title));}
    return JS_NewStringLen(ctx,tb,(size_t)(tl>0?tl:0));
}
static JSValue qjs_dom_settitle(JSContext *ctx,JSValueConst t,int argc,JSValueConst *argv){
    (void)t;size_t l=0;const char *s=qjs_arg_str(ctx,argc>0?argv[0]:JS_UNDEFINED,&l);
    if(!s)return JS_UNDEFINED;
    NNode *title=ns_find_tag(ns_parse.doc,"title",0);
    if(title){
        NNode *c=title->first;while(c){NNode *nx=c->next;ns_unlink(title,c);c=nx;}
        if(l){NNode *tn=qjs_new_text(s,l);if(tn)h_append_child(0,title,tn,0);}
    }else{
        size_t n=l<63?l:63;for(size_t i=0;i<n;i++)ns_parse.title[i]=s[i];
        ns_parse.title[n]=0;ns_parse.title_set=1;
    }
    JS_FreeCString(ctx,s);
    return JS_UNDEFINED;
}
static JSValue qjs_dom_root(JSContext *ctx,JSValueConst t,int argc,JSValueConst *argv){
    (void)t;size_t l=0;const char *s=qjs_arg_str(ctx,argc>0?argv[0]:JS_UNDEFINED,&l);
    if(!s)return JS_NULL;
    char tag[16];if(l>15)l=15;for(size_t i=0;i<l;i++){char c=s[i];if(c>='A'&&c<='Z')c+=32;tag[i]=c;}tag[l]=0;
    JS_FreeCString(ctx,s);
    NNode *n=ns_find_tag(ns_parse.doc,tag,0);
    return n?qjs_wrap(ctx,n):JS_NULL;
}

static const JSCFunctionListEntry qjs_node_funcs[]={
    JS_CFUNC_DEF("__uid",0,qjs_n_uid),
    JS_CFUNC_DEF("__type",0,qjs_n_type),
    JS_CFUNC_DEF("__tag",0,qjs_n_tag),
    JS_CFUNC_DEF("__owntext",0,qjs_n_owntext),
    JS_CFUNC_DEF("__settext",1,qjs_n_settext),
    JS_CFUNC_DEF("__getAttr",1,qjs_n_getattr),
    JS_CFUNC_DEF("__hasAttr",1,qjs_n_hasattr),
    JS_CFUNC_DEF("__setAttr",2,qjs_n_setattr),
    JS_CFUNC_DEF("__removeAttr",1,qjs_n_removeattr),
    JS_CFUNC_DEF("__styleGet",1,qjs_n_styleget),
    JS_CFUNC_DEF("__styleSet",2,qjs_n_styleset),
    JS_CFUNC_DEF("__children",1,qjs_n_children),
    JS_CFUNC_DEF("__parent",0,qjs_n_parent),
    JS_CFUNC_DEF("__next",0,qjs_n_next),
    JS_CFUNC_DEF("__prev",0,qjs_n_prev),
    JS_CFUNC_DEF("__append",1,qjs_n_append),
    JS_CFUNC_DEF("__insert",2,qjs_n_insertbefore),
    JS_CFUNC_DEF("__removeChild",1,qjs_n_removechild),
    JS_CFUNC_DEF("__remove",0,qjs_n_remove),
    JS_CFUNC_DEF("__setHtml",1,qjs_n_sethtml),
};
static const JSCFunctionListEntry qjs_dom_funcs[]={
    JS_CFUNC_DEF("byId",1,qjs_dom_byid),
    JS_CFUNC_DEF("all",0,qjs_dom_all),
    JS_CFUNC_DEF("create",1,qjs_dom_create),
    JS_CFUNC_DEF("createText",1,qjs_dom_createtext),
    JS_CFUNC_DEF("write",1,qjs_dom_write),
    JS_CFUNC_DEF("title",0,qjs_dom_title),
    JS_CFUNC_DEF("setTitle",1,qjs_dom_settitle),
    JS_CFUNC_DEF("root",1,qjs_dom_root),
};

#include "../build/qjs_prelude.inc"

static void qjs_set_exception(JSContext *ctx,const char *prefix){
    JSValue ex=JS_GetException(ctx);
    // Keep the first failure: later errors are usually fallout from it.
    if(ns_js_warn[0]){JS_FreeValue(ctx,ex);return;}
    const char *s=JS_ToCString(ctx,ex);
    if(s){
        int i=0;if(prefix)for(;prefix[i]&&i<60;i++)ns_js_warn[i]=prefix[i];
        for(int j=0;s[j]&&i<95;j++,i++)ns_js_warn[i]=s[j];
        ns_js_warn[i]=0;
        JS_FreeCString(ctx,s);
    }
    JS_FreeValue(ctx,ex);
}
static int qjs_eval_quiet(JSContext *ctx,const char *code,size_t len,const char *fname){
    JSValue r=JS_Eval(ctx,code,len,fname,JS_EVAL_TYPE_GLOBAL);
    if(JS_IsException(r)){qjs_set_exception(ctx,"脚本错误: ");return 0;}
    JS_FreeValue(ctx,r);
    return 1;
}

static int qjs_run_scripts(void){
    if(ns_script_n<=0)return 0;
    int total=ns_script_n;
    ns_js_warn[0]=0;
    JSRuntime *rt=JS_NewRuntime();
    if(!rt){wd_set_js_warning("脚本引擎初始化失败");return 0;}
    JS_SetMemoryLimit(rt,560u*1024u);
    JS_SetMaxStackSize(rt,96u*1024u);
    JSContext *ctx=JS_NewContext(rt);
    if(!ctx){JS_FreeRuntime(rt);wd_set_js_warning("脚本引擎初始化失败");return 0;}
    qjs_node_class_id=0;
    JS_NewClassID(&qjs_node_class_id);
    JSClassDef def;memset(&def,0,sizeof def);def.class_name="Node";
    if(JS_NewClass(rt,qjs_node_class_id,&def)!=0){JS_FreeContext(ctx);JS_FreeRuntime(rt);wd_set_js_warning("脚本引擎初始化失败");return 0;}
    JSValue proto=JS_NewObject(ctx);
    JS_SetPropertyFunctionList(ctx,proto,qjs_node_funcs,(int)(sizeof qjs_node_funcs/sizeof qjs_node_funcs[0]));
    JS_SetClassProto(ctx,qjs_node_class_id,proto);
    JSValue proto2=JS_GetClassProto(ctx,qjs_node_class_id);
    JSValue g=JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx,g,"__NodeProto",proto2);
    JSValue dom=JS_NewObject(ctx);
    JS_SetPropertyFunctionList(ctx,dom,qjs_dom_funcs,(int)(sizeof qjs_dom_funcs/sizeof qjs_dom_funcs[0]));
    JS_SetPropertyStr(ctx,g,"__dom",dom);
    JS_FreeValue(ctx,g);
    int ok=qjs_eval_quiet(ctx,qjs_prelude_js,strlen(qjs_prelude_js),"<prelude>");
    if(ok){
        for(int i=0;i<total;i++){
            if(!ns_scripts[i].code||!ns_scripts[i].len)continue;
            if(!qjs_eval_quiet(ctx,ns_scripts[i].code,ns_scripts[i].len,"<inline>")){
                // Keep going: one broken script should not kill the whole page.
            }
        }
        JSValue g2=JS_GetGlobalObject(ctx);
        JSValue ready=JS_GetPropertyStr(ctx,g2,"__dispatchReady");
        if(JS_IsFunction(ctx,ready)){
            JSValue r=JS_Call(ctx,ready,g2,0,0);
            if(JS_IsException(r))qjs_set_exception(ctx,"脚本错误: ");
            JS_FreeValue(ctx,r);
        }
        JS_FreeValue(ctx,ready);
        JSValue tm=JS_GetPropertyStr(ctx,g2,"__runTimers");
        if(JS_IsFunction(ctx,tm)){
            JSValue r=JS_Call(ctx,tm,g2,0,0);
            if(JS_IsException(r))qjs_set_exception(ctx,"脚本错误: ");
            JS_FreeValue(ctx,r);
        }
        JS_FreeValue(ctx,tm);
        JS_FreeValue(ctx,g2);
    }
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    return 1;
}