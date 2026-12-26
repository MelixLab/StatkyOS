// Statky Browser - the trusted Browser host on top of StatkyOS WebDeck.
// Each tab owns one WebDeck View rendered by the StatkyWeb lightweight backend.
// External http/https pages prefer a compatible backend when one is installed;
// this build has no Chromium backend or HTTP client yet, so it shows an
// explicit compatibility page instead of pretending to render remote pages.
#include "ui.h"
#include "webdeck.h"

enum { W=840,H=476,TAB_H=36,BAR_H=38,VIEW_Y=74,VIEW_BOT=454,VIEW_H=VIEW_BOT-VIEW_Y };
enum { MAX_TABS=4, HIST_MAX=8, SCROLL_STEP=44 };
static u32 *const surface=(void*)PKGSURF;

typedef struct {
    char url[180],title[64];
    char hist[HIST_MAX][180];
    int histN,histPos,scroll;
    WdPage page;
} Tab;
static Tab tabs[MAX_TABS];
static int tabN=1,active=0;
static int editing=1,addrFresh=1,addrN=0;
static char addr[180];
static int compatibleFirst=1;
typedef struct { char host[64]; } SiteRule;
static SiteRule rules[4];
static int ruleN=0;
static Stats st;
static FsReq fr;

static int slen(const char *s){int n=0;while(s && s[n])n++;return n;}
static int lower(int c){return c>='A'&&c<='Z'?c+32:c;}
static int ceq(const char *a,const char *b){
    while(*a && *b){if(lower((unsigned char)*a)!=lower((unsigned char)*b))return 0;a++;b++;}
    return !*a && !*b;
}
static void scpy(char *d,int max,const char *s){
    int n=0;if(s)for(;s[n] && n<max-1;n++)d[n]=s[n];d[n]=0;
}
static void scat(char *d,int max,int *n,const char *s){
    if(!s)return;
    for(int i=0;s[i] && *n<max-1;i++)d[(*n)++]=s[i];
    d[*n]=0;
}
static int sw(const char *s,const char *prefix){
    for(int i=0;prefix[i];i++)if(s[i]!=prefix[i])return 0;
    return 1;
}
static void host_of(const char *url,char *out,int max){
    const char *p=url;while(*p && *p!=':')p++;
    if(*p==':'){p++;while(*p=='/')p++;}
    int n=0;while(*p && *p!='/' && *p!=':' && *p!='?' && *p!='#' && n<max-1)out[n++]=*p++;
    out[n]=0;
    for(int i=0;out[i];i++)out[i]=(char)lower((unsigned char)out[i]);
}
static int has_rule(const char *host){
    for(int i=0;i<ruleN;i++)if(ceq(rules[i].host,host))return 1;
    return 0;
}
static void add_rule(const char *host){
    if(!host[0] || has_rule(host) || ruleN>=4)return;
    scpy(rules[ruleN++].host,64,host);
}
static int is_local_url(const char *url){return sw(url,"statky://") || sw(url,"file://");}

