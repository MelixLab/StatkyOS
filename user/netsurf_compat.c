// Minimal freestanding libc layer for embedding NetSurf libcss/hubbub in Browser.
#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <errno.h>
#include <stdio.h>

int errno = 0;
FILE *stdin = 0;
FILE *stdout = 0;
FILE *stderr = 0;

// ---- tiny first-fit heap with coalescing ---------------------------------
#ifndef NS_HEAP_SIZE
#define NS_HEAP_SIZE (1536u * 1024u)
#endif
typedef struct Hdr {
    size_t size;
    int free;
    struct Hdr *next;
    struct Hdr *prev;
} Hdr;
static unsigned char ns_heap[NS_HEAP_SIZE] __attribute__((aligned(16)));
static Hdr *heap_head;
static int heap_ready;
size_t ns_malloc_live=0,ns_malloc_total=0,ns_malloc_max=0;
size_t ns_heap_used(void){size_t u=0;for(Hdr*h=heap_head;h;h=h->next)if(!h->free)u+=h->size+sizeof(Hdr);return u;}
size_t ns_heap_free(void){size_t u=0;for(Hdr*h=heap_head;h;h=h->next)if(h->free)u+=h->size;return u;}
static void heap_init(void){
    heap_head=(Hdr*)ns_heap;
    heap_head->size=NS_HEAP_SIZE-sizeof(Hdr);
    heap_head->free=1;
    heap_head->next=0;heap_head->prev=0;
    heap_ready=1;
}
static size_t al(size_t n){return (n+15u)&~(size_t)15u;}
void *malloc(size_t size){
    if(!heap_ready)heap_init();
    if(size==0)size=1;
    size=al(size);
    for(Hdr *h=heap_head;h;h=h->next){
        if(h->free && h->size>=size){
            if(h->size>=size+sizeof(Hdr)+32){
                Hdr *n=(Hdr*)((unsigned char*)(h+1)+size);
                n->size=h->size-size-sizeof(Hdr);
                n->free=1;
                n->next=h->next;n->prev=h;
                if(n->next)n->next->prev=n;
                h->next=n;h->size=size;
            }
            h->free=0;ns_malloc_live++;ns_malloc_total+=size;if(size>ns_malloc_max)ns_malloc_max=size;
            return (void*)(h+1);
        }
    }
    return 0;
}
void free(void *ptr){
    if(!ptr)return;
    Hdr *h=((Hdr*)ptr)-1;
    if(!h->free){h->free=1;if(ns_malloc_live)ns_malloc_live--;}
    if(h->next && h->next->free){
        h->size+=sizeof(Hdr)+h->next->size;
        h->next=h->next->next;
        if(h->next)h->next->prev=h;
    }
    if(h->prev && h->prev->free){
        h->prev->size+=sizeof(Hdr)+h->size;
        h->prev->next=h->next;
        if(h->next)h->next->prev=h->prev;
    }
}
void *calloc(size_t n,size_t size){
    if(n && size>((size_t)-1)/n)return 0;
    size_t total=n*size;
    void *p=malloc(total);
    if(p)memset(p,0,total);
    return p;
}
void *realloc(void *ptr,size_t size){
    if(!ptr)return malloc(size);
    if(size==0){free(ptr);return 0;}
    Hdr *h=((Hdr*)ptr)-1;
    size_t old=h->size;
    size=al(size);
    if(old>=size)return ptr; // shrinking needs no move; keep the block as-is
    void *np=malloc(size);
    if(!np)return 0;
    memcpy(np,ptr,old);
    free(ptr);
    return np;
}
size_t malloc_usable_size(const void *ptr){
    if(!ptr)return 0;
    const Hdr *h=((const Hdr*)ptr)-1;
    return h->size;
}

