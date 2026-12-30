#pragma once
// Shared by Dwm and the kernel fallback. Keep to the 14px emergency font.
enum { REC_W=520, REC_H=208, REC_OK=1, REC_CLOSE=0, REC_NONE=-1 };
// All dialogs use the same geometry. A compositor failure has no close
// action because no desktop can handle input until it is restarted.
enum { DIALOG_SINGLE, DIALOG_CHOICE, DIALOG_REQUIRED };
static int dialog_hit(int x,int y,int mode){
    if(hit(x,y,REC_W-120,REC_H-50,96,34))return REC_OK;
    if(mode!=DIALOG_REQUIRED && hit(x,y,REC_W-46,0,46,44))return REC_CLOSE;
    if(mode==DIALOG_CHOICE && hit(x,y,REC_W-226,REC_H-50,96,34))return REC_CLOSE;
    return REC_NONE;
}
// Measure actual glyph advances and stop on a UTF-8 boundary.
static void dialog_line(int x,int y,const char **text,int limit,int last,u32 color){
    char part[260];int n=0,w=0;
    const char *p=*text;
    const u8 *atlas=font+4+2*(*(const int*)font);
    while(*p && n<255){
        const char *next=p;
        int advance=atlas[199*glyph(&next)];
        if(w+advance>limit-(last?16:0))break;
        w+=advance;
        while(p<next)part[n++]=*p++;
    }
    if(last && *p){part[n++]='.';part[n++]='.';part[n++]='.';}
    part[n]=0;*text=p;
    if(y>=0)label(x,y,part,color,0);
}
static void system_dialog(int x,int y,const char *title,const char *text,
                          const char *hint,unsigned kind,int mode){
    box(x-1,y-1,REC_W+2,REC_H+2,10,0xb9c3d2);
    box(x,y,REC_W,REC_H,9,WHITE);
    box(x,y,REC_W,44,9,0xf3f6fb);
    box(x,y+29,REC_W,15,0,0xf3f6fb);
    box(x,y+44,REC_W,1,0,LINE);
    dialog_line(x+18,y+11,&title,REC_W-72,1,INK);
    if(mode!=DIALOG_REQUIRED)for(int k=-5;k<=5;k++){
        dot(x+REC_W-23+k,y+22+k,INK);dot(x+REC_W-23+k,y+22-k,INK);
    }
    box(x+25,y+73,42,42,21,kind==MSG_ERROR?0xd93025:BLUE);
    if(kind==MSG_ERROR){
        // Exactly two uniform, antialiased strokes.
        nav_line(x+36,y+84,16,16,144,144,WHITE,11);
        nav_line(x+36,y+84,144,16,16,144,WHITE,11);
    }else{
        box(x+44,y+82,4,4,2,WHITE);
        box(x+44,y+90,4,15,2,WHITE);
    }
    if(hint){
        dialog_line(x+85,y+65,&text,REC_W-103,1,INK);
        dialog_line(x+85,y+97,&hint,REC_W-103,1,DIM);
    }else{
        const char *p=text;
        int lines=0;
        while(*p && lines<4){dialog_line(0,-1,&p,REC_W-103,0,INK);lines++;}
        for(int j=0;j<lines;j++)dialog_line(x+85,y+83-(lines-1)*10+21*j,&text,REC_W-103,j==3,INK);
    }
    box(x+1,y+REC_H-66,REC_W-2,1,0,0xe5e8ee);
    if(mode==DIALOG_CHOICE){
        box(x+REC_W-226,y+REC_H-50,96,34,5,LINE);
        box(x+REC_W-225,y+REC_H-49,94,32,4,WHITE);
        label(x+REC_W-192,y+REC_H-44,"关闭",INK,0);
    }
    box(x+REC_W-120,y+REC_H-50,96,34,5,BLUE);
    box(x+REC_W-119,y+REC_H-49,94,32,4,WHITE);
    label(x+REC_W-86,y+REC_H-44,"确定",INK,0);
}
static void recovery_box(int x,int y,const char *name,int failed,int allowClose){
    char text[128];int n=0;
    while(*name && n<80)text[n++]=*name++;
    const char *suffix=failed?" 发生了崩溃。":" 没有响应。";
    while(*suffix)text[n++]=*suffix++;
    text[n]=0;
    system_dialog(x,y,failed?"进程崩溃":"进程未响应",text,
        allowClose?"选择“确定”重新启动该进程，或选择“关闭”停止运行。":"按 Enter 或点击“确定”重新启动窗口管理器。",
        MSG_ERROR,allowClose?DIALOG_CHOICE:DIALOG_REQUIRED);
}