// ---- page builders --------------------------------------------------------
static void wd_page_title(Tab *t,const char *title){
    scpy(t->page.title,64,title);
}
static void build_home(Tab *t){
    WdPage *p=&t->page;
    wd_reset(p,"新标签页");
    wd_add_rect(p,24,22,792,132,16,0x0b57d0);
    wd_add_text(p,52,42,"Statky WebDeck",WHITE,3);
    wd_add_text(p,52,88,"StatkyOS 系统级 Web 运行时 · StatkyWeb 轻量内核",0xe8f0fe,1);
    wd_add_text(p,52,116,"Host / View / Backend 分层 · 外部程序可嵌入",0xd2e3fc,0);
    struct { const char *title,*desc,*href; } cards[4]={
        {"设置与兼容策略","外部网页优先兼容后端，查看回退规则","statky://settings"},
        {"本地 HTML 示例","通过 StatkyFS 读取 /System/Docs/demo.html","file:///C:/System/Docs/demo.html"},
        {"下载管理","WebDeck Host 统一管理下载任务","statky://downloads"},
        {"关于 WebDeck","Host / View / Backend 与内核边界","statky://about"}
    };
    for(int i=0;i<4;i++){
        int x=24+(i&1)*396,y=174+(i>>1)*112;
        wd_add_rect(p,x,y,372,98,12,0xf4f7fb);
        wd_add_rect(p,x,y+14,4,28,2,0x0b57d0);
        wd_add_text(p,x+20,y+13,cards[i].title,INK,1);
        wd_add_text(p,x+20,y+46,cards[i].desc,0x5f6368,0);
        wd_add_link_rect(p,x,y,372,98,cards[i].href);
    }
    wd_add_text(p,24,412,"策略：兼容后端优先 · 自研内核负责系统与本地页面 · 不启用远程渲染",0x5f6368,0);
    p->contentH=452;
}
static void build_settings(Tab *t){
    char h[4096];int n=0;h[0]=0;
    scat(h,sizeof h,&n,"<h1>WebDeck 设置</h1>");
    scat(h,sizeof h,&n,"<p>外部网页策略：");
    scat(h,sizeof h,&n,compatibleFirst?"兼容后端优先（推荐）":"自研 StatkyWeb 内核优先");
    scat(h,sizeof h,&n,"</p><p>StatkyWeb 是当前内置的轻量渲染内核，负责 statky:// 系统页面和本地 HTML。Chromium 兼容后端尚未接入，因此 http/https 外部网页会显示兼容性提示，而不会被错误地交给轻量内核硬渲染。</p>");
    scat(h,sizeof h,&n,"<p><a href=\"statky://action/policy\">切换外部网页策略</a></p>");
    scat(h,sizeof h,&n,"<h2>站点规则</h2>");
    if(ruleN){
        scat(h,sizeof h,&n,"<ul>");
        for(int i=0;i<ruleN;i++){
            scat(h,sizeof h,&n,"<li>");
            scat(h,sizeof h,&n,rules[i].host);
            scat(h,sizeof h,&n," → 固定使用 StatkyWeb</li>");
        }
        scat(h,sizeof h,&n,"</ul>");
    }else{
        scat(h,sizeof h,&n,"<p>暂无站点规则。可在外部网页的兼容提示页把站点固定到 StatkyWeb。</p>");
    }
    scat(h,sizeof h,&n,"<p><a href=\"statky://action/clear-rules\">清除站点规则</a> · <a href=\"statky://home\">返回主页</a></p>");
    scat(h,sizeof h,&n,"<h2>内核边界</h2><p>WebDeck 不进入内核。内核只提供窗口表面、输入事件、共享内存与权限；Host 负责 View 生命周期、导航、下载和站点规则；渲染后端可插拔，后续可接入兼容后端。</p>");
    wd_reset(&t->page,"WebDeck 设置");
    wd_render_html(&t->page,h);
    wd_page_title(t,"WebDeck 设置");
}
static void build_downloads(Tab *t){
    static const char *h=
        "<h1>下载管理</h1>"
        "<p>下载由 WebDeck Host 统一管理，而不是交给某个网页或渲染后端。</p>"
        "<p>当前版本尚未接入下载任务队列。后续实现将包含：</p>"
        "<ul><li>下载任务与进度条</li><li>保存位置与文件名确认</li><li>从下载项直接打开本地文件</li></ul>"
        "<p><a href=\"statky://home\">返回主页</a> · <a href=\"statky://settings\">WebDeck 设置</a></p>";
    wd_reset(&t->page,"下载管理");
    wd_render_html(&t->page,h);
    wd_page_title(t,"下载管理");
}
static void build_about(Tab *t){
    static const char *h=
        "<h1>关于 StatkyOS WebDeck</h1>"
        "<p>WebDeck 是 StatkyOS 的系统级 Web 运行时，定位类似 Windows 的 WebView2：既服务系统界面和本地页面，也向外部程序提供嵌入与调用接口。</p>"
        "<h2>分层</h2>"
        "<ul><li>内核地基：窗口表面、输入路由、共享内存、权限</li>"
        "<li>WebDeck Host：View 生命周期、导航、下载、站点规则</li>"
        "<li>可插拔 Backend：StatkyWeb 轻量内核 / 兼容后端</li></ul>"
        "<h2>当前构建</h2>"
        "<p>StatkyWeb 0.1 轻量内核 · 单个标签页对应一个独立 WebDeck View · 不启用 L3 远程渲染。</p>"
        "<p><a href=\"statky://home\">返回主页</a> · <a href=\"file:///C:/System/Docs/demo.html\">打开本地 HTML 示例</a></p>";
    wd_reset(&t->page,"关于 WebDeck");
    wd_render_html(&t->page,h);
    wd_page_title(t,"关于 WebDeck");
}
static void build_notice(Tab *t,const char *title,const char *body){
    char h[4096];int n=0;h[0]=0;
    scat(h,sizeof h,&n,"<h1>");
    scat(h,sizeof h,&n,title);
    scat(h,sizeof h,&n,"</h1>");
    scat(h,sizeof h,&n,body);
    wd_reset(&t->page,title);
    wd_render_html(&t->page,h);
    wd_page_title(t,title);
}
static void build_external(Tab *t){
    char host[64];host_of(t->url,host,sizeof host);
    int rule=has_rule(host);
    char h[4096];int n=0;h[0]=0;
    scat(h,sizeof h,&n,"<h1>外部网页需要兼容后端</h1><p>目标地址：");
    scat(h,sizeof h,&n,t->url);
    scat(h,sizeof h,&n,"</p>");
    if(rule){
        scat(h,sizeof h,&n,"<p>此站点已固定使用 StatkyWeb。但当前构建不包含 HTTP 客户端，无法从网络获取页面内容；请先安装或接入网络传输与兼容后端。</p>");
    }else{
        scat(h,sizeof h,&n,"<p>当前策略为兼容后端优先。Chromium 兼容层尚未移植到 StatkyOS，因此外部网页暂时无法直接渲染；StatkyWeb 仅负责系统页面和本地 HTML，不会把不兼容的网页硬塞进轻量内核。</p>");
    }
    scat(h,sizeof h,&n,"<h2>接下来</h2><ul>");
    scat(h,sizeof h,&n,"<li><a href=\"statky://settings\">查看 WebDeck 兼容策略</a></li>");
    if(!rule && host[0])scat(h,sizeof h,&n,"<li><a href=\"statky://action/fix-site\">将此站点固定到 StatkyWeb</a></li>");
    scat(h,sizeof h,&n,"<li><a href=\"statky://home\">返回主页</a></li></ul>");
    wd_reset(&t->page,"外部网页");
    wd_render_html(&t->page,h);
    wd_page_title(t,"需要兼容后端");
}
// ---- local file:// loader -------------------------------------------------
static int resolve_node(int vol,const char *path,int *inode){
    int node=0;const char *p=path;while(*p=='/')p++;
    while(*p){
        char comp[28];int n=0;
        while(*p && *p!='/' && n<27)comp[n++]=*p++;
        comp[n]=0;while(*p=='/')p++;
        if(!comp[0])continue;
        fr.vol=(unsigned)vol;fr.parent=(unsigned)node;fr.count=0;fr.result=0;
        if(call(FSTABLE,(u32)&fr) || fr.result<0)return -1;
        int found=-1;
        for(int i=0;i<(int)fr.count;i++)if(ceq(fr.entries[i].name,comp)){found=(int)fr.entries[i].inode;break;}
        if(found<0)return -1;node=found;
    }
    *inode=node;return 0;
}
static char local_html[4000];
static int load_local_file(Tab *t,const char *url){
    const char *p=url+8; // after "file:///"
    int vol=0;
    if(p[0] && p[1]==':'){
        vol=lower((unsigned char)p[0])=='d'?1:0;p+=2;
    }
    if(*p=='/')p++;
    int inode=0;
    if(resolve_node(vol,p,&inode)<0)return -1;
    fr.vol=(unsigned)vol;fr.inode=(unsigned)inode;fr.size=0;fr.result=0;
    if(call(FSREAD,(u32)&fr) || fr.result<0)return -1;
    int n=fr.result;if(n>3998)n=3998;
    for(int i=0;i<n;i++)local_html[i]=fr.data[i];
    local_html[n]=0;
    wd_reset(&t->page,"本地页面");
    wd_render_html(&t->page,local_html);
    if(t->page.title[0])wd_page_title(t,t->page.title);
    else{
        const char *name=p;for(const char *q=p;*q;q++)if(*q=='/')name=q+1;
        scpy(t->page.title,64,name);
    }
    return 0;
}
// ---- URL handling ---------------------------------------------------------
static void normalize(const char *in,char *out,int max){
    while(*in==' ' || *in=='\t')in++;
    int n=0;while(in[n] && in[n]!=' ' && in[n]!='\t' && n<max-1){out[n]=in[n];n++;}
    while(n>0 && out[n-1]==' ')n--;
    out[n]=0;
    if(!n)return;
    if(sw(out,"statky://statky://")){
        char tmp[180];scpy(tmp,sizeof tmp,out+9);scpy(out,max,tmp);
    }
    if(sw(out,"statky://") || sw(out,"file://") || sw(out,"http://") || sw(out,"https://"))return;
    if(ceq(out,"home") || ceq(out,"settings") || ceq(out,"downloads") || ceq(out,"about")){
        char tmp[180];scpy(tmp,sizeof tmp,out);
        int k=0;scpy(out,max,"statky://");k=slen(out);scat(out,max,&k,tmp);return;
    }
    int hasdot=0;for(int i=0;out[i];i++)if(out[i]=='.')hasdot=1;
    if(hasdot){
        char tmp[180];scpy(tmp,sizeof tmp,out);
        scpy(out,max,"https://");int k=slen(out);scat(out,max,&k,tmp);
    }else{
        char tmp[180];scpy(tmp,sizeof tmp,out);
        scpy(out,max,"statky://");int k=slen(out);scat(out,max,&k,tmp);
    }
}
static void load_inner(Tab *t);
static void load_url(Tab *t,const char *raw,int push){
    char url[180];normalize(raw,url,sizeof url);
    if(!url[0])return;
    if(sw(url,"statky://action/")){
        if(sw(url+16,"policy")){
            compatibleFirst=!compatibleFirst;
            load_url(t,"statky://settings",0);return;
        }
        if(ceq(url+16,"clear-rules")){
            ruleN=0;load_url(t,"statky://settings",0);return;
        }
        if(sw(url+16,"fix-site")){
            char host[64];host_of(t->url,host,sizeof host);
            if(host[0])add_rule(host);
            load_url(t,t->url,0);return;
        }
        load_url(t,"statky://home",0);return;
    }
    if(push){
        if(t->histPos>=0 && ceq(t->hist[t->histPos],url)){}
        else{
            if(t->histPos+1<t->histN)t->histN=t->histPos+1;
            if(t->histN>=HIST_MAX){
                for(int i=0;i<HIST_MAX-1;i++)scpy(t->hist[i],180,t->hist[i+1]);
                t->histN=HIST_MAX-1;
            }
            scpy(t->hist[t->histN++],180,url);
            t->histPos=t->histN-1;
        }
    }
    scpy(t->url,180,url);
    t->scroll=0;
    load_inner(t);
}
static void load_inner(Tab *t){
    if(!t->url[0] || ceq(t->url,"statky://home")){build_home(t);return;}
    if(ceq(t->url,"statky://settings")){build_settings(t);return;}
    if(ceq(t->url,"statky://downloads")){build_downloads(t);return;}
    if(ceq(t->url,"statky://about")){build_about(t);return;}
    if(sw(t->url,"statky://")){
        build_notice(t,"无法打开系统页面",
            "<p>未知的 statky:// 地址。系统页面只由 StatkyWeb 渲染。</p>"
            "<p><a href=\"statky://home\">返回主页</a></p>");
        scpy(t->page.title,64,"无法打开");
        return;
    }
    if(sw(t->url,"file:///")){
        if(load_local_file(t,t->url)==0)return;
        build_notice(t,"无法读取本地文件",
            "<p>文件不存在、不可读，或路径超出 4 KiB 单次读取限制。</p>"
            "<p><a href=\"statky://home\">返回主页</a> · <a href=\"file:///C:/System/Docs/demo.html\">打开示例页面</a></p>");
        scpy(t->page.title,64,"读取失败");
        return;
    }
    if(sw(t->url,"http://") || sw(t->url,"https://")){
        build_external(t);return;
    }
    build_notice(t,"无法打开地址",
        "<p>不支持的协议或地址格式。</p><p><a href=\"statky://home\">返回主页</a></p>");
}
static void goto_tab(Tab *t,const char *raw){
    editing=0;addrFresh=0;
    load_url(t,raw,1);
    scpy(addr,sizeof addr,t->url);
    addrN=slen(addr);
}
static void tab_home(Tab *t){
    scpy(t->hist[0],180,"statky://home");t->histN=1;t->histPos=0;
    scpy(t->url,180,"statky://home");
    t->scroll=0;build_home(t);
}
static void back(Tab *t){
    if(t->histPos<=0)return;
    t->histPos--;scpy(t->url,180,t->hist[t->histPos]);t->scroll=0;load_inner(t);
    scpy(addr,sizeof addr,t->url);addrN=slen(addr);editing=0;
}
static void forward(Tab *t){
    if(t->histPos+1>=t->histN)return;
    t->histPos++;scpy(t->url,180,t->hist[t->histPos]);t->scroll=0;load_inner(t);
    scpy(addr,sizeof addr,t->url);addrN=slen(addr);editing=0;
}
static void reload(Tab *t){t->scroll=0;load_inner(t);}