// ---- memory / string ------------------------------------------------------
void *memcpy(void *d,const void *s,size_t n){unsigned char *a=d;const unsigned char *b=s;while(n--)*a++=*b++;return d;}
void *memmove(void *d,const void *s,size_t n){
    unsigned char *a=d;const unsigned char *b=s;
    if(a<b){while(n--)*a++=*b++;}else{a+=n;b+=n;while(n--)*--a=*--b;}
    return d;
}
void *memset(void *d,int c,size_t n){unsigned char *a=d;while(n--)*a++=(unsigned char)c;return d;}
int memcmp(const void *a,const void *b,size_t n){const unsigned char *x=a,*y=b;while(n--){if(*x!=*y)return *x-*y;x++;y++;}return 0;}
void *memchr(const void *s,int c,size_t n){const unsigned char *p=s;while(n--){if(*p==(unsigned char)c)return (void*)p;p++;}return 0;}
size_t strlen(const char *s){size_t n=0;while(s[n])n++;return n;}
int strcmp(const char *a,const char *b){while(*a && *a==*b){a++;b++;}return (unsigned char)*a-(unsigned char)*b;}
int strncmp(const char *a,const char *b,size_t n){while(n && *a && *a==*b){a++;b++;n--;}return n?(unsigned char)*a-(unsigned char)*b:0;}
char *strcpy(char *d,const char *s){char *r=d;while((*d++=*s++)){}return r;}
char *strncpy(char *d,const char *s,size_t n){char *r=d;while(n && *s){*d++=*s++;n--;}while(n--)*d++=0;return r;}
char *strcat(char *d,const char *s){char *r=d;while(*d)d++;while((*d++=*s++)){}return r;}
char *strncat(char *d,const char *s,size_t n){char *r=d;while(*d)d++;while(n-- && *s)*d++=*s++;*d=0;return r;}
char *strchr(const char *s,int c){for(;;s++){if(*s==(char)c)return (char*)s;if(!*s)return 0;}}
char *strrchr(const char *s,int c){const char *r=0;for(;;s++){if(*s==(char)c)r=s;if(!*s)return (char*)r;}}
char *strstr(const char *h,const char *n){if(!*n)return (char*)h;for(;*h;h++){const char *a=h,*b=n;while(*a && *b && *a==*b){a++;b++;}if(!*b)return (char*)h;}return 0;}
size_t strspn(const char *s,const char *a){size_t n=0;for(;s[n];n++){const char *p=a;int ok=0;while(*p)if(*p++==s[n]){ok=1;break;}if(!ok)break;}return n;}
size_t strcspn(const char *s,const char *r){size_t n=0;for(;s[n];n++){const char *p=r;while(*p)if(*p++==s[n])return n;}return n;}
char *strpbrk(const char *s,const char *a){for(;*s;s++){const char *p=a;while(*p)if(*p++==*s)return (char*)s;}return 0;}
char *strdup(const char *s){size_t n=strlen(s)+1;char *d=malloc(n);if(d)memcpy(d,s,n);return d;}
char *strerror(int e){(void)e;return "error";}
int strcasecmp(const char *a,const char *b){for(;;a++,b++){int x=tolower((unsigned char)*a),y=tolower((unsigned char)*b);if(x!=y||!x)return x-y;}}
int strncasecmp(const char *a,const char *b,size_t n){while(n--){int x=tolower((unsigned char)*a),y=tolower((unsigned char)*b);if(x!=y||!x)return x-y;a++;b++;}return 0;}
void bzero(void *s,size_t n){memset(s,0,n);}

// ---- ctype ---------------------------------------------------------------
int isspace(int c){return c==' '||c=='\t'||c=='\n'||c=='\r'||c=='\f'||c=='\v';}
int isdigit(int c){return c>='0'&&c<='9';}
int isupper(int c){return c>='A'&&c<='Z';}
int islower(int c){return c>='a'&&c<='z';}
int isalpha(int c){return isupper(c)||islower(c);}
int isalnum(int c){return isalpha(c)||isdigit(c);}
int isxdigit(int c){return isdigit(c)||(c>='a'&&c<='f')||(c>='A'&&c<='F');}
int isprint(int c){return c>=32&&c<127;}
int isgraph(int c){return c>32&&c<127;}
int ispunct(int c){return isgraph(c)&&!isalnum(c);}
int iscntrl(int c){return c<32||c==127;}
int toupper(int c){return islower(c)?c-32:c;}
int tolower(int c){return isupper(c)?c+32:c;}

