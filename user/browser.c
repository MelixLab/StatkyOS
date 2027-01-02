// Statky Browser - the trusted Browser host on top of StatkyOS WebDeck.
// Each tab owns one WebDeck View rendered by the StatkyWeb lightweight backend.
// External http/https pages prefer a compatible backend when one is installed;
// this build has no Chromium backend or HTTP client yet, so it shows an
// explicit compatibility page instead of pretending to render remote pages.
#ifdef STATKY_LIBC
#include <stdlib.h>
#include <string.h>
#endif
#include "ui.h"
#include "webdeck.h"

// Extra key codes emitted by drivers/input.c (kept above the ASCII range).
enum { K_LEFT=0x300, K_RIGHT, K_UP, K_DOWN, K_DELETE, K_HOME, K_END, K_CTRL=0x200 };

enum { TAB_H=UI_TITLE_H, BAR_H=38, VIEW_Y=TAB_H+BAR_H, NAV_Y=52, FIELD_Y=51 };
static int AW=840,AH=476;
enum { SV_ACCENT=0x0067C0,SV_TEXT=0x1B1B1B,SV_SUB=0x5C5C5C,SV_LINE=0xDFE5EE,SV_MICA=0xE9EFF7,SV_SURF=0xFFFFFF };
enum { MAX_TABS=2, TAB_W=152, TAB_STEP=160, HIST_MAX=8, SCROLL_STEP=48 };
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
    int extState;
    // Site icon decoded from the page's <link rel="icon"> (32x32 ARGB).
    char favHost[64],favPath[120];
    unsigned favPort;
    int favState; // 0 none, 1 waiting to fetch, 2 fetching, 3 decoded
    u32 *favIcon; // heap-allocated 32x32 ARGB, keeps Browser BSS small
    WdPage page;
} Tab;
static Tab tabs[MAX_TABS];
static int tabN=1,active=0;
static int editing=1,addrFresh=1,addrN=0,addrCur=0;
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
// Remote page loading state (one NetSvc mailbox request in flight at a time).
#define NET_HTML_SIZE (160*1024)
static char *net_html=0; // allocated from heap in app(), keeps BSS within module limit
static int net_loading=0,net_tab=0,net_error=0;
static unsigned net_animAt=0;
static char net_url[180],net_host[128];
static int net_pending=0,net_pending_tab=0;
static char net_pending_url[180];
// External stylesheets: fetched after the HTML arrives. The receive buffer is
// allocated from the NetSurf heap on demand (no fixed 4-sheet / 64KB cap) and
// reports a page warning when CSS cannot grow any further.
extern size_t ns_heap_free(void);
extern void wd_set_css_warning(const char *s);
#define CSS_NET_MAX (192u * 1024u)
#define CSS_RESERVE (96u * 1024u)
#define CSS_STEP (32u * 1024u)
static int net_kind=0; // 0 = HTML, 1 = stylesheet, 2 = site icon
static char *css_text=0;
static unsigned css_text_len=0,css_text_cap=0;
static unsigned char *fav_raw=0; // temporary heap buffer for the 4-5KB .ico
typedef struct { char host[96]; char path[160]; unsigned port; } CssReq;
static CssReq *css_reqs=0;
static int css_n=0,css_cur=0,css_cap=0;
static int css_truncated=0;
static void css_free_all(void){
    if(css_text){free(css_text);css_text=0;}
    css_text_len=css_text_cap=0;
    if(css_reqs){free(css_reqs);css_reqs=0;}
    css_n=css_cur=css_cap=0;css_truncated=0;
}
static int css_reserve_room(unsigned need_extra){
    if(!css_text){css_text_cap=0;css_text_len=0;}
    if(css_text_len+need_extra+1<=css_text_cap)return 1;
    size_t need=css_text_len+need_extra+1;
    if(css_text_len>=CSS_NET_MAX){
        wd_set_css_warning("样式表超出容量上限，后续 CSS 未加载");
        css_truncated=1;return 0;
    }
    if(need>CSS_NET_MAX+1)need=CSS_NET_MAX+1;
    size_t used=css_text?malloc_usable_size(css_text):0;
    size_t freeb=ns_heap_free();
    size_t available=freeb>CSS_RESERVE?freeb-CSS_RESERVE:0;
    size_t want=used+need_extra+1;
    if(want>CSS_NET_MAX+1)want=CSS_NET_MAX+1;
    if(want>used+available)want=used+available;
    if(want<need){
        wd_set_css_warning("样式表过大，超出可用内存，后续 CSS 未加载");
        css_truncated=1;return 0;
    }
    char *np=(char*)realloc(css_text,want);
    if(!np){
        wd_set_css_warning("样式表过大，超出可用内存，后续 CSS 未加载");
        css_truncated=1;return 0;
    }
    css_text=np;css_text_cap=(unsigned)want;
    return 1;
}
static void css_shrink_buffer(void){
    if(!css_text)return;
    if(css_text_len==0){free(css_text);css_text=0;css_text_cap=0;return;}
    char *np=(char*)realloc(css_text,css_text_len+1);
    if(np){css_text=np;css_text_cap=css_text_len+1;}
}
static unsigned html_deadline=0,css_deadline=0;
static int net_page_shown=0,net_abandon=0;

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
    // Search pill: 600px when there is room, otherwise it fills the margin.
    int swd=AW-80;if(swd>600)swd=600;if(swd<260)swd=260;
    int sx=(AW-swd)/2;
    wd_add_rect(p,sx,34,swd,46,23,0xD9E1EC);
    wd_add_rect(p,sx+1,35,swd-2,44,22,0xFFFFFF);
    wd_add_libicon(p,sx+24,45,23,24,0x5C6B7A);
    wd_add_text(p,sx+56,49,"在 Web 上搜索，或输入网址",0x6B7280,1);
    wd_add_link_rect(p,sx,34,swd,46,"statky://action/focus-address");
    wd_add_text(p,40,108,"快捷访问",0x4B5563,0);
    struct { const char *title,*desc,*href; int icon; u32 tint; } cards[4]={
        {"StatkyOS WebDeck","设置与外部网页策略","statky://settings",IL_SETTINGS,0xE8F2FC},
        {"本地 HTML 示例","通过 StatkyFS 读取","file:///C:/System/Docs/demo.html",IL_DOCUMENT,0xE9F7EF},
        {"下载管理","下载任务队列","statky://downloads",IL_TASKS,0xFFF4E1},
        {"关于 WebDeck","运行时与内核边界","statky://about",IL_INFO,0xF1ECFB}
    };
    // Responsive grid: four columns at the default width, two when narrowed.
    int cols=4, gap=16;
    int cw=(AW-80-gap*3)/4;
    if(cw<150){cols=2;cw=(AW-80-gap)/2;}
    int rows=(4+cols-1)/cols;
    for(int i=0;i<4;i++){
        int col=i%cols,row=i/cols;
        int x=40+col*(cw+gap),y=136+row*(126+16),w=cw,h=126;
        wd_add_rect(p,x,y,w,h,10,0xDDE5EE);
        wd_add_rect(p,x+1,y+1,w-2,h-2,9,0xFFFFFF);
        wd_add_rect(p,x+16,y+16,40,40,10,cards[i].tint);
        wd_add_icon(p,x+24,y+24,cards[i].icon,24);
        wd_add_text(p,x+16,y+68,cards[i].title,SV_TEXT,1);
        wd_add_text(p,x+16,y+94,cards[i].desc,0x6B7280,0);
        wd_add_link_rect(p,x,y,w,h,cards[i].href);
    }
    int footY=136+rows*(126+16)+42;
    const char *foot="StatkyOS WebDeck 0.2 · Sun Valley · HTML / CSS / JS";
    int fw=wd_measure(foot,0);
    wd_add_text(p,(AW-fw)/2,footY,foot,0x8A94A6,0);
    p->contentH=footY+42;
}
static void build_settings(Tab *t){
    char h[3600];int n=0;h[0]=0;
    scat(h,sizeof h,&n,"<title>StatkyOS WebDeck 设置</title>");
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
    scat(h,sizeof h,&n,"<li>CSS：支持页面 <b>&lt;style&gt;</b> 与外部 <b>&lt;link rel=stylesheet&gt;</b>（不再限制样式表数量与 64KB 总上限，样式表按可用内存动态分配；超出可用内存时页面顶部会显示提示），覆盖标签/类/ID/属性/伪类选择器、媒体查询、flex/grid 基础布局与常用颜色、背景、边框、圆角、内外边距、字号、行距</li>");
    scat(h,sizeof h,&n,"<li>JavaScript：内置 QuickJS 引擎，支持内联脚本、DOM 查询与修改、innerHTML/textContent、事件监听、定时器与 document.write 等常见操作</li></ul></div>");
    wd_reset(&t->page,"");
    wd_render_html(&t->page,h);
    if(!t->page.title[0])wd_page_title(t,"StatkyOS WebDeck 设置");
}
static void build_downloads(Tab *t){
    char h[1800];int n=0;h[0]=0;
    scat(h,sizeof h,&n,"<title>下载管理</title>");
    scat(h,sizeof h,&n,doc_css);
    scat(h,sizeof h,&n,"<div class=\"card\"><h1>下载管理</h1>");
    scat(h,sizeof h,&n,"<p class=\"muted\">由 StatkyOS WebDeck Host 统一管理的下载中心</p>");
    scat(h,sizeof h,&n,"<p>当前版本尚未接入实际下载任务队列。后续将提供：</p>");
    scat(h,sizeof h,&n,"<ul><li>下载任务与实时进度</li><li>保存位置与文件名确认</li><li>从下载项直接打开本地文件</li></ul>");
    scat(h,sizeof h,&n,"<p><a href=\"statky://home\">返回新标签页</a> · <a href=\"statky://settings\">StatkyOS WebDeck 设置</a></p></div>");
    wd_reset(&t->page,"");
    wd_render_html(&t->page,h);
    if(!t->page.title[0])wd_page_title(t,"下载管理");
}
static void build_about(Tab *t){
    char h[2800];int n=0;h[0]=0;
    scat(h,sizeof h,&n,"<title>关于 WebDeck</title>");
    scat(h,sizeof h,&n,doc_css);
    scat(h,sizeof h,&n,"<div class=\"card\"><h1>关于 StatkyOS WebDeck</h1>");
    scat(h,sizeof h,&n,"<p class=\"muted\">StatkyOS 系统级 Web 运行时 · Sun Valley 界面语言</p>");
    scat(h,sizeof h,&n,"<p>StatkyOS WebDeck 的定位类似 Windows 的 WebView2：既服务系统界面和本地页面，也向外部程序提供嵌入与调用接口。</p>");
    scat(h,sizeof h,&n,"<h2>分层架构</h2><ul><li><b>内核地基</b>：窗口表面、输入路由、共享内存、权限</li>");
    scat(h,sizeof h,&n,"<li><b>StatkyOS WebDeck Host</b>：View 生命周期、导航、站点规则与错误页</li>");
    scat(h,sizeof h,&n,"<li><b>可插拔 Backend</b>：StatkyOS WebDeck 轻量渲染器 / 兼容后端</li></ul>");
    scat(h,sizeof h,&n,"<h2>当前构建</h2><p>StatkyOS WebDeck 0.2 · 单个标签页对应一个独立 WebDeck View · 不启用远程渲染。</p>");
    scat(h,sizeof h,&n,"<p><a href=\"statky://home\">返回新标签页</a> · <a href=\"file:///C:/System/Docs/demo.html\">打开本地 HTML 示例</a></p></div>");
    wd_reset(&t->page,"");
    wd_render_html(&t->page,h);
    if(!t->page.title[0])wd_page_title(t,"关于 WebDeck");
}
static void build_notice(Tab *t,const char *title,const char *body){
    char h[3200];int n=0;h[0]=0;
    scat(h,sizeof h,&n,"<title>");
    scat(h,sizeof h,&n,title);
    scat(h,sizeof h,&n,"</title>");
    scat(h,sizeof h,&n,doc_css);
    scat(h,sizeof h,&n,"<div class=\"card\"><h1>");
    scat(h,sizeof h,&n,title);
    scat(h,sizeof h,&n,"</h1>");
    scat(h,sizeof h,&n,body);
    scat(h,sizeof h,&n,"</div>");
    wd_reset(&t->page,"");
    wd_render_html(&t->page,h);
    if(!t->page.title[0])wd_page_title(t,title);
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
    char title[32];scpy(title,sizeof title,"无法访问此网站");
    char code[32];scpy(code,sizeof code,"ERR_CONNECTION_FAILED");
    char hint[64];scpy(hint,sizeof hint,"请检查网络连接和 DHCP/DNS 设置后重试。");
    char msg[200];int n=0;msg[0]=0;
    int offline=!st.netPresent || !st.netLink;
    if(net_error==3){
        scpy(title,sizeof title,"HTTPS 连接失败");
        scpy(code,sizeof code,"ERR_TLS_HANDSHAKE_FAILED");
        scpy(hint,sizeof hint,"TLS 握手失败，站点可能要求不支持的加密参数。");
        scat(msg,sizeof msg,&n,"无法建立加密连接访问 ");
        scat(msg,sizeof msg,&n,host[0]?host:t->url);
        scat(msg,sizeof msg,&n,"。");
    }else if(offline){
        scat(msg,sizeof msg,&n,"未连接到互联网，无法加载 ");
        scat(msg,sizeof msg,&n,host[0]?host:t->url);
        scat(msg,sizeof msg,&n,"。");
        scpy(code,sizeof code,"ERR_INTERNET_DISCONNECTED");
        scpy(hint,sizeof hint,"请检查虚拟机网卡是否已连接，然后重试。");
    }else if(net_error==2){
        scat(msg,sizeof msg,&n,"无法解析 ");
        scat(msg,sizeof msg,&n,host[0]?host:t->url);
        scat(msg,sizeof msg,&n," 或 TCP 连接失败。");
        scpy(code,sizeof code,"ERR_NAME_OR_CONNECT_FAILED");
        scpy(hint,sizeof hint,"请确认域名正确、DHCP 已获取 IP，且 DNS 可用。");
    }else{
        scat(msg,sizeof msg,&n,"找不到 ");
        scat(msg,sizeof msg,&n,host[0]?host:t->url);
        scat(msg,sizeof msg,&n," 的服务器 IP 地址。");
        scpy(code,sizeof code,"ERR_NAME_NOT_RESOLVED");
        scpy(hint,sizeof hint,"请检查网络连接、DNS 服务器后重试。");
    }
    wd_add_text(p,bx,by+104,title,SV_TEXT,3);
    wd_add_text(p,bx,by+156,msg,0x3C4043,1);
    wd_add_text(p,bx,by+190,code,SV_SUB,0);
    wd_add_text(p,bx,by+220,hint,SV_SUB,0);
    wd_add_rect(p,bx,by+258,116,36,6,SV_ACCENT);
    wd_add_text(p,bx+28,by+266,"重新加载",0xFFFFFF,1);
    wd_add_link_rect(p,bx,by+258,116,36,"statky://action/reload");
    wd_add_text(p,bx,by+318,"StatkyOS WebDeck 本地错误页 · 仅在浏览器窗口内显示",0x8A94A6,0);
    scpy(p->title,64,title);
}
// Animated loading page shown while NetSvc resolves DNS and fetches over HTTP.
static void build_loading(Tab *t,const char *host){
    WdPage *p=&t->page;
    wd_reset(p,"正在加载");
    p->bgColor=0xF7F8FA;
    int cx=420,cy=128;
    static const signed char dx[8]={0,15,21,15,0,-15,-21,-15};
    static const signed char dy[8]={-21,-15,0,15,21,15,0,-15};
    int phase=(int)((st.uptime/2)&7u);
    for(int k=0;k<8;k++){
        int age=(k-phase)&7;
        u32 col=age==0?SV_ACCENT:age<3?0x7FB5E6:0xD7E2EF;
        int sz=age==0?10:7;
        wd_add_rect(p,cx+dx[k]-sz/2,cy+dy[k]-sz/2,sz,sz,sz/2,col);
    }
    wd_add_text(p,cx-78,cy+48,"正在加载页面...",SV_TEXT,2);
    wd_add_text(p,cx-70,cy+86,host[0]?host:t->url,SV_SUB,1);
    wd_add_text(p,cx-98,cy+118,"DNS 解析 · TCP 连接 · HTTP 获取",0x8A94A6,0);
    scpy(p->title,64,"正在加载");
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
    wd_reset(&t->page,"");
    wd_render_html(&t->page,local_html);
    if(!t->page.title[0])scpy(t->page.title,64,name);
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
static int ci_has(const char *s,const char *n);
static int hex_digit(int c){
    if(c>='0'&&c<='9')return c-'0';
    if(c>='a'&&c<='f')return c-'a'+10;
    if(c>='A'&&c<='F')return c-'A'+10;
    return -1;
}
static int ci_eq_len(const char *s,int n,const char *lit){
    int i=0;for(;i<n&&lit[i];i++)if(lower((unsigned char)s[i])!=lower((unsigned char)lit[i]))return 0;
    return i==n && !lit[i];
}
static void url_escape(const char *s,char *out,int max){
    static const char hx[]="0123456789ABCDEF";
    int o=0;
    for(;s&&*s&&o<max-4;s++){
        unsigned c=(unsigned char)*s;
        if((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_'||c=='.'||c=='~')out[o++]=(char)c;
        else if(c==' ')out[o++]='+';
        else{out[o++]='%';out[o++]=hx[c>>4];out[o++]=hx[c&15];}
    }
    out[o]=0;
}
static int url_param_raw(const char *url,const char *key,char *out,int max){
    const char *p=url;while(*p&&*p!='?')p++;
    if(*p!='?')return 0;p++;
    while(*p){
        const char *ks=p;while(*p&&*p!='='&&*p!='&')p++;
        int kl=(int)(p-ks);
        if(*p=='='){
            p++;const char *vs=p;while(*p&&*p!='&')p++;
            if(ci_eq_len(ks,kl,key)){
                int o=0;for(const char *q=vs;q<p&&o<max-1;q++)out[o++]=*q;
                out[o]=0;return o>0;
            }
        }
        if(*p=='&')p++;else break;
    }
    return 0;
}
static int url_param_decoded(const char *url,const char *key,char *out,int max){
    const char *p=url;while(*p&&*p!='?')p++;
    if(*p!='?')return 0;p++;
    while(*p){
        const char *ks=p;while(*p&&*p!='='&&*p!='&')p++;
        int kl=(int)(p-ks);
        const char *vs=p,*ve=p;
        if(*p=='='){p++;vs=p;while(*p&&*p!='&')p++;ve=p;}
        if(ci_eq_len(ks,kl,key)){
            int o=0;
            for(const char *q=vs;q<ve&&o<max-1;q++){
                char c=*q;
                if(c=='+')c=' ';
                else if(c=='%'&&q+2<ve){
                    int a=hex_digit((unsigned char)q[1]),b=hex_digit((unsigned char)q[2]);
                    if(a>=0&&b>=0){c=(char)((a<<4)|b);q+=2;}
                }
                out[o++]=c;
            }
            out[o]=0;return o>0;
        }
        if(*p=='&')p++;else break;
    }
    return 0;
}
static int search_kind_url(const char *url){
    char host[96];host_of(url,host,sizeof host);
    if(ci_has(host,"bing.com"))return 1;
    if(ci_has(host,"baidu.com"))return 2;
    return 0;
}
// 0 = not a Bilibili page, 1 = video page, 2 = home/other page.
static int bili_kind_url(const char *url){
    char host[96];host_of(url,host,sizeof host);
    if(!ci_has(host,"bilibili.com") && !ci_has(host,"b23.tv"))return 0;
    if(ci_has(url,"/video/") || ci_has(url,"/video?") || ci_has(url,"bv1"))return 1;
    return 2;
}
// In-house player core state (frame clock + controls); codecs are separate.
static int playerPlaying=0;
static unsigned playerPosMs=0,playerStartAt=0,playerLastDraw=0;
static int playerDurMs=73000;
static unsigned player_pos_ms(void){
    unsigned pos=playerPosMs;
    if(playerPlaying && st.uptime>playerStartAt)pos+=st.uptime-playerStartAt;
    if(playerDurMs>0)pos%=(unsigned)playerDurMs;
    return pos;
}
static void build_player_page(Tab *t){
    wd_reset(&t->page,"Statky 播放器");
    unsigned pos=player_pos_ms();
    wd_render_player(&t->page,(int)pos,playerDurMs,playerPlaying);
    scpy(t->page.title,64,"Statky 播放器");
    t->extState=0;
    t->animAt=st.uptime;
    t->scroll=0;t->scrollTarget=0;t->scrollAt=st.uptime;
}
static void url_query_decoded(const char *url,int kind,char *out,int max){
    out[0]=0;
    if(kind==1){
        if(!url_param_decoded(url,"q",out,max))url_param_decoded(url,"query",out,max);
    }else if(kind==2){
        if(!url_param_decoded(url,"wd",out,max))if(!url_param_decoded(url,"word",out,max))url_param_decoded(url,"query",out,max);
    }
}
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
    if(out[0]=='/' && out[1]=='/'){
        char tmp[180];scpy(tmp,sizeof tmp,out);
        scpy(out,max,"https:");int k=slen(out);scat(out,max,&k,tmp);return;
    }
    if(ceq(out,"home") || ceq(out,"settings") || ceq(out,"downloads") || ceq(out,"about")){
        char tmp[180];scpy(tmp,sizeof tmp,out);
        int k=0;scpy(out,max,"statky://");k=slen(out);scat(out,max,&k,tmp);return;
    }
    int hasdot=0;for(int i=0;out[i];i++)if(out[i]=='.')hasdot=1;
    if(hasdot){
        char tmp[180];scpy(tmp,sizeof tmp,out);
        scpy(out,max,"http://");int k=slen(out);scat(out,max,&k,tmp);
    }else{
        // Single keywords go to the search engine instead of a dead statky:// page.
        char enc[520];url_escape(out,enc,sizeof enc);
        char nu[180];int k=0;nu[0]=0;
        scat(nu,sizeof nu,&k,"https://www.bing.com/search?q=");
        scat(nu,sizeof nu,&k,enc);
        scpy(out,max,nu);
    }
}
static void start_external(Tab *t);
static void poll_network(void);
static void load_inner(Tab *t);
static int ci_has(const char *s,const char *n){
    int nl=slen(n);
    for(;*s;s++){
        int ok=1;
        for(int i=0;i<nl;i++)if(lower((unsigned char)s[i])!=lower((unsigned char)n[i])){ok=0;break;}
        if(ok)return 1;
    }
    return 0;
}
static int tag_attr(const char *tag,const char *name,char *out,int max){
    int nl=slen(name);
    for(int i=0;tag[i];i++){
        if(tag[i]!=' '&&tag[i]!='\t'&&tag[i]!='\n'&&tag[i]!='\r')continue;
        while(tag[i]==' '||tag[i]=='\t'||tag[i]=='\n'||tag[i]=='\r')i++;
        if(!tag[i])break;
        int j=0;while(j<nl && tag[i+j] && lower((unsigned char)tag[i+j])==lower((unsigned char)name[j]))j++;
        if(j!=nl)continue;
        int k=i+j;
        if(tag[k] && tag[k]!='=' && tag[k]!=' ' && tag[k]!='\t' && tag[k]!='\r' && tag[k]!='\n' && tag[k]!='>')continue;
        while(tag[k]==' '||tag[k]=='\t'||tag[k]=='\r'||tag[k]=='\n')k++;
        if(tag[k]!='=')continue;
        k++;while(tag[k]==' '||tag[k]=='\t'||tag[k]=='\r'||tag[k]=='\n')k++;
        char q=0;if(tag[k]=='"'||tag[k]=='\'')q=tag[k++];
        int on=0;
        while(tag[k] && (q?tag[k]!=q:(tag[k]!=' '&&tag[k]!='>'&&tag[k]!='\t'&&tag[k]!='\r'&&tag[k]!='\n'))){
            char c=tag[k++];
            if(c=='&'){
                if(ci_has(tag+k,"amp;") && sw(tag+k,"amp;")){c='&';k+=4;}
                else if(sw(tag+k,"quot;")){c='"';k+=5;}
            }
            if(on<max-1)out[on++]=c;
        }
        out[on]=0;return on>0;
    }
    return 0;
}
static void parse_base_url(const char *u,int *https,unsigned *port,char *host,int hcap){
    const char *p=u;*https=1;*port=443;
    if(sw(p,"https://"))p+=8;
    else if(sw(p,"http://")){*https=0;*port=80;p+=7;}
    int hn=0;while(*p && *p!='/' && *p!=':' && *p!='?' && *p!='#' && hn<hcap-1)host[hn++]=*p++;
    host[hn]=0;
    if(*p==':'){p++;unsigned v=0;while(*p>='0'&&*p<='9'){v=v*10+(unsigned)(*p-'0');p++;}if(v)*port=v;}
}
static void css_base_dir(const char *base,char *dir,int max){
    const char *p=base;
    if(sw(p,"https://"))p+=8;else if(sw(p,"http://"))p+=7;
    while(*p && *p!='/' && *p!='?' && *p!='#')p++;
    if(*p!='/'){scpy(dir,max,"/");return;}
    const char *end=p;while(end[0]&&end[0]!='?'&&end[0]!='#')end++;
    const char *ls=0;for(const char *q=p;q<end;q++)if(*q=='/')ls=q;
    if(!ls){scpy(dir,max,"/");return;}
    int n=(int)(ls-p)+1;if(n>max-1)n=max-1;
    for(int i=0;i<n;i++)dir[i]=p[i];dir[n]=0;
}
static void css_norm_path(const char *base_dir,const char *rel,char *out,int max){
    char tmp[400];int tn=0;
    if(rel[0]=='/'){for(int i=0;rel[i]&&tn<399;i++){if(rel[i]=='#')break;tmp[tn++]=rel[i];}}
    else{
        for(int i=0;base_dir[i]&&tn<399;i++)tmp[tn++]=base_dir[i];
        for(int i=0;rel[i]&&tn<399;i++){if(rel[i]=='#')break;tmp[tn++]=rel[i];}
    }
    tmp[tn]=0;
    const char *segs[64];int sl[64];int ns=0;
    char *p=tmp;
    while(*p){
        while(*p=='/')p++; if(!*p)break;
        char *st=p;while(*p&&*p!='/'&&*p!='?')p++;int l=(int)(p-st);
        if(*p=='?'){ // query belongs to the last segment; keep it in that segment
            char *q=p;while(*q&&*q!='#')q++;l=(int)(q-st);p=q;
        }
        if(l==1&&st[0]=='.')continue;
        if(l==2&&st[0]=='.'&&st[1]=='.'){if(ns)ns--;continue;}
        if(ns<64){segs[ns]=st;sl[ns]=l;ns++;}
    }
    int on=0;if(on<max-1)out[on++]='/';
    for(int i=0;i<ns;i++){
        if(on>1&&on<max-1)out[on++]='/';
        for(int j=0;j<sl[i]&&on<max-1;j++)out[on++]=segs[i][j];
    }
    out[on]=0;
}
static int resolve_css_href(const char *base,const char *href,CssReq *r){
    if(!href[0])return 0;
    const char *p=href;int https=0;unsigned port=0;char host[96];host[0]=0;
    int relative=0;
    if(sw(p,"https://")){https=1;port=443;p+=8;}
    else if(sw(p,"http://")){https=0;port=80;p+=7;}
    else{
        int bh;unsigned bp;char bhst[96];
        parse_base_url(base,&bh,&bp,bhst,sizeof bhst);
        if(p[0]=='/'&&p[1]=='/'){p+=2;https=bh;port=bp;}
        else{https=bh;port=bp;scpy(host,sizeof host,bhst);relative=1;}
    }
    if(relative){
        if(!host[0])return 0;
        char dir[200],path[200];css_base_dir(base,dir,sizeof dir);
        css_norm_path(dir,p,path,sizeof path);
        scpy(r->host,sizeof r->host,host);scpy(r->path,sizeof r->path,path);
        r->port=port?port:(https?443:80);
        return 1;
    }
    if(!host[0]){
        int hn=0;while(*p && *p!='/' && *p!=':' && *p!='?' && *p!='#' && hn<95)host[hn++]=*p++;
        host[hn]=0;
        if(*p==':'){p++;unsigned v=0;while(*p>='0'&&*p<='9'){v=v*10+(unsigned)(*p-'0');p++;}if(v)port=v;}
    }
    if(!host[0])return 0;
    if(!port)port=https?443:80;
    char path[160];
    if(*p=='/'||*p=='?'||*p=='#'){
        char raw[200];int rn=0;
        if(*p=='?')raw[rn++]='/';
        while(*p && *p!='#' && rn<199)raw[rn++]=*p++;
        raw[rn]=0;css_norm_path("/",raw,path,sizeof path);
    }else scpy(path,sizeof path,"/");
    scpy(r->host,sizeof r->host,host);
    scpy(r->path,sizeof r->path,path);
    r->port=port;
    return 1;
}
static void parse_css_links(void){
    css_n=0;css_cur=0;
    for(const char *p=net_html;*p;p++){
        if(*p!='<' || lower((unsigned char)p[1])!='l')continue;
        if(lower((unsigned char)p[2])!='i'||lower((unsigned char)p[3])!='n'||lower((unsigned char)p[4])!='k')continue;
        const char *t=p;const char *e=p;while(*e && *e!='>' && e-t<599)e++;
        int tl=(int)(e-t);if(tl<5||tl>=599)continue;
        char tag[600];for(int i=0;i<tl;i++)tag[i]=t[i];tag[tl]=0;
        char rel[80];rel[0]=0;tag_attr(tag,"rel",rel,sizeof rel);
        char href[240];href[0]=0;tag_attr(tag,"href",href,sizeof href);
        if(href[0] && (ci_has(rel,"stylesheet") || (ci_has(href,".css") && !ci_has(rel,"preload") && !ci_has(rel,"icon")))){
            // Font-face stylesheets are huge and irrelevant to layout; skip them.
            if(!(ci_has(href,"/font/") || ci_has(href,"fonts.googleapis") || ci_has(href,"fonts.gstatic"))){
                CssReq r;
                if(resolve_css_href(net_url,href,&r)){
                    int dup=0;
                    for(int i=0;i<css_n;i++)if(ceq(css_reqs[i].host,r.host)&&ceq(css_reqs[i].path,r.path)){dup=1;break;}
                    if(!dup){
                        if(css_n>=4)break;
                        if(css_n>=css_cap){
                            int nc=css_cap?css_cap*2:8;
                            CssReq *na=(CssReq*)realloc(css_reqs,(size_t)nc*sizeof(CssReq));
                            if(!na){wd_set_css_warning("外部样式表链接过多，部分 CSS 未加载");break;}
                            css_reqs=na;css_cap=nc;
                        }
                        css_reqs[css_n++]=r;
                    }
                }
            }
        }
        p=e;if(!*p)break;
    }
}
// Find the page's favicon link. Only classic .ico files (32bpp DIB entries)
// are decoded by the lightweight tab renderer; other formats fall back to the
// built-in site mark.
static void parse_favicon_link(Tab *t){
    if(t->favIcon){free(t->favIcon);t->favIcon=0;}
    t->favHost[0]=0;t->favPath[0]=0;t->favPort=0;t->favState=0;
    for(const char *p=net_html;*p;p++){
        if(*p!='<' || lower((unsigned char)p[1])!='l')continue;
        if(lower((unsigned char)p[2])!='i'||lower((unsigned char)p[3])!='n'||lower((unsigned char)p[4])!='k')continue;
        const char *e=p;while(*e && *e!='>' && e-p<599)e++;
        int tl=(int)(e-p);if(tl<5||tl>=599)continue;
        char tag[600];for(int i=0;i<tl;i++)tag[i]=p[i];tag[tl]=0;
        char rel[80];rel[0]=0;tag_attr(tag,"rel",rel,sizeof rel);
        if(!ci_has(rel,"icon") || ci_has(rel,"apple-touch"))continue;
        char href[240];href[0]=0;tag_attr(tag,"href",href,sizeof href);
        if(!href[0] || !ci_has(href,".ico"))continue;
        CssReq r;
        if(resolve_css_href(net_url,href,&r)){
            scpy(t->favHost,sizeof t->favHost,r.host);
            scpy(t->favPath,sizeof t->favPath,r.path);
            if(ci_has(t->favHost,"bing.com")){
                scpy(t->favHost,sizeof t->favHost,"cn.bing.com");
                scpy(t->favPath,sizeof t->favPath,"/favicon.ico");
            }
            t->favPort=80;t->favState=1;
            return;
        }
    }
    if(net_host[0]){
        CssReq r;
        if(resolve_css_href(net_url,"/favicon.ico",&r)){
            scpy(t->favHost,sizeof t->favHost,r.host);
            scpy(t->favPath,sizeof t->favPath,r.path);
            if(ci_has(t->favHost,"bing.com")){
                scpy(t->favHost,sizeof t->favHost,"cn.bing.com");
                scpy(t->favPath,sizeof t->favPath,"/favicon.ico");
            }
            t->favPort=80;t->favState=1;
        }
    }
}
static unsigned rd32le(const unsigned char *p){return (unsigned)p[0]|((unsigned)p[1]<<8)|((unsigned)p[2]<<16)|((unsigned)p[3]<<24);}
static unsigned rd16le(const unsigned char *p){return (unsigned)p[0]|((unsigned)p[1]<<8);}
// Decode a 32x32 (or smaller) 32bpp uncompressed icon entry into ARGB pixels.
static int decode_ico(const unsigned char *b,unsigned n,u32 *out){
    if(n<22 || b[0]!=0 || b[1]!=0 || b[2]!=1 || b[3]!=0)return 0;
    int cnt=(int)rd16le(b+4),best=-1,bestArea=0;
    for(int i=0;i<cnt;i++){
        unsigned o=6u+(unsigned)i*16u;if(o+16>n)break;
        int w=b[o],h=b[o+1];if(w==0)w=256;if(h==0)h=256;
        unsigned bpp=rd16le(b+o+6),sz=rd32le(b+o+8),off=rd32le(b+o+12);
        if(bpp<32 || sz<40 || off+40>n || w>64 || h>64 || w<16 || h<16)continue;
        if(w<=32 && h<=32 && w*h>bestArea){best=(int)o;bestArea=w*h;}
    }
    if(best<0)return 0;
    unsigned o=(unsigned)best;
    unsigned off=rd32le(b+o+12),sz=rd32le(b+o+8);
    if(off+sz>n || sz<40)return 0;
    const unsigned char *p=b+off;
    unsigned hsz=rd32le(p),W=rd32le(p+4);int H=(int)rd32le(p+8);
    unsigned bpp=rd16le(p+14),comp=rd32le(p+16);
    if(hsz<40 || bpp!=32 || comp!=0)return 0;
    if(H<0)H=-H;else H=H/2; // ICO stores XOR+AND as double height
    if(W<16 || W>32 || H<16 || H>32 || (unsigned)H*W*4u+hsz>sz)return 0;
    for(int y=0;y<H;y++){
        int sy=(rd32le(p+8)>0)?(H-1-y):y;
        const unsigned char *row=p+hsz+(unsigned)sy*W*4u;
        for(int x=0;x<(int)W;x++){
            unsigned char B=row[x*4],G=row[x*4+1],R=row[x*4+2],A=row[x*4+3];
            out[y*32+x]=(u32)A<<24|(u32)R<<16|(u32)G<<8|B;
        }
    }
    for(int y=H;y<32;y++)for(int x=0;x<32;x++)out[y*32+x]=0;
    for(int y=0;y<H;y++)for(int x=(int)W;x<32;x++)out[y*32+x]=0;
    return 1;
}
static void start_favicon(Tab *t){
    if(!t || t->favState!=1 || !t->favHost[0] || net_loading)return;
    NetReq nr;memset(&nr,0,sizeof nr);
    nr.op=NET_OP_HTTP;
    scpy(nr.text,sizeof nr.text,t->favHost);
    scpy(nr.path,sizeof nr.path,t->favPath);
    nr.port=t->favPort;
    if(!fav_raw){fav_raw=(unsigned char*)malloc(4608);if(!fav_raw){t->favState=0;return;}}
    if(call(NETREQ,(u32)&nr)!=0){t->favState=0;return;}
    t->favState=2;
    net_loading=1;net_kind=2;net_tab=(int)(t-tabs);net_abandon=0;
    net_animAt=st.uptime;
}
// derives nearly every colour from custom properties (var(--...)), which
// libcss does not support, leaving links black and the page unstyled.
static int is_bing_home_html(const char *h){
    return h && (ci_has(h,"class=\"hpapp\"") || ci_has(h,"id=\"hp_app\""));
}
static const char bing_mobile_css[] =
    "html,body{background-color:#F3F4F6;color:#222222;margin:0;padding:0;}"
    "body{font-size:14px;line-height:20px;}"
    "#b_header{background-color:#FFFFFF;border:0;padding:0;}"
    "#b_header #tallhead{display:block;text-align:center;height:34px;line-height:28px;padding:8px 0 2px 0;overflow:hidden;}"
    "#est_switch{display:none;}"
    "#mHamburger,#HBMenu{display:none;}"
    "#b_header #mob_phead{display:block;position:static;width:100%;height:auto;margin:0;padding:0;overflow:visible;}"
    "#b_header #mob_phead #sb_form{display:block;position:static;width:100%;height:auto;margin:0;padding:6px 14px 10px 14px;background-color:#FFFFFF;box-sizing:border-box;}"
    "#b_header #mob_phead #sb_search{display:block;width:100%;height:auto;margin:0;padding:0;}"
    "#b_header #mob_phead .b_searchboxForm{display:block;position:static;width:100%;height:42px;margin:0;padding:0;border:0;background-color:#FFFFFF;}"
    "#b_header #mob_phead .b_searchbox{display:block;width:100%;height:42px;min-width:0;padding:0 16px;margin:0;border:0;background-color:transparent;color:#222222;font-size:16px;line-height:24px;box-sizing:border-box;}"
    "#sb_toolbar,#sb_chcounter_r{display:none;}"
    "#b_header #tallhead .b_logoArea{display:inline-block;position:static;margin:0;padding:0;width:120px;height:28px;top:0;}"
    "#b_header #tallhead .b_logoArea a{display:inline-block;line-height:28px;}"
    "#b_header #tallhead .b_logo{display:inline-block;width:120px;height:28px;}"
    "#sw_clx{display:none;}"
    "#sbiarea{display:none;}"
    "#b_search_tools,#b_tween{display:none;}"
    "#sb_form{background-color:#FFFFFF;padding:6px 14px 10px 14px;height:auto;margin:0;}"
    "#b_header .b_searchboxForm{display:block;position:static;background-color:#FFFFFF;border:0;padding:0;margin:0;height:42px;}"
    ".b_searchboxSubmitWrapper{display:none;}"
    "#b_header .b_searchbox{display:block;width:100%;height:42px;min-width:0;padding:0 16px;margin:0;border:0;background-color:transparent;color:#222222;font-size:16px;line-height:24px;box-sizing:border-box;}"
    "#ScopeRow{display:block;background-color:#FFFFFF;border:0;padding:0 14px;height:auto;}"
    ".b_scopebar{display:block;margin:0;padding:0;line-height:20px;overflow:visible;}"
    ".b_scopebar ul{display:block;margin:0;padding:0 0 9px 0;height:auto;overflow:visible;white-space:normal;}"
    ".b_scopebar li{display:inline-block;margin:0 14px 0 0;padding:0;position:static;font-size:14px;line-height:20px;color:#4B5563;}"
    ".b_scopebar li.b_active{color:#111827;font-weight:bold;}"
    ".b_scopebar a{color:#4B5563;text-decoration:none;padding:0;}"
    "#b_content{background-color:#F3F4F6;padding-bottom:24px;}"
    "#b_results{background-color:#F3F4F6;padding:12px 12px 0 12px;}"
    "#b_results>.b_algo,#b_results>.b_ans{display:block;background-color:#FFFFFF;border:1px solid #E2E5E9;padding:14px 16px;margin:0 0 10px;}"
    "#b_results .b_tpcn{display:block;margin:0 0 4px 0;padding:0;border:0;}"
    "#b_results .b_tpcn .tpic{display:none;}"
    "#b_results .b_tpcn .tptxt{display:block;width:auto;}"
    "#b_results .b_tpcn .tptt{display:block;font-size:14px;line-height:20px;height:auto;color:#111111;font-weight:bold;margin:0 0 2px 0;}"
    "#b_results .b_tpcn .b_attribution{display:block;font-size:12px;line-height:16px;height:auto;color:#006621;padding:0;margin:0;border:0;width:auto;}"
    "#b_results .b_algoheader{display:block;margin:0;padding:0;}"
    "#b_results .b_algoheader a{display:block;color:#1A0DAB;text-decoration:none;padding:0;margin:0;}"
    "#b_results .b_algoheader h2{font-size:18px;line-height:24px;color:#1A0DAB;font-weight:bold;margin:0 0 6px 0;padding:0;}"
    "#b_results strong{font-weight:bold;}"
    "#b_results .b_caption{display:block;margin:0;padding:0;}"
    "#b_results .b_caption p{font-size:14px;line-height:21px;color:#4D5156;margin:0;padding:0;}"
    "#b_results a{color:#1A0DAB;text-decoration:none;}"
    // Bing homepage (hpapp): a clean centred wordmark and pill search box.
    ".hpapp,.hpapp .hp_body{display:block;position:static;width:auto;height:auto;margin:0;padding:0;background-color:#F5F7FA;color:#222222;}"
    ".hpapp #hp_app{display:block;width:auto;min-height:560px;background-color:#F5F7FA;}"
    ".hpapp #img_cont,.hpapp .shaders,.hpapp .dimmer,.hpapp .identity_wrapper,.hpapp #es_switch{display:none;}"
    ".hpapp #hdr{display:block;position:static;width:auto;height:auto;margin:0;padding:64px 0 26px 0;background-color:transparent;border:0;text-align:center;}"
    ".hpapp #headCont{display:block;width:auto;height:auto;margin:0;padding:0;text-align:center;}"
    ".hpapp h1.logo_cont{display:block;width:16%;height:34px;margin:0 0 0 42%;padding:0;position:static;background-color:transparent;}"
    ".hpapp .hpl{display:block;position:static;width:auto;height:auto;margin:0;padding:0;}"
    ".hpapp .hp_cont,.hpapp .sbox{display:block;position:static;width:auto;height:auto;margin:0;padding:0;background-color:transparent;border:0;}"
    ".hpapp #sb_form{display:block;position:static;width:66%;height:auto;margin:0 0 0 17%;padding:0;background-color:transparent;border:0;}"
    ".hpapp #sb_form_c{display:block;position:static;width:100%;height:auto;margin:0;padding:0;background-color:transparent;border:0;}"
    ".hpapp #sb_form_q{display:block;width:100%;height:46px;margin:0;padding:0 18px;border:0;background-color:transparent;color:#222222;font-size:16px;line-height:24px;box-sizing:border-box;text-align:left;}"
    ".hpapp #sb_form_go,.hpapp #search_icon,.hpapp #sw_as,.hpapp .clear,.hpapp .below_sbox,.hpapp #sb_hidden{display:none;}"
    ".hpapp .bottom_row,.hpapp .scroll_cont,.hpapp #vs_cont,.hpapp #footer{display:none;}";
// Bing's mobile search page uses <textarea class="b_searchbox"> for the query
// box. Rewrite it in place to an <input> with the same attributes so the
// lightweight renderer lays it out and paints its value like other inputs.
static void bing_textarea_to_input(void){
    char *p=net_html;
    while((p=strstr(p,"<textarea"))){
        char *gt=strchr(p,'>');if(!gt)break;
        char *end=strstr(gt+1,"</textarea>");if(!end)break;
        memcpy(p,"<input   ",9);
        for(char *q=gt+1;q<end;q++)*q=' ';
        memcpy(end,"           ",11);
        p=end+11;
    }
}
static void rerender_with_css(Tab *t){
    wd_reset(&t->page,"");
    // Bing's inline scripts build heavy client-side cards (dictionary answers,
    // suggestion lists) that exceed the embedded JS heap; its server HTML is
    // already complete, so render Bing pages without executing scripts.
    ns_skip_scripts=ci_has(net_host,"bing")?1:0;
    // Bing's homepage is fully covered by the compact fallback sheet; its
    // 50KB inline style block overrides it with desktop-grid rules, so skip it.
    ns_skip_inline_css=(ci_has(net_host,"bing")&&is_bing_home_html(net_html))?1:0;
    if(ci_has(net_host,"bing"))bing_textarea_to_input();
    if(ci_has(net_host,"bing")){
        unsigned cl=(css_text&&css_text_len)?css_text_len:0u;
        unsigned bl=(unsigned)(sizeof(bing_mobile_css)-1);
        char *tmp=(char*)malloc(cl+bl+1);
        if(tmp){
            if(cl)memcpy(tmp,css_text,cl);
            memcpy(tmp+cl,bing_mobile_css,bl);
            tmp[cl+bl]=0;
            wd_render_html_css(&t->page,net_html,tmp,cl+bl);
            free(tmp);
        }else wd_render_html_css(&t->page,net_html,css_text,css_text_len);
    }else wd_render_html_css(&t->page,net_html,css_text,css_text_len);
    if(!t->page.title[0])scpy(t->page.title,64,net_host[0]?net_host:"网页");
    t->animAt=st.uptime;
}
static void render_loaded_main(Tab *t){
    rerender_with_css(t);
    t->scroll=0;t->scrollTarget=0;t->scrollAt=st.uptime;
    net_error=0;t->extState=2;
    start_favicon(t);
}
static int try_pending_nav(void){
    if(net_pending){
        net_pending=0;
        int pi=net_pending_tab;
        if(pi>=0 && pi<tabN && ceq(tabs[pi].url,net_pending_url)){
            start_external(&tabs[pi]);
            return 1;
        }
    }
    return 0;
}
static void finish_css_background(void){
    net_loading=0;net_kind=0;
    css_shrink_buffer();
    if(try_pending_nav())return;
    int idx=net_tab;
    if(idx<0 || idx>=tabN || !ceq(tabs[idx].url,net_url))return;
    if(!net_page_shown){
        // First paint waits for the external CSS, so the loading page never
        // flashes an unstyled document; after the deadline partial CSS is used.
        render_loaded_main(&tabs[idx]);net_page_shown=1;
    }else if(css_text_len){
        rerender_with_css(&tabs[idx]);
    }
    start_favicon(&tabs[idx]);
}
static void request_css_next(void){
    while(css_cur<css_n && st.uptime<=css_deadline){
        if(!css_reserve_room(CSS_STEP)){finish_css_background();return;}
        CssReq *r=&css_reqs[css_cur];
        NetReq nr;memset(&nr,0,sizeof nr);
        nr.op=NET_OP_HTTP;
        scpy(nr.text,sizeof nr.text,r->host);
        scpy(nr.path,sizeof nr.path,r->path);
        nr.port=r->port;
        if(call(NETREQ,(u32)&nr)==0){
            net_loading=1;net_kind=1;net_animAt=st.uptime;
            return;
        }
        css_cur++;
    }
    finish_css_background();
}
static void start_external(Tab *t){
    if(net_loading){
        // Keep only the latest navigation; it starts as soon as the in-flight
        // request replies, so rapid address-bar submissions never stall.
        net_pending=1;net_pending_tab=(int)(t-tabs);
        scpy(net_pending_url,sizeof net_pending_url,t->url);
        return;
    }
    const char *u=t->url;
    int https=0;
    if(sw(u,"https://")){u+=8;https=1;}
    else if(sw(u,"http://"))u+=7;
    else {net_error=2;t->extState=3;build_external(t);return;}
    const char *p=u;int hn=0;
    while(*p && *p!='/' && *p!=':' && *p!='?' && *p!='#' && hn<127)net_host[hn++]=*p++;
    net_host[hn]=0;
    unsigned port=0;
    if(*p==':'){
        p++;while(*p>='0'&&*p<='9'){port=port*10+(unsigned)(*p-'0');p++;}
    }
    if(!port && https)port=443;
    char path[160];int pn=0;
    if(*p=='/'||*p=='?'||*p=='#'){
        if(*p=='?')path[pn++]='/';
        while(*p && *p!='#' && pn<159)path[pn++]=*p++;
    }else path[pn++]='/';
    path[pn]=0;
    if(!net_host[0]){net_error=2;t->extState=3;build_external(t);return;}
    NetReq nr;memset(&nr,0,sizeof nr);
    nr.op=NET_OP_HTTP;
    scpy(nr.text,sizeof nr.text,net_host);
    scpy(nr.path,sizeof nr.path,path);
    nr.port=port;
    if(call(NETREQ,(u32)&nr)!=0){net_error=2;t->extState=3;build_external(t);return;}
    net_loading=1;net_kind=0;net_tab=(int)(t-tabs);net_error=0;t->extState=1;
    if(t->favIcon){free(t->favIcon);t->favIcon=0;}
    t->favState=0;t->favHost[0]=0;t->favPath[0]=0;
    net_animAt=st.uptime;html_deadline=st.uptime+15000;css_deadline=0;net_page_shown=0;net_abandon=0;
    scpy(net_url,sizeof net_url,t->url);
    build_loading(t,net_host);
}
static void poll_network(void){
    if(!net_loading)return;
    if(!net_abandon && net_kind==1 && css_deadline && st.uptime>css_deadline){
        // Stop waiting for very slow sheets; whatever CSS has arrived is kept.
        net_abandon=1;
        if(!net_page_shown){
            int idx=net_tab;
            if(idx>=0 && idx<tabN && ceq(tabs[idx].url,net_url)){render_loaded_main(&tabs[idx]);net_page_shown=1;}
        }
        return;
    }
    if(!net_abandon && net_kind==0 && html_deadline && st.uptime>html_deadline){
        int idx=net_tab;
        if(idx>=0 && idx<tabN && ceq(tabs[idx].url,net_url)){
            Tab *t=&tabs[idx];
            t->extState=3;net_error=2;net_page_shown=1;
            build_notice(t,"加载超时",
                "<p>服务器响应超时，请检查网络或稍后重试。</p>"
                "<p><a href=\"statky://home\">返回主页</a> · <a href=\"statky://action/reload\">重新加载</a></p>");
            t->animAt=st.uptime;
        }
        net_abandon=1;
        return;
    }
    if(net_kind==2){
        if(!fav_raw){net_loading=0;net_kind=0;return;}
        NetReq rep;memset(&rep,0,sizeof rep);
        rep.buf=(u32)fav_raw;rep.cap=4608;
        if(call(NETPOLL,(u32)&rep)!=1)return;
        net_loading=0;net_kind=0;
        int idx=net_tab;
        if(idx>=0 && idx<tabN){
            Tab *t=&tabs[idx];
            if(ceq(t->url,net_url) && t->favState==2){
                unsigned fl=rep.len;if(fl>4608)fl=4608;
                if(rep.result==1 && fl>22){
                    u32 *px=(u32*)malloc(32*32*4);
                    if(px && decode_ico(fav_raw,fl,px)){t->favIcon=px;t->favState=3;}
                    else {if(px)free(px);t->favState=0;}
                } else t->favState=0;
            }
        }
        free(fav_raw);fav_raw=0;
        return;
    }
    NetReq rep;memset(&rep,0,sizeof rep);
    if(net_kind==1){
        if(!css_text){net_loading=0;net_kind=0;return;}
        unsigned off=css_text_len;
        rep.buf=(u32)(css_text+off);
        rep.cap=(u32)(css_text_cap-off-1);
    }else{
        rep.buf=(u32)net_html;rep.cap=(u32)NET_HTML_SIZE;
    }
    if(call(NETPOLL,(u32)&rep)!=1)return;
    if(net_abandon){
        net_abandon=0;net_loading=0;net_kind=0;
        try_pending_nav();
        return;
    }
    if(net_kind==1){
        if(rep.result==1 && rep.value>0 && rep.len>0){
            unsigned n=rep.len;
            unsigned room=css_text_cap-css_text_len-1;
            if(n>room)n=room;
            if(rep.len>room || rep.len>=CSS_NET_MAX){
                wd_set_css_warning("样式表超出可用内存或网络缓冲上限，已截断部分 CSS");
                css_truncated=1;
            }
            css_text_len+=n;css_text[css_text_len]=0;
        }
        css_cur++;
        if(css_text_len){
            int idx=net_tab;
            if(net_page_shown && idx>=0 && idx<tabN && ceq(tabs[idx].url,net_url) && css_cur+6>=css_n)
                rerender_with_css(&tabs[idx]);
        }
        if(st.uptime>css_deadline || css_cur>=css_n || css_truncated){
            finish_css_background();
            return;
        }
        request_css_next();
        return;
    }
    net_loading=0;
    if(try_pending_nav())return;
    int idx=net_tab;
    if(idx<0 || idx>=tabN || !ceq(tabs[idx].url,net_url))return;
    Tab *t=&tabs[idx];
    if(rep.result==1 && rep.value>0){
        unsigned n=rep.len;if(n>=NET_HTML_SIZE)n=NET_HTML_SIZE-1;
        net_html[n]=0;
        if(n>0){
            if(rep.port==443 && sw(t->url,"http://")){
                char nu[180];scpy(nu,sizeof nu,"https://");int k=slen(nu);scat(nu,sizeof nu,&k,t->url+7);scpy(t->url,sizeof t->url,nu);
            }
            css_free_all();wd_set_css_warning("");
            parse_css_links();
            parse_favicon_link(t);
            // Bing pages use the compact fallback sheet plus their own inline
            // CSS (homepage skips inline). Skipping external stylesheets avoids
            // blocked fetches and lets the site icon start right after paint.
            if(ci_has(net_host,"bing")){
                css_free_all();net_loading=0;net_kind=0;
                render_loaded_main(t);net_page_shown=1;
                return;
            }
            // Render the HTML immediately with whatever CSS is embedded; external
            // sheets are a bounded background enhancement, never a loading gate.
            if(css_n>0){
                // Keep the loading surface up while the compact stylesheet set
                // is fetched; finish_css_background() paints the styled page.
                net_page_shown=0;t->extState=1;t->animAt=st.uptime;
                css_deadline=st.uptime+12000;
                net_loading=1;net_kind=1;net_animAt=st.uptime;
                request_css_next();
                if(!net_loading)finish_css_background();
            }else{
                render_loaded_main(t);net_page_shown=1;
            }
            return;
        }
        t->extState=2;
        build_notice(t,"页面没有内容",
            "<p>服务器返回了空响应或该地址没有可显示的 HTML 内容。</p>"
            "<p><a href=\"statky://home\">返回主页</a></p>");
        t->animAt=st.uptime;
        return;
    }
    net_error=rep.result==2?3:2;t->extState=3;
    build_external(t);
    t->animAt=st.uptime;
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
        if(ceq(url+16,"play")){
            playerPlaying=1;playerPosMs=0;playerStartAt=st.uptime;playerDurMs=73000;playerLastDraw=st.uptime;
            load_url(t,"statky://player",1);return;
        }
        if(ceq(url+16,"player-toggle")){
            if(playerPlaying){
                playerPosMs=player_pos_ms();playerPlaying=0;
            }else{
                if(playerPosMs>= (unsigned)playerDurMs)playerPosMs=0;
                playerStartAt=st.uptime;playerPlaying=1;
            }
            load_inner(t);return;
        }
        if(ceq(url+16,"player-restart")){
            playerPosMs=0;playerStartAt=st.uptime;playerPlaying=1;
            load_inner(t);return;
        }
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
    t->animAt=st.uptime;t->extState=0;
    if(t->hasOpen){
        if(load_open_file(t)==0)return;
        build_notice(t,"无法读取本地文件",
            "<p>文件不存在、不可读，或路径超出 4 KiB 单次读取限制。</p>"
            "<p><a href=\"statky://home\">返回主页</a></p>");
        return;
    }
    if(!t->url[0] || ceq(t->url,"statky://home")){build_home(t);return;}
    if(ceq(t->url,"statky://settings")){build_settings(t);return;}
    if(ceq(t->url,"statky://player")){build_player_page(t);return;}
    if(ceq(t->url,"statky://downloads")){build_downloads(t);return;}
    if(ceq(t->url,"statky://about")){build_about(t);return;}
    if(sw(t->url,"statky://")){
        build_notice(t,"无法打开系统页面",
            "<p>未知的 statky:// 地址。系统页面只由 StatkyOS WebDeck 渲染。</p>"
            "<p><a href=\"statky://home\">返回主页</a></p>");
        return;
    }
    if(sw(t->url,"file:///")){
        if(load_local_file(t,t->url)==0)return;
        build_notice(t,"无法读取本地文件",
            "<p>文件不存在、不可读，或路径超出 4 KiB 单次读取限制。</p>"
            "<p><a href=\"statky://home\">返回主页</a> · <a href=\"file:///C:/System/Docs/demo.html\">打开示例页面</a></p>");
        return;
    }
    if(sw(t->url,"http://") || sw(t->url,"https://")){
        start_external(t);return;
    }
    build_notice(t,"无法打开地址",
        "<p>不支持的协议或地址格式。</p><p><a href=\"statky://home\">返回主页</a></p>");
}
static void resolve_href(const Tab *t,const char *raw,char *out,int max){
    if(raw[0]=='/' && raw[1]=='/'){
        const char *scheme=sw(t->url,"https://")?"https:":"http:";
        int k=0;out[0]=0;
        scat(out,max,&k,scheme);scat(out,max,&k,raw);
    }else if(raw[0]=='/'){
        const char *p=t->url;int k=0;out[0]=0;
        if(sw(p,"https://")){scat(out,max,&k,"https://");p+=8;}
        else if(sw(p,"http://")){scat(out,max,&k,"http://");p+=7;}
        else{scpy(out,max,raw);return;}
        while(*p&&*p!='/'&&k<max-1)out[k++]=*p++;
        out[k]=0;
        scat(out,max,&k,raw);
    }else scpy(out,max,raw);
}
static void goto_tab(Tab *t,const char *raw){
    editing=0;addrFresh=0;
    char resolved[180];resolve_href(t,raw,resolved,sizeof resolved);
    load_url(t,resolved,1);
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
    if(t->extState==1)return 3;
    if(t->extState==2)return 4;
    return 2;
}
static int badge_lock(Tab *t){return badge_kind(t)==4 && sw(t->url,"https://");}
static const char *badge_text(Tab *t){
    int k=badge_kind(t);
    if(k==0)return "StatkyOS WebDeck";
    if(k==1)return "站点规则";
    if(k==3)return "正在加载";
    if(k==4)return sw(t->url,"https://")?"":"不安全";
    return (!st.netPresent || !st.netLink)?"离线":"无法访问";
}
static u32 badge_bg(Tab *t){int k=badge_kind(t);return k==0?0xE7F3EC:k==1?0xFFF3D9:k==3?0xE8F1FB:k==4?(sw(t->url,"https://")?0xE7F3EC:0xFFF3D9):0xFDEBE9;}
static u32 badge_fg(Tab *t){int k=badge_kind(t);return k==0?0x107C41:k==1?0x8A5300:k==3?SV_ACCENT:k==4?(sw(t->url,"https://")?0x107C41:0x8A5300):0xC42B1C;}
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
static void draw_site_icon(Tab *t,int x,int y,int sz){
    if(t->favState==3 && t->favIcon){
        for(int dy=0;dy<sz;dy++)for(int dx=0;dx<sz;dx++){
            u32 c=t->favIcon[(dy*32/sz)*32+(dx*32/sz)];
            int a=(int)(c>>24);
            if(a>8)blend(x+dx,y+dy,c&0xFFFFFFu,a);
        }
        return;
    }
    char host[64];host_of(t->url,host,sizeof host);
    if(ci_has(host,"bing.com")){
        // Built-in Bing four-colour mark while the site's .ico is loading.
        int s=(sz-2)/2;
        box(x+1,y+1,s,s,2,0xF26522);
        box(x+2+s,y+1,s,s,2,0x8DC63F);
        box(x+1,y+2+s,s,s,2,0x00AEEF);
        box(x+2+s,y+2+s,s,s,2,0xFFC20E);
        return;
    }
    lib_icon(x,y,tab_icon_id(t),sz,SV_SUB);
}
static void draw_tabs(void){
    box(0,0,AW,AH,0,0xF8FAFD);
    // Edge-style immersive tab strip at the same 46px height as the standard
    // DWM caption so titles and window controls line up across all windows.
    box(0,0,AW,TAB_H,0,SV_MICA);
    int x=4;
    for(int i=0;i<tabN;i++){
        int w=tab_width(i),y=4,h=TAB_H-y;
        if(w<2){x+=w+8;continue;}
        int act=i==active;
        if(act && w>26){
            // Fluent/Chromium tab: rounded top corners, square bottom corners
            // flowing straight into the white toolbar below.
            box(x,y,w,h,10,SV_SURF);
            box(x,y+h-10,w,10,0,SV_SURF);
        }else if(act){
            box(x,y,w,h,4,SV_SURF);
        }else if(w>28){
            box(x+w+3,TAB_H/2-8,1,16,0,0xD5DEEA);
        }
        if(w>66){
            int iy=y+(h-20)/2;
            draw_site_icon(&tabs[i],x+10,iy,20);
            char title[64];fit_text(title,sizeof title,tabs[i].page.title[0]?tabs[i].page.title:"新标签页",w-58,0,0);
            label(x+34,iy+2,title,act?SV_TEXT:0x4A5563,0);
        }
        if(i!=closing && w>42){
            int cx=x+w-18,cy=(y+TAB_H)/2-1;
            line(cx,cy,cx+8,cy+8,act?0x5F6368:0x6B7684);
            line(cx+8,cy,cx,cy+8,act?0x5F6368:0x6B7684);
        }
        x+=w+8;
    }
    if(tabN<MAX_TABS && closing<0){
        int nx=x,ny=TAB_H/2-13;
        box(nx,ny,28,26,7,0xDCE6F2);
        box(nx+13,ny+6,2,14,1,0x3B4655);box(nx+7,ny+12,14,2,1,0x3B4655);
    }
    // Same caption glyph geometry as the standard DWM title bar.
    caption_controls(AW,TAB_H/2,0x3B4655);
}
// ---- address editing helpers ----------------------------------------------
static int addr_char_step(int pos,int dir){
    if(dir<0){if(pos>0){pos--;while(pos>0 && ((unsigned char)addr[pos]&0xC0)==0x80)pos--;}}
    else if(pos<addrN){pos++;while(pos<addrN && ((unsigned char)addr[pos]&0xC0)==0x80)pos++;}
    return pos;
}
static void addr_clear_selection(void){
    if(addrFresh){addrN=0;addr[0]=0;addrCur=0;addrFresh=0;}
}
static void addr_insert_bytes(const char *s,int len){
    addr_clear_selection();
    if(addrCur<0)addrCur=0;if(addrCur>addrN)addrCur=addrN;
    if(addrN+len>(int)sizeof addr-1)return;
    memmove(addr+addrCur+len,addr+addrCur,(size_t)(addrN-addrCur+1));
    for(int i=0;i<len;i++)addr[addrCur+i]=s[i];
    addrCur+=len;addrN+=len;
}
static void draw_toolbar(Tab *t){
    box(0,TAB_H,AW,BAR_H,0,SV_SURF);
    u32 nav=t->histPos>0?0x2F3B48:0xB4BEC9;
    nav_icon(8,NAV_Y,0,nav);
    nav_icon(48,NAV_Y,1,t->histPos+1<t->histN?0x2F3B48:0xB4BEC9);
    int loading=net_loading && !net_abandon && net_tab==active && net_kind!=2;
    if(loading)nav_reload(88,NAV_Y,SV_ACCENT,(int)((st.uptime/6)&15));
    else if(net_loading && net_kind==2 && net_tab==active && !net_abandon)lib_icon(88,NAV_Y,IL_REFRESH,20,0x2F3B48);
    else lib_icon(88,NAV_Y,IL_REFRESH,20,0x2F3B48);
    int ax=126,ay=FIELD_Y,aw=AW-170,ah=28;
    if(editing){
        int e=ease_out((int)(st.uptime-editAt),RING_ANIM_MS);
        u32 ring=mix(0xA9C6E8,SV_ACCENT,e);
        box(ax-2,ay-2,aw+4,ah+4,15,ring);
        box(ax,ay,aw,ah,13,SV_SURF);
    }else{
        box(ax,ay,aw,ah,14,0xDCE3EC);
        box(ax+1,ay+1,aw-2,ah-2,13,0xF3F6FA);
    }
    int lock=badge_lock(t);
    int bw=lock?26:wd_measure(badge_text(t),0)+16;
    if(lock){
        box(ax+7,ay+3,bw,22,11,badge_bg(t));
        lib_icon(ax+10,ay+4,IL_LOCK,20,badge_fg(t));
    }else{
        box(ax+7,ay+4,bw,20,10,badge_bg(t));
        label(ax+15,ay+4,badge_text(t),badge_fg(t),0);
    }
    int tx=ax+7+bw+7,tw=ax+aw-tx-12;
    char shown[200];
    if(editing){
        if(addrFresh)fit_text(shown,sizeof shown,t->url,tw-6,0,1);
        else fit_text(shown,sizeof shown,addr,tw-6,0,1);
    }else fit_text(shown,sizeof shown,t->url,tw-6,0,1);
    label(tx,ay+4,shown,editing?SV_TEXT:0x2B2B2B,0);
    if(editing){
        int cx=tx+wd_measure(shown,0);
        if(!addrFresh && addrCur<addrN){
            char pre[200];int n=addrCur;if(n>198)n=198;if(n<0)n=0;
            for(int i=0;i<n;i++)pre[i]=addr[i];pre[n]=0;
            int pw=wd_measure(pre,0);
            if(pw<tw-4)cx=tx+pw;
        }
        box(cx+2,ay+7,2,14,0,SV_ACCENT);
    }
    box(0,TAB_H+BAR_H-1,AW,1,0,0xE1E6EE);
}
static int max_scroll(Tab *t){
    return t->page.contentH>(AH-VIEW_Y)?t->page.contentH-(AH-VIEW_Y):0;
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
    box(0,VIEW_Y,AW,AH-VIEW_Y,0,t->page.bgColor);
    clip_to(surface,0,VIEW_Y,AW,AH,AW,AH);
    box(0,VIEW_Y,AW,AH-VIEW_Y,0,t->page.bgColor);
    int pe=ease_out((int)(st.uptime-t->animAt),PAGE_ANIM_MS);
    int poff=(256-pe)*16/256;
    wd_draw(&t->page,VIEW_Y+poff,(AH-VIEW_Y),t->scroll);
    set_clip(surface,0,0,0,0,0);
    if(maxScroll>0){
        unsigned age=st.uptime-t->scrollAt;
        int alpha=256;
        if(t->scroll==t->scrollTarget){
            if(age>=SCROLLBAR_FADE)alpha=0;
            else alpha=256*(int)(SCROLLBAR_FADE-age)/SCROLLBAR_FADE;
        }
        if(alpha>0){
            int sx=AW-9,sy=VIEW_Y+6,sh=(AH-VIEW_Y)-12;
            int th=sh*(AH-VIEW_Y)/t->page.contentH;if(th<30)th=30;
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
    editing=1;addrFresh=1;editAt=st.uptime;scpy(addr,sizeof addr,seed?seed:"");addrN=slen(addr);addrCur=addrN;
}
static int in_rect(int x,int y,int rx,int ry,int rw,int rh){return hit(x,y,rx,ry,rw,rh);}
static void click_at(int x,int y){
    Tab *t=&tabs[active];
    if(in_rect(x,y,126,FIELD_Y,AW-170,28)){
        start_edit(t->url);
        return;
    }
    editing=0;
    if(y<TAB_H){
        if(closing>=0)return;
        int tx=4;
        for(int i=0;i<tabN;i++){
            int tw=tab_width(i);
            if(in_rect(x,y,tx,4,tw,TAB_H-4)){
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
        if(x>=tx && x<tx+28 && y>=TAB_H/2-13 && y<=TAB_H/2+13 && tabN<MAX_TABS){
            Tab *nt=&tabs[tabN];
            memset(nt,0,sizeof *nt);
            tab_home(nt);tabN++;active=tabN-1;
            start_edit("");
            return;
        }
        return;
    }
    if(y>=TAB_H && y<TAB_H+BAR_H){
        if(in_rect(x,y,4,NAV_Y-4,36,32)){back(t);return;}
        if(in_rect(x,y,44,NAV_Y-4,36,32)){forward(t);return;}
        if(in_rect(x,y,84,NAV_Y-4,36,32)){reload(t);return;}
        return;
    }
    if(y>=VIEW_Y && y<AH){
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
    int c=(int)(e&0xffff);
    if(editing){
        if(c>=K_CTRL && c<K_CTRL+128){
            int k=c-K_CTRL;
            if(k=='a'||k=='A'){addrFresh=addrN>0;addrCur=addrN;return;}
            if(k=='u'||k=='U'){addrFresh=1;addrCur=addrN;return;}
            if(k=='c'||k=='C'){addrFresh=addrN>0;return;}
            return;
        }
        if(c==K_LEFT){if(addrFresh){addrFresh=0;addrCur=0;}else addrCur=addr_char_step(addrCur,-1);return;}
        if(c==K_RIGHT){if(addrFresh){addrFresh=0;addrCur=addrN;}else addrCur=addr_char_step(addrCur,1);return;}
        if(c==K_HOME){addrFresh=0;addrCur=0;return;}
        if(c==K_END){addrFresh=0;addrCur=addrN;return;}
        if(c==K_UP||c==K_DOWN)return;
        if(c==K_DELETE){
            if(addrFresh){addr_clear_selection();return;}
            if(addrCur<addrN){int nx=addr_char_step(addrCur,1);int d=nx-addrCur;memmove(addr+addrCur,addr+nx,(size_t)(addrN-nx+1));addrN-=d;}
            return;
        }
        if(c==10 || c==13){
            if(addrFresh && !addrN)scpy(addr,sizeof addr,t->url);
            editing=0;addrFresh=0;
            goto_tab(t,addr);
            return;
        }
        if(c==27){editing=0;addrFresh=0;return;}
        if(c==8 || c==127){
            if(addrFresh){addr_clear_selection();return;}
            if(addrCur>0){int pv=addr_char_step(addrCur,-1);int d=addrCur-pv;memmove(addr+pv,addr+addrCur,(size_t)(addrN-addrCur+1));addrN-=d;addrCur=pv;}
            return;
        }
        if((c>=32 && c<127) || (c>=0x80 && c<0x100)){
            char ch=(char)c;
            // Continue an externally supplied UTF-8 sequence byte by byte.
            addr_insert_bytes(&ch,1);
        }
        return;
    }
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
        int d=(e&WHEEL_UP)?-1:1;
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
    if(net_loading && !net_page_shown && !net_abandon)return 1;
    if(net_loading && net_tab==active && !net_abandon)return 1;
    if(closing>=0)return 1;
    for(int i=0;i<tabN;i++){
        if(st.uptime-tabs[i].bornAt<TAB_OPEN_MS)return 1;
    }
    Tab *t=&tabs[active];
    if(st.uptime-t->animAt<PAGE_ANIM_MS)return 1;
    if(editing && st.uptime-editAt<RING_ANIM_MS)return 1;
    if(t->scroll!=t->scrollTarget)return 1;
    if(max_scroll(t)>0 && st.uptime-t->scrollAt<SCROLLBAR_FADE)return 1;
    if(playerPlaying && ceq(t->url,"statky://player"))return 1;
    return 0;
}

static CursorZone bcz[CURSOR_ZONE_MAX];
static void bz_add(int *n,int x,int y,int w,int h,unsigned role){
    if(*n>=CURSOR_ZONE_MAX || w<=0 || h<=0)return;
    CursorZone *z=&bcz[(*n)++];
    z->x=x;z->y=y;z->w=w;z->h=h;z->role=role;
}
// Per-control cursor map: tab strip, toolbar, address bar and every link
// rectangle of the current WebDeck page.
static void browser_cursor_sync(void){
    int n=0;
    Tab *t=&tabs[active];
    int tx=4;
    for(int i=0;i<tabN;i++){
        int tw=tab_width(i);
        if(tw>=2)bz_add(&n,tx,4,tw,TAB_H-4,closing<0?CF_LINK:CF_UNAVAIL);
        tx+=tw+8;
    }
    if(tabN<MAX_TABS && closing<0)bz_add(&n,tx,TAB_H/2-13,28,26,CF_LINK);
    bz_add(&n,4,NAV_Y-4,36,32,t->histPos>0?CF_LINK:CF_UNAVAIL);
    bz_add(&n,44,NAV_Y-4,36,32,t->histPos+1<t->histN?CF_LINK:CF_UNAVAIL);
    bz_add(&n,84,NAV_Y-4,36,32,CF_LINK);
    bz_add(&n,126,FIELD_Y,AW-170,28,CF_TEXT);
    for(int i=t->page.count-1;i>=0 && n<CURSOR_ZONE_MAX;i--){
        WdItem *it=&t->page.item[i];
        if(it->kind!=WD_LINK || !it->href)continue;
        int y0=VIEW_Y+it->y-t->scroll,y1=y0+it->h;
        int x0=it->x,x1=it->x+it->w;
        if(y0<VIEW_Y)y0=VIEW_Y;
        if(y1>AH)y1=AH;
        if(x0<0)x0=0;
        if(x1>AW)x1=AW;
        if(x1>x0 && y1>y0)bz_add(&n,x0,y0,x1-x0,y1-y0,CF_LINK);
    }
    cursor_map(bcz,(unsigned)n,0);
}
// Reflow every tab after the logical window size changed: the layout engine
// reads the runtime viewport, so media queries, percentages and flex/grid
// rebuild at the new pixel size instead of stretching the old raster.
static void browser_resize(void){
    ns_view_w=AW;ns_view_h=AH;
    target(surface,AW,AH);
    for(int i=0;i<tabN;i++){
        Tab *t=&tabs[i];
        if(sw(t->url,"http://")||sw(t->url,"https://")){
            if(i==active && t->extState==2 && net_html[0])rerender_with_css(t);
            else if(i==active && t->extState==3)build_external(t);
            else if(i==active && t->extState==1)build_loading(t,net_host);
        }else load_inner(t);
        int mx=max_scroll(t);
        if(t->scroll>mx)t->scroll=mx;
        if(t->scrollTarget>mx)t->scrollTarget=mx;
        if(t->scroll<0)t->scroll=0;
        if(t->scrollTarget<0)t->scrollTarget=0;
        t->animAt=st.uptime;
    }
}
void app(void){
    net_html=(char*)malloc(NET_HTML_SIZE);
    if(!net_html)return;
    net_html[0]=0;
    if(create_window("StatkyOS WebDeck",AW,AH,21))return;
    target(surface,AW,AH);
    ns_view_w=AW;ns_view_h=AH;
    static WinStyle style={STYLE_FUSED,0xE9EFF7,0};
    call(STYLE,(u32)&style);
    call(QUERY,(u32)&st);
    memset(tabs,0,sizeof tabs);
    tab_home(&tabs[0]);
    tabN=1;active=0;
    scpy(addr,sizeof addr,tabs[0].url);addrN=slen(addr);
    editing=1;addrFresh=1;
    for(;;){
        call(QUERY,(u32)&st);
        if(client_sync(&AW,&AH))browser_resize();
        poll_network();
        if(net_loading && !net_abandon && (net_kind==0 || net_kind==1) && net_tab>=0 && net_tab<tabN && ceq(tabs[net_tab].url,net_url)
           && st.uptime-net_animAt>=3){
            net_animAt=st.uptime;
            build_loading(&tabs[net_tab],net_host);
        }
        // Self-drawn tab strip: publish where dragging may start.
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
        for(unsigned e;(e=call(EVENT,0));){
            if(e&RESIZED){if(client_sync(&AW,&AH))browser_resize();continue;}
            handle_event(e);
        }
        step_scroll(&tabs[active]);
        if(ceq(tabs[active].url,"statky://player") && playerPlaying && st.uptime-playerLastDraw>=30){
            playerLastDraw=st.uptime;
            if(player_pos_ms()>= (unsigned)playerDurMs){
                playerPlaying=0;playerPosMs=0;
            }
            build_player_page(&tabs[active]);
        }
        paint();
        call(COMMIT,(u32)surface);
        browser_cursor_sync();
        // Keep ~50 fps only while something is animating or scrolling; idle
        // pages stay fully event-driven.
        call(WAIT,frame_needed()?2:0);
    }
}