// ---- drawing --------------------------------------------------------------
static void fit_text(char *dst,int max,const char *src,int maxW,int size,int tail){
    if(wd_measure(src,size)<=maxW){scpy(dst,max,src);return;}
    char tmp[220];scpy(tmp,sizeof tmp,src);
    int n=slen(tmp),start=0;
    if(!tail){
        while(n>1 && wd_measure(tmp,size)>maxW-18){n--;tmp[n]=0;}
        scpy(dst,max,tmp);int k=slen(dst);if(max-k>4)scat(dst,max,&k,"...");
    }else{
        while(start<n && wd_measure(tmp+start,size)>maxW-18)start++;
        scpy(dst,max,"...");int k=slen(dst);if(k<max-1)scat(dst,max,&k,tmp+start);
    }
}
static int badge_kind(Tab *t){
    if(is_local_url(t->url))return 0;
    char host[64];host_of(t->url,host,sizeof host);
    if(has_rule(host))return 1;
    return 2;
}
static const char *badge_text(Tab *t){
    int k=badge_kind(t);
    return k==0?"StatkyWeb":k==1?"StatkyWeb 规则":"兼容缺失";
}
static u32 badge_bg(Tab *t){int k=badge_kind(t);return k==0?0xe6f4ea:k==1?0xfef7e0:0xfce8e6;}
static u32 badge_fg(Tab *t){int k=badge_kind(t);return k==0?0x137333:k==1?0xb06000:0xc5221f;}
static u32 dot_color(Tab *t){int k=badge_kind(t);return k==0?0x188038:k==1?0xf9ab00:0xd93025;}

