// Per-process fbdev and absolute pointer. No physical device or global input access.
enum { FB_WIDTH=800, FB_HEIGHT=464, FB_BYTES=FB_WIDTH*FB_HEIGHT*4 };
_Static_assert(FB_BYTES<=0x200000 && FB_WIDTH<=TW && FB_HEIGHT<=APP_MAX_H,"surface bounds");
static int device_path(const char *s,const char *t){
    while(*s && *s==*t){s++;t++;}
    return *s==*t;
}
static s64 fb_ioctl(u64 op,u64 ptr){
    if(op!=0x4600 && op!=0x4602)return -25;
    unsigned bytes=op==0x4600?160:80;
    if(!linux_range(ptr,bytes,1))return -14;
    unsigned *v=(void*)ptr;
    for(unsigned j=0;j<bytes/4;j++)v[j]=0;
    if(op==0x4600){ // fb_var_screeninfo, XRGB8888
        v[0]=v[2]=FB_WIDTH;v[1]=v[3]=FB_HEIGHT;v[6]=32;
        v[8]=16;v[11]=8;v[9]=v[12]=v[15]=8;
    }else{ // x86-64 fb_fix_screeninfo
        copy(v,"Statky",7);v[6]=FB_BYTES;v[9]=2;v[12]=FB_WIDTH*4;
    }
    return 0;
}
static s64 fb_write(LinuxFile *fd,u64 ptr,u64 count){
    if(!fd->writable)return -9;
    if(!count)return 0;
    if(fd->pos>=FB_BYTES)return -28;
    if(count>FB_BYTES-fd->pos)count=FB_BYTES-fd->pos;
    if(!linux_range(ptr,count,0))return -14;
    if(!stats.proc[current].updates){
        WindowSpec spec={FB_WIDTH,FB_HEIGHT,8,{0}};
        copy(&apps.slot[current].window,&spec,sizeof spec);
        if(count<FB_BYTES)for(unsigned i=0;i<FB_BYTES/4;i++)((u32*)PKGSURF)[i]=0;
    }
    copy((void*)(PKGSURF+fd->pos),(void*)ptr,count);
    fd->pos+=count;
    heartbeat[current]=ticks;pending[current]=0;
    stats.late&=~(1u<<current);stats.ask&=~(1u<<current);
    stats.proc[current].updates++;tasks[0].sleeping=0;
    return count;
}
typedef struct {u64 sec,usec;u16 type,code;int value;} LinuxInput;
static s64 pointer_read(Frame *f,LinuxFile *fd,u64 ptr,u64 bytes){
    if(!bytes)return 0;
    if(bytes<sizeof(LinuxInput))return -22;
    LinuxState *l=&linux_state[current];
    heartbeat[current]=ticks;pending[current]=0;
    while(!l->remaining && head[current]!=tail[current]){
        unsigned e=events[current][head[current]];
        head[current]=(head[current]+1)&63;
        if(e&CLICK){l->click=e;l->remaining=6;}
    }
    if(!l->remaining){
        if(fd->nonblock)return -11;
        // Retry the two-byte SYSCALL (read = 0) when POST_EVENT wakes us.
        f->ip-=2;wakeAt[current]=0;tasks[current].sleeping=1;return 0;
    }
    unsigned n=l->remaining;
    if(n>bytes/sizeof(LinuxInput))n=bytes/sizeof(LinuxInput);
    if(!linux_range(ptr,n*sizeof(LinuxInput),1))return -14;
    const unsigned types[]={3,3,1,0,1,0},codes[]={0,1,272,0,272,0};
    unsigned values[]={l->click&4095,(l->click>>12)&4095,1,0,0,0};
    for(unsigned j=0;j<n;j++){
        unsigned i=6-l->remaining--;
        LinuxInput ev={ticks/100,ticks%100*10000,types[i],codes[i],values[i]};
        copy((void*)(ptr+j*sizeof ev),&ev,sizeof ev);
    }
    return n*sizeof(LinuxInput);
}
