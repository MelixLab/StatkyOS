#include "ui.h"
// Viewer 0.5: text editor opened through the file association registry.
static u32 surface[WIN_MAX_PIXELS];
static OpenReq pend;
static FsReq req;
static char name[28],text[4000];
static int size,loaded,caret,dirty,scrollLine,savedMsg;
static unsigned vol,ino;
static int AW=VW,AH=VH;
static const int LINE_H=22,TOP=70;
static int rows_v(void){int r=(AH-TOP-40)/LINE_H;return r>0?r:1;}

static int text_w(const char *s,int zh,int asc){
    int w=0;
    for(;*s;s++){u8 c=(u8)*s;if((c&0xc0)==0x80)continue;w+=c>=0x80?zh:asc;}
    return w;
}
static int putstr(char *d,int n,const char *s){
    while(*s && n<78)d[n++]=*s++;
    d[n]=0;return n;
}
static int putnum(char *d,int n,unsigned v){
    char b[10];int k=10;
    do{b[--k]='0'+v%10;v/=10;}while(v);
    while(k<10 && n<78)d[n++]=b[k++];
    return n;
}
static void insert_ch(char c){
    if(size>=3999)return;
    if(caret<0)caret=0;if(caret>size)caret=size;
    for(int i=size;i>caret;i--)text[i]=text[i-1];
    text[caret++]=c;size++;text[size]=0;dirty=1;savedMsg=0;
}
static void backspace(void){
    if(caret<=0 || caret>size)return;
    for(int i=caret-1;i<size-1;i++)text[i]=text[i+1];
    caret--;size--;text[size]=0;dirty=1;savedMsg=0;
}
static void caret_line_col(int *outLine,int *outCol){
    int line=0,col=0;
    for(int i=0;i<caret && i<size;i++){
        if(text[i]=='\n'){line++;col=0;}else col++;
    }
    *outLine=line;*outCol=col;
}
static void follow_caret(void){
    int line,col;caret_line_col(&line,&col);
    int rows=rows_v();
    int total=1;
    for(int i=0;i<size;i++)if(text[i]=='\n')total++;
    int max=total-rows;if(max<0)max=0;
    if(line<scrollLine)scrollLine=line;
    if(line>=scrollLine+rows)scrollLine=line-rows+1;
    if(scrollLine>max)scrollLine=max;
    if(scrollLine<0)scrollLine=0;
    (void)col;
}
static void save_file(void){
    if(!loaded)return;
    req.vol=vol;req.inode=ino;req.size=size;req.result=0;
    for(int i=0;i<size;i++)req.data[i]=text[i];
    req.data[size]=0;
    if(call(FSWRITE,(u32)&req) || req.result<0){savedMsg=-1;dialog("文件查看器","文件写入失败。",MSG_ERROR);return;}
    dirty=0;savedMsg=1;
}
static void paint(void){
    int rows=rows_v();
    box(0,0,AW,AH,0,WHITE);
    if(!loaded){
        label((AW-text_w("没有打开的文件",16,8))/2,190,"没有打开的文件",INK,1);
        label((AW-text_w("在文件管理器里右键文档并选择“打开方式”",16,8))/2,222,"在文件管理器里右键文档并选择“打开方式”",DIM,0);
        return;
    }
    label(26,15,name,INK,1);
    box(AW-136,8,88,30,10,BLUE);
    int stw=text_w("保存",16,8);
    label(AW-136+(88-stw)/2,12,"保存",WHITE,1);
    char info[40];int m=0;m=putnum(info,m,(unsigned)size);
    m=putstr(info,m," 字节");
    if(dirty)m=putstr(info,m,"  ·  已修改");
    int iw=text_w(info,14,8);
    label(AW-150-iw,17,info,DIM,0);
    box(0,46,AW,1,0,LINE);
    // Text area: draw each character at its own line and column, plus the caret.
    int line=0,col=0,maxcol=(AW-60)/8;
    for(int i=0;i<=size;i++){
        int row=line-scrollLine;
        if(i==caret && row>=0 && row<rows)
            box(26+col*8,TOP+row*LINE_H+2,2,18,0,BLUE);
        if(i==size)break;
        if(text[i]=='\n'){line++;col=0;continue;}
        if(row>=0 && row<rows && col<maxcol){
            char s[]={text[i],0};
            label(26+col*8,TOP+row*LINE_H,s,INK,0);
        }
        col++;
    }
    int total=1;
    for(int i=0;i<size;i++)if(text[i]=='\n')total++;
    box(0,AH-40,AW,1,0,LINE);
    const char *status=savedMsg<0?"写入失败":savedMsg?"已保存到磁盘":dirty?"按回车换行，点击“保存”写入磁盘":"点击正文即可编辑，修改后点击“保存”";
    label(26,AH-30,status,savedMsg<0?0xc32943:DIM,0);
    if(total>rows){
        int max=total-rows;
        box(AW-146,AH-34,34,26,8,0xeff3fa);
        label(AW-134,AH-30,"上",scrollLine>0?INK:0xa6b1c1,0);
        box(AW-106,AH-34,34,26,8,0xeff3fa);
        label(AW-94,AH-30,"下",scrollLine<max?INK:0xa6b1c1,0);
    }
}
static int caret_from_click(int x,int y){
    int rows=rows_v();
    if(y<TOP || y>=TOP+rows*LINE_H)return caret;
    int row=(y-TOP)/LINE_H;
    int want=scrollLine+row;
    int col=(x-26+4)/8;if(col<0)col=0;
    int line=0,i=0;
    while(i<size && line<want){
        if(text[i]=='\n')line++;
        i++;
    }
    int c=0;
    while(i<size && text[i]!='\n' && c<col){i++;c++;}
    return i;
}
static void viewer_cursor_sync(void){
    static CursorZone z[CURSOR_ZONE_MAX];int n=0;
    int rows=rows_v();
    if(!loaded){
        z[n++]=(CursorZone){(AW-text_w("在文件管理器里右键文档并选择“打开方式”",16,8))/2-8,216,text_w("在文件管理器里右键文档并选择“打开方式”",16,8)+16,32,CF_HELP};
    }else{
        z[n++]=(CursorZone){AW-136,8,88,30,CF_LINK};
        z[n++]=(CursorZone){0,TOP,AW,rows*LINE_H,CF_TEXT};
        z[n++]=(CursorZone){26,AH-30,AW-200,22,CF_HELP};
        int total=1;
        for(int i=0;i<size;i++)if(text[i]=='\n')total++;
        if(total>rows){
            int max=total-rows;
            z[n++]=(CursorZone){AW-146,AH-34,34,26,scrollLine>0?CF_LINK:CF_UNAVAIL};
            z[n++]=(CursorZone){AW-106,AH-34,34,26,scrollLine<max?CF_LINK:CF_UNAVAIL};
        }
    }
    cursor_map(z,(unsigned)n,0);
}
void app(void){
    RegReq reg;
    reg.ext[0]='.';reg.ext[1]='t';reg.ext[2]='x';reg.ext[3]='t';reg.ext[4]=0;
    call(REGISTER,(u32)&reg);
    for(;;){
        int changed=client_sync(&AW,&AH);
        target(surface,AW,AH);
        if(changed && loaded)follow_caret();
        unsigned e;
        pend.result=0;
        if(!call(GETOPEN,(u32)&pend) && pend.result==0){
            int i=0;while(i<27 && pend.name[i]){name[i]=pend.name[i];i++;}name[i]=0;
            vol=pend.vol;ino=pend.inode;
            req.vol=vol;req.inode=ino;req.size=0;req.result=0;
            if(!call(FSREAD,(u32)&req) && req.result>=0){
                size=req.result;if(size>3999)size=3999;
                for(int k=0;k<size;k++)text[k]=req.data[k];
                text[size]=0;scrollLine=0;
            }else{size=0;text[0]=0;scrollLine=0;dialog(name,"找不到文件或无法读取文件。",MSG_ERROR);}
            caret=size;dirty=0;savedMsg=0;loaded=1;
        }
        while((e=call(EVENT,0))){
            if(e&RESIZED){client_sync(&AW,&AH);target(surface,AW,AH);if(loaded)follow_caret();continue;}
            if(e&CLICK){
                int x=e&4095,y=(e>>12)&4095;
                if(!loaded)continue;
                if(hit(x,y,AW-136,8,88,30)){save_file();continue;}
                if(hit(x,y,AW-146,AH-34,34,26)){scrollLine--;follow_caret();continue;}
                if(hit(x,y,AW-106,AH-34,34,26)){scrollLine++;follow_caret();continue;}
                if(y>=TOP && y<TOP+rows_v()*LINE_H){caret=caret_from_click(x,y);follow_caret();}
                continue;
            }
            if(!loaded)continue;
            if(e==8){backspace();follow_caret();}
            else if(e==10){insert_ch('\n');follow_caret();}
            else if(e>=32 && e<127){insert_ch((char)e);follow_caret();}
        }
        paint();call(COMMIT,(u32)surface);viewer_cursor_sync();call(WAIT,0);
    }
}
