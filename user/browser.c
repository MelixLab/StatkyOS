// Statky Browser - the trusted Browser host on top of StatkyOS WebDeck.
// Each tab owns one WebDeck View rendered by the StatkyWeb lightweight backend.
// External http/https pages prefer a compatible backend when one is installed;
// this build has no Chromium backend or HTTP client yet, so it shows an
// explicit compatibility page instead of pretending to render remote pages.
#include "ui.h"
#include "webdeck.h"

enum { W=840,H=476,TAB_H=36,BAR_H=38,VIEW_Y=74,VIEW_BOT=H,VIEW_H=VIEW_BOT-VIEW_Y };
enum { SV_ACCENT=0x0067C0,SV_TEXT=0x1B1B1B,SV_SUB=0x5C5C5C,SV_LINE=0xDFE5EE,SV_MICA=0xE9EFF7,SV_SURF=0xFFFFFF };
enum { MAX_TABS=4, TAB_W=152, TAB_STEP=160, HIST_MAX=8, SCROLL_STEP=48 };
enum { TAB_OPEN_MS=14, TAB_CLOSE_MS=12, PAGE_ANIM_MS=16, RING_ANIM_MS=10, SCROLLBAR_FADE=24 };
static u32 *const surface=(void*)PKGSURF;

typedef struct {
    char url[180],title[64];
    char hist[HIST_MAX][180];
    int histN,histPos,scroll,scrollTarget;
    unsigned bornAt,animAt,scrollAt;
    int hasOpen;
    unsigned openVol,openInode;
    char openName[28];
    WdPage page;
} Tab;
static Tab tabs[MAX_TABS];
static int tabN=1,active=0;
static int editing=1,addrFresh=1,addrN=0;
static unsigned editAt=0;
static int closing=-1;
static unsigned closingAt=0;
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
static const char *doc_css=
    "<style>"
    "body{background:#F4F7FB;color:#1B1B1B;font-size:15px;}"
    ".card{background:#FFFFFF;border:1px solid #E1E7EF;border-radius:10px;padding:18px 22px;margin:12px auto;max-width:720px;}"
    "h1{font-size:30px;margin:8px 0 6px;}"
    "h2{font-size:22px;margin:12px 0 4px;}"
    "p{margin:6px 0;}"
    ".muted{color:#5C5C5C;font-size:14px;}"
    ".accent{color:#0067C0;font-weight:bold;}"
    "a{color:#0067C0;}"
    "ul{padding-left:24px;margin:4px 0 8px;}"
    "li{margin-bottom:4px;}"
    "</style>";