static void draw_tabs(void){
    box(0,0,W,H,0,0xf7f8fa);
    box(0,0,W,TAB_H,0,0xe3e9f0);
    for(int i=0;i<tabN;i++){
        int x=6+i*172,y=6,w=164,h=30;
        int act=i==active;
        box(x,y,w,h,8,act?0xffffff:0xd7e0ea);
        box(x+8,y+10,8,8,4,dot_color(&tabs[i]));
        char title[64];fit_text(title,sizeof title,tabs[i].page.title[0]?tabs[i].page.title:"新标签页",126,0,0);
        label(x+22,y+6,title,act?INK:0x4a5563,0);
        // Close glyph drawn as two thin strokes.
        int cx=x+w-16,cy=y+9;
        line(cx,cy,cx+9,cy+9,act?0x5f6368:0x6b7684);
        line(cx+9,cy,cx,cy+9,act?0x5f6368:0x6b7684);
    }
    int nx=6+tabN*172;
    if(tabN<MAX_TABS){
        box(nx,8,28,26,7,0xffffff);
        box(nx+13,14,2,14,1,0x4a5563);box(nx+7,20,14,2,1,0x4a5563);
    }
    const char *brand="Statky WebDeck";
    int bw=wd_measure(brand,0);
    label(W-bw-14,10,brand,0x52606f,0);
    box(0,TAB_H,W,1,0,0xd7dde5);
}
static void draw_toolbar(Tab *t){
    box(0,TAB_H,W,BAR_H,0,0xffffff);
    u32 nav=t->histPos>0?0x3c4653:0xb8c0c9;
    nav_icon(6,41,0,nav);
    nav_icon(46,41,1,t->histPos+1<t->histN?0x3c4653:0xb8c0c9);
    nav_icon(86,41,2,0x3c4653);
    // Address bar.
    int ax=128,ay=42,aw=704,ah=26;
    if(editing)box(ax-1,ay-1,aw+2,ah+2,14,0x0b57d0);
    box(ax,ay,aw,ah,13,editing?0xffffff:0xf1f3f6);
    int bw=wd_measure(badge_text(t),0)+16;
    box(ax+5,ay+3,bw,20,10,badge_bg(t));
    label(ax+13,ay+5,badge_text(t),badge_fg(t),0);
    int tx=ax+5+bw+8,tw=ax+aw-tx-10;
    char shown[200];
    if(editing){
        if(addrFresh)fit_text(shown,sizeof shown,t->url,tw-6,0,1);
        else fit_text(shown,sizeof shown,addr,tw-6,0,1);
    }else fit_text(shown,sizeof shown,t->url,tw-6,0,1);
    label(tx,ay+4,shown,editing?INK:0x30343a,0);
    if(editing){int cw=wd_measure(shown,0);box(tx+cw+2,ay+5,2,16,0,0x0b57d0);}
    box(0,TAB_H+BAR_H,W,1,0,0xdfe4ea);
}
static void draw_page(Tab *t){
    box(0,VIEW_Y,W,VIEW_BOT-VIEW_Y,0,WHITE);
    int maxScroll=t->page.contentH>VIEW_H?t->page.contentH-VIEW_H:0;
    if(t->scroll>maxScroll)t->scroll=maxScroll;
    if(t->scroll<0)t->scroll=0;
    clip_to(surface,0,VIEW_Y,W,VIEW_BOT,W,H);
    box(0,VIEW_Y,W,VIEW_BOT-VIEW_Y,0,WHITE);
    wd_draw(&t->page,VIEW_Y,VIEW_H,t->scroll);
    set_clip(surface,0,0,0,0,0);
    if(maxScroll>0){
        int sx=W-10,sy=VIEW_Y+4,sh=VIEW_H-8;
        box(sx,sy,6,sh,3,0xeef1f4);
        int th=sh*VIEW_H/t->page.contentH;if(th<28)th=28;
        int ty=sy+(sh-th)*(maxScroll-t->scroll)/(maxScroll);
        if(t->scroll==0)ty=sy;
        box(sx,ty,6,th,3,0x9aa4af);
    }
    box(0,VIEW_BOT-1,W,1,0,0xdfe4ea);
}
static void draw_status(Tab *t){
    box(0,VIEW_BOT,W,H-VIEW_BOT,0,0xf3f5f7);
    label(12,VIEW_BOT+4,"WebDeck Host · 每个标签页一个独立 View",0x5f6368,0);
    const char *s=badge_kind(t)==0?"StatkyWeb 轻量内核":badge_kind(t)==1?"站点规则：StatkyWeb":"外部网页：兼容后端未接入";
    int ww=wd_measure(s,0);
    label(W-ww-12,VIEW_BOT+4,s,badge_fg(t),0);
}
static void paint(void){
    Tab *t=&tabs[active];
    draw_tabs();
    draw_toolbar(t);
    draw_page(t);
    draw_status(t);
}