// ---- misc ----------------------------------------------------------------
int abs(int x){return x<0?-x:x;}
void abort(void){for(;;)__asm__ volatile("pause");}
void exit(int c){(void)c;abort();}
char *getenv(const char *n){(void)n;return 0;}
int atoi(const char *s){int v=0,neg=0;while(isspace((unsigned char)*s))s++;if(*s=='-'){neg=1;s++;}else if(*s=='+')s++;while(isdigit((unsigned char)*s)){v=v*10+(*s-'0');s++;}return neg?-v:v;}
long strtol(const char *s,char **end,int base){
    const char *p=s;while(isspace((unsigned char)*p))p++;
    int neg=0;if(*p=='-'){neg=1;p++;}else if(*p=='+')p++;
    if(base==0){if(p[0]=='0'&&(p[1]=='x'||p[1]=='X')){base=16;p+=2;}else base=10;}
    long v=0;int any=0;
    for(;;p++){int c=(unsigned char)*p,d;
        if(c>='0'&&c<='9')d=c-'0';else if(c>='a'&&c<='z')d=c-'a'+10;else if(c>='A'&&c<='Z')d=c-'A'+10;else break;
        if(d>=base)break;v=v*base+d;any=1;}
    if(end)*end=(char*)(any?p:s);
    return neg?-v:v;
}
unsigned long strtoul(const char *s,char **end,int base){return (unsigned long)strtol(s,end,base);}
long long strtoll(const char *s,char **end,int base){return (long long)strtol(s,end,base);}
unsigned long long strtoull(const char *s,char **end,int base){return (unsigned long long)strtol(s,end,base);}
static void swap_bytes(unsigned char *a,unsigned char *b,size_t n){while(n--){unsigned char t=*a;*a++=*b;*b++=t;}}
void qsort(void *base,size_t n,size_t size,int (*cmp)(const void *,const void *)){
    unsigned char *b=base;
    for(size_t i=1;i<n;i++){
        size_t j=i;
        while(j>0 && cmp(b+(j-1)*size,b+j*size)>0){swap_bytes(b+(j-1)*size,b+j*size,size);j--;}
    }
}
void *bsearch(const void *key,const void *base,size_t n,size_t size,int (*cmp)(const void *,const void *)){
    const unsigned char *b=base;
    size_t lo=0,hi=n;
    while(lo<hi){size_t mid=(lo+hi)/2;int c=cmp(key,b+mid*size);if(c==0)return (void*)(b+mid*size);if(c<0)hi=mid;else lo=mid+1;}
    return 0;
}