static void build_home(Tab *t){
    WdPage *p=&t->page;
    wd_reset(p,"新标签页");
    p->bgColor=0xF4F7FB;
    // Fluent search pill
    wd_add_rect(p,120,34,600,46,23,0xD9E1EC);
    wd_add_rect(p,121,35,598,44,22,0xFFFFFF);
    wd_add_libicon(p,144,45,23,24,0x5C6B7A);
    wd_add_text(p,176,49,"在 Web 上搜索，或输入网址",0x6B7280,1);
    wd_add_link_rect(p,120,34,600,46,"statky://action/focus-address");
    wd_add_text(p,40,108,"快捷访问",0x4B5563,0);
    struct { const char *title,*desc,*href; int icon; u32 tint; } cards[4]={
        {"StatkyOS WebDeck","设置与外部网页策略","statky://settings",8,0xE8F2FC},
        {"本地 HTML 示例","通过 StatkyFS 读取","file:///C:/System/Docs/demo.html",5,0xE9F7EF},
        {"下载管理","下载任务队列","statky://downloads",6,0xFFF4E1},
        {"关于 WebDeck","运行时与内核边界","statky://about",21,0xF1ECFB}
    };
    for(int i=0;i<4;i++){
        int x=40+i*194,y=136,w=178,h=126;
        wd_add_rect(p,x,y,w,h,10,0xDDE5EE);
        wd_add_rect(p,x+1,y+1,w-2,h-2,9,0xFFFFFF);
        wd_add_rect(p,x+16,y+16,40,40,10,cards[i].tint);
        wd_add_icon(p,x+24,y+24,cards[i].icon,24);
        wd_add_text(p,x+16,y+68,cards[i].title,SV_TEXT,1);
        wd_add_text(p,x+16,y+94,cards[i].desc,0x6B7280,0);
        wd_add_link_rect(p,x,y,w,h,cards[i].href);
    }
    const char *foot="StatkyOS WebDeck 0.2 · Sun Valley · HTML / CSS / JS";
    int fw=wd_measure(foot,0);
    wd_add_text(p,(W-fw)/2,330,foot,0x8A94A6,0);
    p->contentH=372;
}
static void build_settings(Tab *t){
    char h[3000];int n=0;h[0]=0;
    scat(h,sizeof h,&n,doc_css);
    scat(h,sizeof h,&n,"<div class=\"card\"><h1>StatkyOS WebDeck 设置</h1>");
    scat(h,sizeof h,&n,"<p class=\"muted\">Sun Valley 设计语言 · StatkyOS WebDeck 0.2</p>");
    scat(h,sizeof h,&n,"<p>外部网页策略：<b>");
    scat(h,sizeof h,&n,compatibleFirst?"兼容后端优先（推荐）":"自研 StatkyOS WebDeck 内核优先");
    scat(h,sizeof h,&n,"</b></p>");
    scat(h,sizeof h,&n,"<p>当前构建尚未接入 Chromium 兼容层与 HTTP 传输。打开外部地址时，浏览器会在窗口内显示与 Chromium 风格一致的本地错误页，任务栏和窗口框架保持不变。</p>");
    scat(h,sizeof h,&n,"<p><a href=\"statky://action/policy\">切换外部网页策略</a> · <a href=\"statky://home\">返回新标签页</a></p></div>");
    scat(h,sizeof h,&n,"<div class=\"card\"><h2>站点规则</h2>");
    if(ruleN){
        scat(h,sizeof h,&n,"<p class=\"muted\">以下站点已固定由 StatkyOS WebDeck 处理：</p><ul>");
        for(int i=0;i<ruleN;i++){
            scat(h,sizeof h,&n,"<li><b>");
            scat(h,sizeof h,&n,rules[i].host);
            scat(h,sizeof h,&n,"</b> <span class=\"muted\">固定使用 StatkyOS WebDeck</span></li>");
        }
        scat(h,sizeof h,&n,"</ul>");
    }else{
        scat(h,sizeof h,&n,"<p class=\"muted\">暂无站点规则。可在外部网页的错误页中把站点固定到 StatkyOS WebDeck。</p>");
    }
    scat(h,sizeof h,&n,"<p><a href=\"statky://action/clear-rules\">清除站点规则</a></p></div>");
    scat(h,sizeof h,&n,"<div class=\"card\"><h2>渲染与脚本能力</h2>");
    scat(h,sizeof h,&n,"<ul><li>HTML：标题、段落、div/section、列表、链接、图片占位、引用、代码、span/b/strong 等</li>");
    scat(h,sizeof h,&n,"<li>CSS：元素/类/ID 选择器，颜色、背景、边框、圆角、内外边距、最大宽度、对齐、字号与行距</li>");
    scat(h,sizeof h,&n,"<li>JavaScript：document.title、document.write、getElementById 的 innerHTML/textContent（加载期）</li></ul></div>");
    wd_reset(&t->page,"StatkyOS WebDeck 设置");
    wd_render_html(&t->page,h);
    if(t->page.title[0])wd_page_title(t,t->page.title);
    wd_page_title(t,"StatkyOS WebDeck 设置");
}
static void build_downloads(Tab *t){
    char h[1600];int n=0;h[0]=0;
    scat(h,sizeof h,&n,doc_css);
    scat(h,sizeof h,&n,"<div class=\"card\"><h1>下载管理</h1>");
    scat(h,sizeof h,&n,"<p class=\"muted\">由 StatkyOS WebDeck Host 统一管理的下载中心</p>");
    scat(h,sizeof h,&n,"<p>当前版本尚未接入实际下载任务队列。后续将提供：</p>");
    scat(h,sizeof h,&n,"<ul><li>下载任务与实时进度</li><li>保存位置与文件名确认</li><li>从下载项直接打开本地文件</li></ul>");
    scat(h,sizeof h,&n,"<p><a href=\"statky://home\">返回新标签页</a> · <a href=\"statky://settings\">StatkyOS WebDeck 设置</a></p></div>");
    wd_reset(&t->page,"下载管理");
    wd_render_html(&t->page,h);
    wd_page_title(t,"下载管理");
}
static void build_about(Tab *t){
    char h[2600];int n=0;h[0]=0;
    scat(h,sizeof h,&n,doc_css);
    scat(h,sizeof h,&n,"<div class=\"card\"><h1>关于 StatkyOS WebDeck</h1>");
    scat(h,sizeof h,&n,"<p class=\"muted\">StatkyOS 系统级 Web 运行时 · Sun Valley 界面语言</p>");
    scat(h,sizeof h,&n,"<p>StatkyOS WebDeck 的定位类似 Windows 的 WebView2：既服务系统界面和本地页面，也向外部程序提供嵌入与调用接口。</p>");
    scat(h,sizeof h,&n,"<h2>分层架构</h2><ul><li><b>内核地基</b>：窗口表面、输入路由、共享内存、权限</li>");
    scat(h,sizeof h,&n,"<li><b>StatkyOS WebDeck Host</b>：View 生命周期、导航、站点规则与错误页</li>");
    scat(h,sizeof h,&n,"<li><b>可插拔 Backend</b>：StatkyOS WebDeck 轻量渲染器 / 兼容后端</li></ul>");
    scat(h,sizeof h,&n,"<h2>当前构建</h2><p>StatkyOS WebDeck 0.2 · 单个标签页对应一个独立 WebDeck View · 不启用远程渲染。</p>");
    scat(h,sizeof h,&n,"<p><a href=\"statky://home\">返回新标签页</a> · <a href=\"file:///C:/System/Docs/demo.html\">打开本地 HTML 示例</a></p></div>");
    wd_reset(&t->page,"关于 WebDeck");
    wd_render_html(&t->page,h);
    wd_page_title(t,"关于 WebDeck");
}
static void build_notice(Tab *t,const char *title,const char *body){
    char h[3000];int n=0;h[0]=0;
    scat(h,sizeof h,&n,doc_css);
    scat(h,sizeof h,&n,"<div class=\"card\"><h1>");
    scat(h,sizeof h,&n,title);
    scat(h,sizeof h,&n,"</h1>");
    scat(h,sizeof h,&n,body);
    scat(h,sizeof h,&n,"</div>");
    wd_reset(&t->page,title);
    wd_render_html(&t->page,h);
    wd_page_title(t,title);
}
// Chromium-style local error page, drawn inside the browser content area only.
// Resolve a hostname through the network service (NetSvc) and return its IPv4
// address, or 0 when resolution failed. Runs only while loading a page.
static unsigned resolve_host(const char *host){
    if(!host || !host[0])return 0;
    NetReq rq;
    rq.op=NET_OP_DNS;rq.ip=0;rq.result=0;rq.value=0;
    int i=0;
    for(;i<27 && host[i];i++)rq.text[i]=host[i];
    for(;i<28;i++)rq.text[i]=0;
    if(call(NETREQ,(u32)&rq)!=0)return 0;
    unsigned start=st.uptime;
    for(;;){
        call(QUERY,(u32)&st);
        NetReq rep;
        if(call(NETPOLL,(u32)&rep)==1)return rep.result?rep.value:0;
        if(st.uptime-start>4000)return 0;
        call(WAIT,1);
    }
}
static void build_external(Tab *t){
    char host[64];host_of(t->url,host,sizeof host);
    WdPage *p=&t->page;
    wd_reset(p,"无法访问此网站");
    p->bgColor=0xF7F8FA;
    int bx=214,by=44;
    // Fluent sad document icon
    wd_add_rect(p,bx,by,64,80,10,0xCBD5E2);
    wd_add_rect(p,bx+1,by+1,62,78,9,0xE9EFF6);
    wd_add_rect(p,bx+41,by+2,19,19,5,0xD5DEEA);
    wd_add_rect(p,bx+12,by+22,26,4,2,0xC7D1DF);
    wd_add_rect(p,bx+12,by+33,16,4,2,0xC7D1DF);
    wd_add_rect(p,bx+20,by+48,6,6,3,0x7A8798);
    wd_add_rect(p,bx+38,by+48,6,6,3,0x7A8798);
    wd_add_rect(p,bx+24,by+63,9,3,1,0x7A8798);
    wd_add_rect(p,bx+31,by+61,9,3,1,0x7A8798);
    wd_add_text(p,bx,by+104,"无法访问此网站",SV_TEXT,3);
    int offline=!st.netPresent || !st.netLink;
    char msg[200];int n=0;msg[0]=0;
    if(offline){
        scat(msg,sizeof msg,&n,"未连接到互联网，无法加载 ");
        scat(msg,sizeof msg,&n,host[0]?host:t->url);
        scat(msg,sizeof msg,&n,"。");
        wd_add_text(p,bx,by+156,msg,0x3C4043,1);
        wd_add_text(p,bx,by+190,"ERR_INTERNET_DISCONNECTED",SV_SUB,0);
    }else{
        unsigned ip=resolve_host(host);
        if(ip){
            scat(msg,sizeof msg,&n,"已解析 ");
            scat(msg,sizeof msg,&n,host);
            scat(msg,sizeof msg,&n," 的服务器 IP 地址 ");
            char num[20];int k=0;
            for(int sh=24;sh>=0;sh-=8){
                unsigned v=(ip>>sh)&255;
                if(v>=100)num[k++]=(char)('0'+v/100);
                if(v>=10)num[k++]=(char)('0'+(v/10)%10);
                num[k++]=(char)('0'+v%10);
                if(sh)num[k++]='.';
            }
            num[k]=0;
            for(int q=0;q<=k;q++)msg[n++]=num[q];
            scat(msg,sizeof msg,&n,"，但当前构建尚未接入 HTTP 传输。");
            wd_add_text(p,bx,by+156,msg,0x3C4043,1);
            wd_add_text(p,bx,by+190,"ERR_HTTP_BACKEND_UNAVAILABLE",SV_SUB,0);
        }else{
            scat(msg,sizeof msg,&n,"找不到 ");
            scat(msg,sizeof msg,&n,host[0]?host:t->url);
            scat(msg,sizeof msg,&n," 的服务器 IP 地址。");
            wd_add_text(p,bx,by+156,msg,0x3C4043,1);
            wd_add_text(p,bx,by+190,"ERR_NAME_NOT_RESOLVED",SV_SUB,0);
        }
    }
    wd_add_text(p,bx,by+220,"请检查网络连接、代理服务器和防火墙设置后重试。",SV_SUB,0);
    wd_add_rect(p,bx,by+258,116,36,6,SV_ACCENT);
    wd_add_text(p,bx+28,by+266,"重新加载",0xFFFFFF,1);
    wd_add_link_rect(p,bx,by+258,116,36,"statky://action/reload");
    wd_add_text(p,bx,by+318,"StatkyOS WebDeck 本地错误页 · 仅在浏览器窗口内显示",0x8A94A6,0);
    scpy(p->title,64,"无法访问此网站");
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
static int show_local_html(Tab *t,const char *name){
    wd_reset(&t->page,"本地页面");
    wd_render_html(&t->page,local_html);
    if(t->page.title[0])wd_page_title(t,t->page.title);
    else scpy(t->page.title,64,name);
    return 0;
}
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
    const char *name=p;for(const char *q=p;*q;q++)if(*q=='/')name=q+1;
    return show_local_html(t,name);
}
static int load_open_file(Tab *t){
    fr.vol=t->openVol;fr.inode=t->openInode;fr.size=0;fr.result=0;
    if(call(FSREAD,(u32)&fr) || fr.result<0)return -1;
    int n=fr.result;if(n>3998)n=3998;
    for(int i=0;i<n;i++)local_html[i]=fr.data[i];
    local_html[n]=0;
    return show_local_html(t,t->openName);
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
static void start_edit(const char *seed);
static void load_url(Tab *t,const char *raw,int push){
    char url[180];normalize(raw,url,sizeof url);
    if(!url[0])return;
    t->hasOpen=0;
    if(sw(url,"statky://action/")){
        if(ceq(url+16,"reload")){t->scroll=0;t->scrollTarget=0;t->scrollAt=st.uptime;load_inner(t);return;}
        if(ceq(url+16,"focus-address")){start_edit("");return;}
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
    t->scroll=0;t->scrollTarget=0;t->scrollAt=st.uptime;
    load_inner(t);
}
static void load_inner(Tab *t){
    t->animAt=st.uptime;
    if(t->hasOpen){
        if(load_open_file(t)==0)return;
        build_notice(t,"无法读取本地文件",
            "<p>文件不存在、不可读，或路径超出 4 KiB 单次读取限制。</p>"
            "<p><a href=\"statky://home\">返回主页</a></p>");
        scpy(t->page.title,64,"读取失败");
        return;
    }
    if(!t->url[0] || ceq(t->url,"statky://home")){build_home(t);return;}
    if(ceq(t->url,"statky://settings")){build_settings(t);return;}
    if(ceq(t->url,"statky://downloads")){build_downloads(t);return;}
    if(ceq(t->url,"statky://about")){build_about(t);return;}
    if(sw(t->url,"statky://")){
        build_notice(t,"无法打开系统页面",
            "<p>未知的 statky:// 地址。系统页面只由 StatkyOS WebDeck 渲染。</p>"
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
    t->scroll=0;t->scrollTarget=0;t->scrollAt=st.uptime;
    t->bornAt=st.uptime;t->animAt=st.uptime;build_home(t);
}
static void back(Tab *t){
    if(t->histPos<=0)return;
    t->hasOpen=0;
    t->histPos--;scpy(t->url,180,t->hist[t->histPos]);
    t->scroll=0;t->scrollTarget=0;t->scrollAt=st.uptime;load_inner(t);
    scpy(addr,sizeof addr,t->url);addrN=slen(addr);editing=0;
}
static void forward(Tab *t){
    if(t->histPos+1>=t->histN)return;
    t->hasOpen=0;
    t->histPos++;scpy(t->url,180,t->hist[t->histPos]);
    t->scroll=0;t->scrollTarget=0;t->scrollAt=st.uptime;load_inner(t);
    scpy(addr,sizeof addr,t->url);addrN=slen(addr);editing=0;
}
static void reload(Tab *t){t->scroll=0;t->scrollTarget=0;t->scrollAt=st.uptime;load_inner(t);}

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
    if(k==0)return "StatkyOS WebDeck";
    if(k==1)return "站点规则";
    return (!st.netPresent || !st.netLink)?"离线":"无法访问";
}
static u32 badge_bg(Tab *t){int k=badge_kind(t);return k==0?0xE7F3EC:k==1?0xFFF3D9:0xFDEBE9;}
static u32 badge_fg(Tab *t){int k=badge_kind(t);return k==0?0x107C41:k==1?0x8A5300:0xC42B1C;}
static u32 dot_color(Tab *t){int k=badge_kind(t);return k==0?SV_ACCENT:k==1?0xB06A00:k==2&&(st.netPresent&&st.netLink)?0xC42B1C:0x8A94A6;}

static int ease_out(int t,int d){
    if(t<0)t=0;if(t>d)t=d;
    int v=256-t*256/d;
    return 256-v*v*v/65536;
}
static int ease_io(int t,int d){
    if(t<0)t=0;if(t>d)t=d;
    int u=t*256/d;
    return u*u*(768-2*u)/65536;
}
static int tab_width(int i){
    if(i==closing){
        int e=ease_io((int)(st.uptime-closingAt),TAB_CLOSE_MS);
        return TAB_W-TAB_W*e/256;
    }
    int e=ease_out((int)(st.uptime-tabs[i].bornAt),TAB_OPEN_MS);
    return 14+(TAB_W-14)*e/256;
}
static int tab_left(int idx){
    int x=4;
    for(int i=0;i<idx;i++)x+=tab_width(i)+8;
    return x;
}
// Each tab carries the icon of the page it shows instead of one shared dot:
// Fluent 3D globe for the new-tab/external page, gear for settings, chip for
// downloads and a document for local/about pages.
static int tab_icon_id(Tab *t){
    if(ceq(t->url,"statky://settings"))return 8;
    if(ceq(t->url,"statky://downloads"))return 6;
    if(ceq(t->url,"statky://about"))return 5;
    if(sw(t->url,"file:///"))return 5;
    return 21;
}
static void draw_tabs(void){
    box(0,0,W,H,0,0xF8FAFD);
    // Edge-style immersive tab strip: it occupies the window's title-bar row
    // (DWM gives the browser no separate system caption), with the window
    // controls drawn at the right end of the same strip.
    box(0,0,W,TAB_H,0,SV_MICA);
    int x=4;
    for(int i=0;i<tabN;i++){
        int w=tab_width(i),y=4,h=TAB_H-y;
        if(w<2){x+=w+8;continue;}
        int act=i==active;
        if(act && w>26){
            // Fluent/Chromium tab: rounded top corners, square bottom corners
            // flowing straight into the white toolbar below.
            box(x,y,w,h+12,10,SV_SURF);
            box(x,y+h-10,w,10+12,0,SV_SURF);
        }else if(act){
            box(x,y,w,h+12,4,SV_SURF);
        }else if(w>28){
            box(x+w+3,y+11,1,h-20,0,0xD5DEEA);
        }
        if(w>66){
            icon(x+10,y+6,tab_icon_id(&tabs[i]),20);
            char title[64];fit_text(title,sizeof title,tabs[i].page.title[0]?tabs[i].page.title:"新标签页",w-58,0,0);
            label(x+34,y+8,title,act?SV_TEXT:0x4A5563,0);
        }
        if(i!=closing && w>42){
            int cx=x+w-18,cy=y+11;
            line(cx,cy,cx+8,cy+8,act?0x5F6368:0x6B7684);
            line(cx+8,cy,cx,cy+8,act?0x5F6368:0x6B7684);
        }
        x+=w+8;
    }
    if(tabN<MAX_TABS && closing<0){
        int nx=x;
        box(nx,5,28,26,7,0xDCE6F2);
        box(nx+13,11,2,14,1,0x3B4655);box(nx+7,17,14,2,1,0x3B4655);
    }
    // Minimise and close stay inside the right 92px, the same hit zones DWM
    // maps to the compositor's window controls.
    box(W-86,TAB_H/2-1,12,2,1,0x3B4655);
    {int qx=W-25,qy=TAB_H/2;
     for(int j=-5;j<=5;j++){dot(qx+j,qy+j,0x3B4655);dot(qx+j,qy-j,0x3B4655);}}
}
static void draw_toolbar(Tab *t){
    box(0,TAB_H,W,BAR_H,0,SV_SURF);
    u32 nav=t->histPos>0?0x2F3B48:0xB4BEC9;
    nav_icon(8,42,0,nav);
    nav_icon(48,42,1,t->histPos+1<t->histN?0x2F3B48:0xB4BEC9);
    nav_icon(88,42,2,0x2F3B48);
    int ax=126,ay=41,aw=702,ah=28;
    if(editing){
        int e=ease_out((int)(st.uptime-editAt),RING_ANIM_MS);
        u32 ring=mix(0xA9C6E8,SV_ACCENT,e);
        box(ax-2,ay-2,aw+4,ah+4,15,ring);
        box(ax,ay,aw,ah,13,SV_SURF);
    }else{
        box(ax,ay,aw,ah,14,0xDCE3EC);
        box(ax+1,ay+1,aw-2,ah-2,13,0xF3F6FA);
    }
    int bw=wd_measure(badge_text(t),0)+16;
    box(ax+7,ay+4,bw,20,10,badge_bg(t));
    label(ax+15,ay+7,badge_text(t),badge_fg(t),0);
    int tx=ax+7+bw+7,tw=ax+aw-tx-12;
    char shown[200];
    if(editing){
        if(addrFresh)fit_text(shown,sizeof shown,t->url,tw-6,0,1);
        else fit_text(shown,sizeof shown,addr,tw-6,0,1);
    }else fit_text(shown,sizeof shown,t->url,tw-6,0,1);
    label(tx,ay+6,shown,editing?SV_TEXT:0x2B2B2B,0);
    if(editing){int cw=wd_measure(shown,0);box(tx+cw+2,ay+7,2,14,0,SV_ACCENT);}
    box(0,TAB_H+BAR_H-1,W,1,0,0xE1E6EE);
}
static int max_scroll(Tab *t){
    return t->page.contentH>VIEW_H?t->page.contentH-VIEW_H:0;
}
// Smooth scrolling: the wheel changes a target and the active tab eases toward
// it each frame (50 fps animation timer) instead of jumping 48 px per notch.
static int step_scroll(Tab *t){
    int m=max_scroll(t);
    if(t->scrollTarget>m)t->scrollTarget=m;
    if(t->scrollTarget<0)t->scrollTarget=0;
    if(t->scroll>m)t->scroll=m;
    if(t->scroll<0)t->scroll=0;
    if(t->scroll==t->scrollTarget)return 0;
    int diff=t->scrollTarget-t->scroll;
    int step=diff*96/256;
    if(step==0)step=diff>0?1:-1;
    if((diff>0 && step>=diff) || (diff<0 && step<=diff))t->scroll=t->scrollTarget;
    else t->scroll+=step;
    return 1;
}
static void draw_page(Tab *t){
    int maxScroll=max_scroll(t);
    if(t->scroll>maxScroll)t->scroll=maxScroll;
    if(t->scroll<0)t->scroll=0;
    box(0,VIEW_Y,W,VIEW_BOT-VIEW_Y,0,t->page.bgColor);
    clip_to(surface,0,VIEW_Y,W,VIEW_BOT,W,H);
    box(0,VIEW_Y,W,VIEW_BOT-VIEW_Y,0,t->page.bgColor);
    int pe=ease_out((int)(st.uptime-t->animAt),PAGE_ANIM_MS);
    int poff=(256-pe)*16/256;
    wd_draw(&t->page,VIEW_Y+poff,VIEW_H,t->scroll);
    set_clip(surface,0,0,0,0,0);
    if(maxScroll>0){
        unsigned age=st.uptime-t->scrollAt;
        int alpha=256;
        if(t->scroll==t->scrollTarget){
            if(age>=SCROLLBAR_FADE)alpha=0;
            else alpha=256*(int)(SCROLLBAR_FADE-age)/SCROLLBAR_FADE;
        }
        if(alpha>0){
            int sx=W-9,sy=VIEW_Y+6,sh=VIEW_H-12;
            int th=sh*VIEW_H/t->page.contentH;if(th<30)th=30;
            int ty=sy+(sh-th)*(maxScroll-t->scroll)/(maxScroll);
            if(t->scroll==0)ty=sy;
            box(sx,ty,6,th,3,mix(t->page.bgColor,0x93A0B1,alpha));
        }
    }
}
static void paint(void){
    Tab *t=&tabs[active];
    draw_tabs();
    draw_toolbar(t);
    draw_page(t);
}

// ---- input ----------------------------------------------------------------
static void start_edit(const char *seed){
    editing=1;addrFresh=1;editAt=st.uptime;scpy(addr,sizeof addr,seed?seed:"");addrN=slen(addr);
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
        if(closing>=0)return;
        int tx=4;
        for(int i=0;i<tabN;i++){
            int tw=tab_width(i);
            if(in_rect(x,y,tx,4,tw,32)){
                if(x>=tx+tw-20 && tabN>1){
                    closing=i;closingAt=st.uptime;
                }else{
                    active=i;scpy(addr,sizeof addr,tabs[i].url);addrN=slen(addr);
                    tabs[i].animAt=st.uptime;
                }
                return;
            }
            tx+=tw+8;
        }
        if(x>=tx && x<tx+28 && y>=5 && y<=31 && tabN<MAX_TABS){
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
static void finish_closing(void){
    if(closing<0 || st.uptime-closingAt < TAB_CLOSE_MS)return;
    int i=closing;closing=-1;
    for(int k=i;k<tabN-1;k++)tabs[k]=tabs[k+1];
    tabN--;
    if(active>=tabN)active=tabN-1;
    if(i<active)active--;
    scpy(addr,sizeof addr,tabs[active].url);addrN=slen(addr);
    tabs[active].animAt=st.uptime;
}
static void handle_event(unsigned e){
    Tab *t=&tabs[active];
    if(e&WHEEL){
        int d=(e&WHEEL_UP)?1:-1;
        t->scrollTarget+=d*SCROLL_STEP;
        int mx=max_scroll(t);
        t->scrollTarget=clamp(t->scrollTarget,0,mx);
        t->scrollAt=st.uptime;
        return;
    }
    if(e&CLICK){click_at((int)(e&4095),(int)((e>>12)&4095));return;}
    key_input(e);
}

static void open_from_manager(const OpenReq *o){
    int reuse=ceq(tabs[active].url,"statky://home") && !tabs[active].hasOpen;
    int idx;
    if(reuse)idx=active;
    else if(tabN<MAX_TABS)idx=tabN++;
    else idx=active;
    closing=-1;
    Tab *t=&tabs[idx];
    memset(t,0,sizeof *t);
    t->hasOpen=1;t->openVol=o->vol;t->openInode=o->inode;
    scpy(t->openName,sizeof t->openName,o->name);
    char url[180];int n=0;
    scpy(url,sizeof url,"file:///");
    n=slen(url);scat(url,sizeof url,&n,o->vol==1?"D:/":"C:/");
    scat(url,sizeof url,&n,o->name);
    scpy(t->url,180,url);
    scpy(t->hist[0],180,url);t->histN=1;t->histPos=0;
    scpy(addr,sizeof addr,url);addrN=slen(addr);
    t->bornAt=st.uptime;t->animAt=st.uptime;t->scrollAt=st.uptime;
    load_inner(t);
    active=idx;editing=0;addrFresh=0;
}
static int frame_needed(void){
    if(closing>=0)return 1;
    for(int i=0;i<tabN;i++){
        if(st.uptime-tabs[i].bornAt<TAB_OPEN_MS)return 1;
    }
    Tab *t=&tabs[active];
    if(st.uptime-t->animAt<PAGE_ANIM_MS)return 1;
    if(editing && st.uptime-editAt<RING_ANIM_MS)return 1;
    if(t->scroll!=t->scrollTarget)return 1;
    if(max_scroll(t)>0 && st.uptime-t->scrollAt<SCROLLBAR_FADE)return 1;
    return 0;
}

void app(void){
    if(create_window("StatkyOS WebDeck",W,H,21))return;
    target(surface,W,H);
    call(QUERY,(u32)&st);
    memset(tabs,0,sizeof tabs);
    tab_home(&tabs[0]);
    tabN=1;active=0;
    scpy(addr,sizeof addr,tabs[0].url);addrN=slen(addr);
    editing=1;addrFresh=1;
    for(;;){
        call(QUERY,(u32)&st);
        // The tab strip is self-drawn: tell the compositor where the tabs and
        // the new-tab button end so the rest of the strip drags the window.
        {
            static unsigned lastDrag;
            unsigned drag=(unsigned)(tab_left(tabN)+28+12);
            if(drag!=lastDrag){
                lastDrag=drag;
                static WinStyle style;
                style.flags=STYLE_FUSED;style.color=0xE9EFF7;style.dragFrom=drag;
                call(STYLE,(u32)&style);
            }
        }
        static OpenReq op;
        op.result=-1;
        if(!call(GETOPEN,(u32)&op) && op.result==0)open_from_manager(&op);
        finish_closing();
        for(unsigned e;(e=call(EVENT,0));)handle_event(e);
        step_scroll(&tabs[active]);
        paint();
        call(COMMIT,(u32)surface);
        // Keep ~50 fps only while something is animating or scrolling; idle
        // pages stay fully event-driven.
        call(WAIT,frame_needed()?2:0);
    }
}