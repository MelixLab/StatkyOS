#pragma once
#include "../abi.h"
extern const u8 font[];
enum { INK=0x162137, DIM=0x5b6a82, LINE=0xe4e9f1, BLUE=0x325ee8, WHITE=0xffffff, GREEN=0x078e79 };
static u32 *pixels;
static int width,height;
static void target(u32 *buf,int w,int h){pixels=buf;width=w;height=h;}
static int clamp(int a,int lo,int hi){return a<lo?lo:a>hi?hi:a;}
static int ab(int a){return a<0?-a:a;}
static int hit(int x,int y,int a,int b,int w,int h){return x>=a && y>=b && x<a+w && y<b+h;}
static u32 mix(u32 a,u32 b,unsigned t){
    u32 rb=(((a&0xff00ff)*(256-t)+(b&0xff00ff)*t)>>8)&0xff00ff;
    return rb|((((a&0xff00)*(256-t)+(b&0xff00)*t)>>8)&0xff00);
}
static void dot(int x,int y,u32 c){
    if((unsigned)x<(unsigned)width && (unsigned)y<(unsigned)height)pixels[y*width+x]=c;
}
static void blend(int x,int y,u32 c,int a){
    if((unsigned)x<(unsigned)width && (unsigned)y<(unsigned)height){
        u32 *p=pixels+y*width+x;*p=mix(*p,c,clamp(a,0,256));
    }
}
// Subpixel coverage at circular corners. Straight spans remain a single fill.
static int coverage(int x,int y,int r){
    if(x>=r || y>=r)return 256;
    int dx=r-x,dy=r-y;
    if(dx*dx+dy*dy<=r*r)return 256;
    if((dx-1)*(dx-1)+(dy-1)*(dy-1)>=r*r)return 0;
    int sum=0;
    for(int v=1;v<16;v+=2)for(int u=1;u<16;u+=2){
        int a=dx*16-u,b=dy*16-v;sum+=a*a+b*b<=r*r*256;
    }
    return sum*4;
}
static void box(int x,int y,int w,int h,int r,u32 c){
    if(w<=0 || h<=0)return;
    r=clamp(r,0,(w<h?w:h)/2);
    for(int j=0;j<h;j++){
        int dy=j<h/2?j:h-1-j,edge=dy<r?r:0;
        for(int k=0;k<edge;k++){
            int a=coverage(k,dy,r);
            blend(x+k,y+j,c,a);blend(x+w-1-k,y+j,c,a);
        }
        for(int k=edge;k<w-edge;k++)dot(x+k,y+j,c);
    }
}
static void line(int x,int y,int a,int b,u32 c){
    int dx=a-x,dy=b-y,n=ab(dx)>ab(dy)?ab(dx):ab(dy);
    if(!n){dot(x,y,c);return;}
    for(int i=0;i<=n;i++){
        int u=x*256+dx*i*256/n,v=y*256+dy*i*256/n;
        if(ab(dx)>=ab(dy)){blend(u>>8,v>>8,c,256-(v&255));blend(u>>8,(v>>8)+1,c,v&255);}
        else{blend(u>>8,v>>8,c,256-(u&255));blend((u>>8)+1,v>>8,c,u&255);}
    }
}
static void stroke(int x1,int y1,int x2,int y2,u32 c,int w){
    for(int o=0;o<w;o++)line(x1+o,y1,x2+o,y2,c);
}
static int isqrt(int v){int s=0;while((s+1)*(s+1)<=v)s++;return s;}
// Vector navigation glyphs: chevrons, up arrow and refresh ring.
static void nav_icon(int x,int y,int id,u32 c){
    int w=2;
    if(id==0||id==1){
        int a=x+1,b=x+15,mx=x+(id?9:7);
        if(id==1){int t=a;a=b;b=t;}
        stroke(a,y+1,mx,y+8,c,w);
        stroke(mx,y+8,a,y+15,c,w);
    }else if(id==2){
        int cx=x+8;
        stroke(cx,y+2,cx,y+14,c,w);
        stroke(cx,y+2,cx-6,y+8,c,w);
        stroke(cx,y+2,cx+6,y+8,c,w);
    }else{
        int r=7,cx=x+8,cy=y+8;
        for(int dx=-r;dx<=r;dx++){
            int dy=isqrt(r*r-dx*dx);
            if(!(dx>=2 && dy<r))for(int k=0;k<w;k++)blend(cx+dx+k,cy-dy,c,256);
            blend(cx+dx,cy+dy,c,256);
            blend(cx+dx,cy+dy+1,c,256);
        }
        // Arrowhead at the open upper-right end of the ring.
        stroke(cx+1,cy-4,cx+1,cy-9,c,w);
        stroke(cx+1,cy-9,cx+5,cy-7,c,w);
    }
}
static int glyph(const char **s){
    const u8 *p=(const u8*)*s;int k=*p++;
    if(k>=224){k=((k&15)<<12)|((p[0]&63)<<6)|(p[1]&63);p+=2;}
    else if(k>=192)k=((k&31)<<6)|(*p++&63);
    *s=(const char*)p;
    int lo=0,hi=*(const int*)font;const u16 *keys=(const u16*)(font+4);
    while(lo<hi){
        int mid=(lo+hi)/2;
        if(keys[mid]==k)return mid;
        if(keys[mid]<k)lo=mid+1;else hi=mid;
    }
    return 0;
}
static int label(int x,int y,const char *s,u32 color,int size){
    const int sizes[]={14,16,22,30};
    int count=*(const int*)font,w=sizes[size]+4,h=w+4;
    const u8 *start=font+4+count*2;
    for(int i=0;i<size;i++)start+=count*(1+(sizes[i]+4)*(sizes[i]+8)/2);
    while(*s){
        const u8 *p=start+glyph(&s)*(1+w*h/2);
        int advance=*p++;
        for(int j=0;j<h;j++)for(int i=0;i<w;i+=2){
            int a=*p++;
            if(a&240)blend(x+i,y+j,color,(a>>4)*17);
            if(a&15)blend(x+i+1,y+j,color,(a&15)*17);
        }
        x+=advance;
    }
    return x;
}
static int number(int x,int y,u32 v,const char *unit,u32 color,int size){
    char buf[12];int n=11;buf[n]=0;
    do{buf[--n]='0'+v%10;v/=10;}while(v);
    return label(label(x,y,buf+n,color,size),y,unit,color,size);
}
extern const u32 icons[];
static void icon(int x,int y,int id,int w){
    const int sizes[]={48,36,24,20};
    int off=0;
    for(int i=0;i<4 && sizes[i]!=w;i++)off+=10*sizes[i]*sizes[i];
    if(off>=10*(2304+1296+576+400) || id<0 || id>=10)return;
    const u32 *s=icons+off+id*w*w;
    for(int j=0;j<w;j++)for(int i=0;i<w;i++){
        u32 p=*s++;if(p>>24)blend(x+i,y+j,p&0xffffff,(p>>24)+1);
    }
}