// ---- stdio: compact printf for QuickJS diagnostics/DOM glue ---------------
typedef struct { char *buf; size_t cap,pos; } Out;
static void o_ch(Out *o,char c){
    if(o->buf && o->cap && o->pos+1<o->cap)o->buf[o->pos]=c;
    o->pos++;
}
static void o_pad(Out *o,char c,int n){while(n-->0)o_ch(o,c);}
static void o_strn(Out *o,const char *s,size_t n){for(size_t i=0;i<n;i++)o_ch(o,s[i]);}
static int fmt_ull(char *tmp,unsigned long long v,unsigned base,int upper){
    const char *dig=upper?"0123456789ABCDEF":"0123456789abcdef";
    int n=0;
    if(!v){tmp[n++]='0';return n;}
    while(v){tmp[n++]=dig[v%base];v/=base;}
    for(int i=0;i<n/2;i++){char t=tmp[i];tmp[i]=tmp[n-1-i];tmp[n-1-i]=t;}
    return n;
}
static void o_num(Out *o,unsigned long long v,int neg,unsigned base,int upper,int width,int zero,int left,char plus){
    char tmp[32];int n=fmt_ull(tmp,v,base,upper);
    int pre=neg?1:(plus?1:0);
    if(!left){
        if(zero){if(neg)o_ch(o,'-');else if(plus)o_ch(o,plus);o_pad(o,'0',width-n-pre);}
        else{o_pad(o,' ',width-n-pre);if(neg)o_ch(o,'-');else if(plus)o_ch(o,plus);}
        o_strn(o,tmp,(size_t)n);
    }else{
        if(neg)o_ch(o,'-');else if(plus)o_ch(o,plus);
        o_strn(o,tmp,(size_t)n);o_pad(o,' ',width-n-pre);
    }
}
static void o_double(Out *o,double v,int prec,int width,int zero,int left){
    if(v!=v){o_strn(o,"nan",3);return;}
    if(v>1e308){o_strn(o,"inf",3);return;}
    if(v<-1e308){o_strn(o,"-inf",4);return;}
    char tmp[64];int n=0;
    if(v<0){o_ch(o,'-');v=-v;}
    if(prec<0)prec=6;if(prec>9)prec=9;
    unsigned long long ip=(unsigned long long)v;
    int p=0;double f=v-(double)ip;
    if(ip==0)tmp[p++]='0';else{char rr[32];int rn=0;while(ip){rr[rn++]=(char)('0'+ip%10);ip/=10;}while(rn)tmp[p++]=rr[--rn];}
    if(prec){tmp[p++]='.';for(int i=0;i<prec;i++){f*=10.0;int d=(int)f;if(d>9)d=9;tmp[p++]=(char)('0'+d);f-=d;}}
    n=p;(void)width;(void)zero;(void)left;o_strn(o,tmp,(size_t)n);
}
int vsnprintf(char *buf,size_t cap,const char *fmt,va_list ap){
    Out o={buf,cap,0};
    for(;fmt&&*fmt;fmt++){
        if(*fmt!='%'){o_ch(&o,*fmt);continue;}
        fmt++;
        if(*fmt=='%'){o_ch(&o,'%');continue;}
        int left=0,zero=0,plus=0,width=0,prec=-1;
        for(;;fmt++){
            if(*fmt=='-')left=1;else if(*fmt=='0')zero=1;else if(*fmt=='+')plus=1;
            else if(*fmt==' '||*fmt=='#'||*fmt=='\''){}
            else break;
        }
        if(*fmt=='*'){width=va_arg(ap,int);if(width<0){left=1;width=-width;}fmt++;}
        else while(*fmt>='0'&&*fmt<='9'){width=width*10+(*fmt-'0');fmt++;}
        if(*fmt=='.'){
            fmt++;prec=0;
            if(*fmt=='*'){prec=va_arg(ap,int);fmt++;}
            else while(*fmt>='0'&&*fmt<='9'){prec=prec*10+(*fmt-'0');fmt++;}
        }
        int lng=0;
        if(*fmt=='l'){lng=1;fmt++;if(*fmt=='l'){lng=2;fmt++;}}
        else if(*fmt=='z'){lng=2;fmt++;}
        else if(*fmt=='h'){fmt++;if(*fmt=='h')fmt++;}
        else if(*fmt=='j'||*fmt=='t'){fmt++;}
        char sp=*fmt;if(!sp)break;fmt++;
        if(sp=='d'||sp=='i'){
            long long v=lng?va_arg(ap,long long):(long long)va_arg(ap,int);
            int neg=v<0;unsigned long long u=neg?(unsigned long long)(-(v+1))+1:(unsigned long long)v;
            o_num(&o,u,neg,10,0,width,zero,left,plus?'+':0);
        }else if(sp=='u'||sp=='x'||sp=='X'||sp=='o'){
            unsigned long long v=lng?va_arg(ap,unsigned long long):(unsigned long long)va_arg(ap,unsigned int);
            o_num(&o,v,0,sp=='o'?8:sp=='u'?10:16,sp=='X',width,zero,left,0);
        }else if(sp=='p'){
            unsigned long long v=(unsigned long long)(uintptr_t)va_arg(ap,void*);
            o_strn(&o,"0x",2);o_num(&o,v,0,16,0,width?width-2:0,0,left,0);
        }else if(sp=='s'){
            const char *s=va_arg(ap,const char*);if(!s)s="(null)";
            size_t n=strlen(s);if(prec>=0&&(size_t)prec<n)n=(size_t)prec;
            if(!left)o_pad(&o,' ',width-(int)n);
            o_strn(&o,s,n);
            if(left)o_pad(&o,' ',width-(int)n);
        }else if(sp=='c'){
            char c=(char)va_arg(ap,int);
            if(!left)o_pad(&o,' ',width-1);o_ch(&o,c);if(left)o_pad(&o,' ',width-1);
        }else if(sp=='f'||sp=='F'||sp=='g'||sp=='G'||sp=='e'||sp=='E'){
            double v=va_arg(ap,double);o_double(&o,v,prec,width,zero,left);
        }else{
            o_ch(&o,'%');o_ch(&o,sp);
        }
    }
    if(buf&&cap)buf[o.pos<cap?o.pos:cap-1]=0;
    return (int)o.pos;
}
int snprintf(char *buf,size_t n,const char *fmt,...){va_list ap;va_start(ap,fmt);int r=vsnprintf(buf,n,fmt,ap);va_end(ap);return r;}
int sprintf(char *buf,const char *fmt,...){va_list ap;va_start(ap,fmt);int r=vsnprintf(buf,0x7fffffff,fmt,ap);va_end(ap);return r;}
int printf(const char *fmt,...){return 0;}
int fprintf(FILE *f,const char *fmt,...){return 0;}
int puts(const char *s){return 0;}
int putchar(int c){return c;}
int fputc(int c,FILE *f){return c;}
size_t fwrite(const void *ptr,size_t size,size_t n,FILE *f){return n;}
int fflush(FILE *f){return 0;}