// ---- input ----------------------------------------------------------------
static void start_edit(const char *seed){
    editing=1;addrFresh=1;scpy(addr,sizeof addr,seed?seed:"");addrN=slen(addr);
}
static int in_rect(int x,int y,int rx,int ry,int rw,int rh){return hit(x,y,rx,ry,rw,rh);}
static void click_at(int x,int y){
    Tab *t=&tabs[active];
    if(in_rect(x,y,128,42,704,26)){
        start_edit(t->url);
        return;
    }
    editing=0;
    if(y<TAB_H){
        for(int i=0;i<tabN;i++){
            int tx=6+i*172;
            if(in_rect(x,y,tx,6,164,30)){
                if(x>=tx+144 && tabN>1){
                    for(int k=i;k<tabN-1;k++)tabs[k]=tabs[k+1];
                    tabN--;
                    if(active>=tabN)active=tabN-1;
                    if(i<active)active--;
                }else{
                    active=i;scpy(addr,sizeof addr,t->url);addrN=slen(addr);
                }
                return;
            }
        }
        if(x>=6+tabN*172 && x<6+tabN*172+28 && y>=8 && y<=34 && tabN<MAX_TABS){
            Tab *nt=&tabs[tabN];
            memset(nt,0,sizeof *nt);
            tab_home(nt);tabN++;active=tabN-1;
            start_edit("");
            return;
        }
        return;
    }
    if(y>=TAB_H && y<TAB_H+BAR_H){
        if(in_rect(x,y,4,38,36,32)){back(t);return;}
        if(in_rect(x,y,44,38,36,32)){forward(t);return;}
        if(in_rect(x,y,84,38,36,32)){reload(t);return;}
        return;
    }
    if(y>=VIEW_Y && y<VIEW_BOT){
        const char *href=wd_hit_link(&t->page,x,y,VIEW_Y,t->scroll);
        if(href){
            char target[180];scpy(target,sizeof target,href);
            // Avoid navigating into the page pool while load_url resets it.
            goto_tab(t,target);
        }
    }
}
static void key_input(unsigned e){
    Tab *t=&tabs[active];
    if(editing){
        int c=(int)(e&0xffff);
        if(c==10 || c==13){
            if(addrFresh && !addrN)scpy(addr,sizeof addr,t->url);
            editing=0;addrFresh=0;
            goto_tab(t,addr);
            return;
        }
        if(c==27){editing=0;addrFresh=0;return;}
        if(c==8 || c==127){
            if(addrFresh){addrN=0;addr[0]=0;addrFresh=0;}
            else if(addrN>0)addrN--;
            addr[addrN]=0;return;
        }
        if(c>=32 && c<127 && addrN<(int)sizeof addr-2){
            if(addrFresh){addrN=0;addr[0]=0;addrFresh=0;}
            addr[addrN++]=(char)c;addr[addrN]=0;
        }
        return;
    }
    int c=(int)(e&0xffff);
    if(c=='/'){start_edit("");return;}
}
static void handle_event(unsigned e){
    Tab *t=&tabs[active];
    if(e&WHEEL){
        int d=(e&WHEEL_UP)?1:-1;
        t->scroll+=d*SCROLL_STEP;
        int mx=t->page.contentH>VIEW_H?t->page.contentH-VIEW_H:0;
        t->scroll=clamp(t->scroll,0,mx);
        return;
    }
    if(e&CLICK){click_at((int)(e&4095),(int)((e>>12)&4095));return;}
    key_input(e);
}

void app(void){
    if(create_window("Statky 浏览器",W,H,4))return;
    target(surface,W,H);
    call(QUERY,(u32)&st);
    memset(tabs,0,sizeof tabs);
    tab_home(&tabs[0]);
    tabN=1;active=0;
    scpy(addr,sizeof addr,tabs[0].url);addrN=slen(addr);
    editing=1;addrFresh=1;
    for(;;){
        call(QUERY,(u32)&st);
        for(unsigned e;(e=call(EVENT,0));)handle_event(e);
        paint();
        call(COMMIT,(u32)surface);
        call(WAIT,0);
    }
}