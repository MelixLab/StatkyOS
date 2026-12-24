#include "ui.h"
static Stats st;
static u32 surface[CW*CH];
static int view;
static Clock rtc;
static unsigned lastRtc,rtcOk;
static long acc,val;
static char op;
static int fresh=1,err;
static const char *btn[]={"C","<","÷","×","7","8","9","-","4","5","6","+","1","2","3","=","+/-",".","0","="};
static int months[]={0,31,28,31,30,31,30,31,31,30,31,30,31};
static const char *wdnames[]={"日","一","二","三","四","五","六"};

static int twidth(const char *s,int size){
    const int sizes[]={14,16,22,30};
    int count=*(const int*)font,w=sizes[size]+4,h=w+4;
    const u8 *start=font+4+count*2;
    for(int i=0;i<size;i++)start+=count*(1+(sizes[i]+4)*(sizes[i]+8)/2);
    int x=0;
    while(*s){
        const u8 *p=(const u8*)s;int k=*p++;
        if(k>=224){k=((k&15)<<12)|((p[0]&63)<<6)|(p[1]&63);p+=2;}
        else if(k>=192)k=((k&31)<<6)|(*p++&63);
        s=(const char*)p;
        int lo=0,hi=count,idx=0;
        const u16 *keys=(const u16*)(font+4);
        while(lo<hi){
            int mid=(lo+hi)/2;
            if(keys[mid]==k){idx=mid;break;}
            if(keys[mid]<k)lo=mid+1;else hi=mid;
        }
        x+=start[idx*(1+w*h/2)];
    }
    return x;
}
static void center(int cx,int y,const char *s,u32 c,int size){label(cx-twidth(s,size)/2,y,s,c,size);}
static int seq(const char *a,const char *b){while(*a && *a==*b){a++;b++;}return *a-*b;}
static int sapp(char *d,int n,const char *s){while(*s)d[n++]=*s++;d[n]=0;return n;}
static void fmt(long v,char *o){
    char t[14];int n=0;unsigned long u=v<0?(unsigned long)(-v):(unsigned long)v;
    if(v<0)*o++='-';
    do{t[n++]='0'+u%10;u/=10;}while(u);
    while(n)*o++=t[--n];
    *o=0;
}
static long apply(long a,long b,char o){
    if(o=='+')return a+b;
    if(o=='-')return a-b;
    if(o=='*')return a*b;
    if(o=='/'){if(!b){err=1;return 0;}return a/b;}
    return b;
}
static void calc_clear(void){acc=val=0;op=0;fresh=1;err=0;}
static void calc_num(int d){
    if(err)calc_clear();
    if(fresh){val=d;fresh=0;}
    else if(val<100000000)val=val*10+d;
}
static void calc_op(char o){
    if(err)return;
    if(op && !fresh)val=apply(acc,val,op);
    acc=val;op=o;fresh=1;
}
static void calc_eq(void){
    if(err)return;
    if(op){val=apply(acc,val,op);op=0;}
    fresh=1;acc=val;
}
static void calc_press(const char *b){
    if(b[0]>='0' && b[0]<='9' && !b[1]){calc_num(b[0]-'0');return;}
    if(b[0]=='C' && !b[1]){calc_clear();return;}
    if(b[0]=='<' && !b[1]){if(!err && !fresh)val/=10;return;}
    if(b[0]=='+' && b[1]=='/' && !b[2]){if(!err){val=-val;}return;}
    if(b[0]=='+' && b[1]==0){calc_op('+');return;}
    if(b[0]=='-' && b[1]==0){calc_op('-');return;}
    if(b[0]=='='){calc_eq();return;}
    if(!seq(b,"×")){calc_op('*');return;}
    if(!seq(b,"÷")){calc_op('/');return;}
    if(b[0]=='.' && b[1]==0)return;
}
static void calc_key(unsigned k){
    char b[2]={0,0};
    if(k>='0' && k<='9'){b[0]=k;calc_press(b);}
    else if(k=='+'){calc_op('+');}
    else if(k=='-'){calc_op('-');}
    else if(k=='*'){calc_op('*');}
    else if(k=='/'){calc_op('/');}
    else if(k==10 || k=='='){calc_eq();}
    else if(k==8){if(!err && !fresh)val/=10;}
    else if(k==27 || k=='c' || k=='C'){calc_clear();}
}
static void calc_page(void){
    box(40,74,600,82,14,0xf4f7fd);
    if(op && !err){
        char e[20];int n=0;fmt(acc,e);for(;e[n];n++);e[n++]=' ';e[n++]=op;e[n]=0;
        label(58,83,e,DIM,0);
    }
    char buf[16];
    if(err){buf[0]='E';buf[1]=0;}
    else fmt(val,buf);
    int tw=twidth(buf,3);
    label(620-tw,98,buf,INK,3);
    for(int j=0;j<5;j++)for(int i=0;i<4;i++){
        int k=j*4+i;
        int x=40+i*152,y=162+j*52,w=140,h=46;
        const char *lab=btn[k];
        u32 fill=0xf1f5fc,txt=INK;
        if(!seq(lab,"=")){fill=BLUE;txt=WHITE;}
        else if(!seq(lab,"C")){fill=0xffedef;txt=0xc32943;}
        else if(!seq(lab,"+")||!seq(lab,"-")||!seq(lab,"×")||!seq(lab,"÷")||!seq(lab,"<")){fill=0xe8f0ff;txt=BLUE;}
        box(x,y,w,h,11,fill);
        center(x+w/2,y+10,lab,txt,2);
    }
    label(40,430,"支持键盘输入数字、加减乘除、回车与退格。",DIM,0);
}
static int is_leap(unsigned y){return (y%4==0 && y%100!=0)||y%400==0;}
static int weekday_of(unsigned y,unsigned m,unsigned d){
    static const int t[]={0,3,2,5,0,3,5,1,4,6,2,4};
    if(m<3)y--;
    return (y+y/4-y/100+y/400+t[m]+d)%7;
}
static void clock_page(void){
    char clock[]="00:00:00",date[40];
    unsigned y=rtcOk?rtc.year:2026,m=rtcOk?rtc.month:1,d=rtcOk?rtc.day:1;
    if(rtcOk){
        clock[0]='0'+rtc.hour/10;clock[1]='0'+rtc.hour%10;
        clock[3]='0'+rtc.minute/10;clock[4]='0'+rtc.minute%10;
        clock[6]='0'+rtc.second/10;clock[7]='0'+rtc.second%10;
    }else{
        unsigned t=st.uptime/100;
        clock[0]='0'+t/36000%10;clock[1]='0'+t/3600%10;clock[3]='0'+t/600%10;clock[4]='0'+t/60%10;clock[6]='0'+t%60/10;clock[7]='0'+t%10;
    }
    int n=0;
    static const char *ds[]={"","年","月","日"};
    char nb[6];
    unsigned nums[3]={y,m,d};
    for(int i=0;i<3;i++){
        int k=5,v=nums[i];nb[k]=0;do{nb[--k]='0'+v%10;v/=10;}while(v);
        n=sapp(date,n,nb+k);
        n=sapp(date,n,ds[i+1]);
        if(i<2)n=sapp(date,n," ");
    }
    box(34,78,300,300,16,0xf4f7fd);
    label(54,96,"当前时间",DIM,0);
    center(184,130,clock,INK,3);
    center(184,178,date,INK,1);
    char line[32];
    n=sapp(line,0,"星期");
    n=sapp(line,n,wdnames[weekday_of(y,m,d)]);
    center(184,212,line,BLUE,1);
    label(54,252,"运行时间",DIM,0);
    char up[]="00:00:00";unsigned t=st.uptime/100;
    up[0]='0'+t/36000%10;up[1]='0'+t/3600%10;up[3]='0'+t/600%10;up[4]='0'+t/60%10;up[6]='0'+t%60/10;up[7]='0'+t%10;
    label(160,252,up,INK,1);
    label(54,290,rtcOk?"时钟源：VM 实时时钟":"时钟源：系统运行时间",DIM,0);
    label(54,330,"日期与星期来自 CMOS 实时时钟。",DIM,0);

    box(352,78,294,300,16,0xf4f7fd);
    char head[40];n=0;
    {char b[10];int k=9;b[k]=0;unsigned v=y;do{b[--k]='0'+v%10;v/=10;}while(v);n=sapp(head,n,b+k);}
    n=sapp(head,n," 年 ");
    {char b[4];int k=3;b[k]=0;unsigned v=m;do{b[--k]='0'+v%10;v/=10;}while(v);n=sapp(head,n,b+k);}
    n=sapp(head,n," 月");
    label(372,94,head,INK,1);
    for(int i=0;i<7;i++)label(378+i*38,128,wdnames[i],DIM,0);
    unsigned dim=months[m];if(m==2 && is_leap(y))dim=29;
    int first=weekday_of(y,m,1);
    int today=(rtcOk && d==rtc.day && m==rtc.month && y==rtc.year)?(int)d:-1;
    for(int day=1;day<=(int)dim;day++){
        int cell=first+day-1;
        int col=cell%7,row=cell/7;
        int x=370+col*38,yy=158+row*36;
        if(day==today)box(x,yy,32,30,9,BLUE);
        char nb2[4];int k=3;nb2[k]=0;int v=day;do{nb2[--k]='0'+v%10;v/=10;}while(v);
        label(x+10,yy+7,nb2+k,day==today?WHITE:INK,0);
    }
}
static void tabs(void){
    const char *t[]={"计算器","时钟"};
    for(int i=0;i<2;i++){
        label(36+i*96,14,t[i],i==view?BLUE:DIM,1);
        if(i==view)box(32+i*96,50,42,3,1,BLUE);
    }
    box(0,53,CW,1,0,LINE);
    box(CW-118,22,7,7,3,GREEN);label(CW-103,14,"实时更新",DIM,0);
}
static void paint(void){
    box(0,0,CW,CH,0,WHITE);
    tabs();
    if(!view)calc_page();else clock_page();
}
static void click(int x,int y){
    if(y<54 && x>=18 && x<210){view=(x-18)/96;if(view>1)view=1;return;}
    if(!view && y>=162 && y<162+5*52 && x>=40 && x<40+4*152){
        int col=(x-40)/152,row=(y-162)/52;
        if((x-40)%152<140 && (y-162)%52<46)calc_press(btn[row*4+col]);
    }
}
void app(void){
    target(surface,CW,CH);
    for(;;){
        call(QUERY,(u32)&st);
        if(st.uptime-lastRtc>=100 || !rtcOk){
            if(!call(CLOCK,(u32)&rtc))rtcOk=1;
            lastRtc=st.uptime;
        }
        unsigned e;
        while((e=call(EVENT,0))){
            if(e&CLICK)click(e&4095,(e>>12)&4095);
            else calc_key(e&255);
        }
        paint();
        call(COMMIT,(u32)surface);call(WAIT,0);
    }
}
