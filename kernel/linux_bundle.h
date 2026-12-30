// Private shared objects appended after the executable's PT_LOAD ranges.
// The footer and every extent are bounded by the pinned executable file.
// Recognize only explicitly tagged metadata on ELF files. The Store appends
// it after any private library directory so ordinary Linux tools ignore it.
static AppArt runningArt[LINUX_OWNERS-APP_FIRST];
static unsigned artSerial;
static int read_art(unsigned vol,unsigned node,AppArt *out){
    unsigned size=fs_size(vol,node),magic=0;
    if(size<sizeof *out+64 || fs_read_at(vol,node,0,(u8*)&magic,4) || magic!=0x464c457fu ||
       fs_read_at(vol,node,size-4,(u8*)&magic,4) || magic!=ART_MAGIC ||
       fs_read_at(vol,node,size-sizeof *out,(u8*)out,sizeof *out) || out->magic!=ART_MAGIC)return -1;
    out->title[63]=out->summary[127]=out->version[23]=0;
    return 0;
}
static void art_start(unsigned i){
    if(i<APP_FIRST || i>=LINUX_OWNERS)return;
    AppArt *a=&runningArt[i-APP_FIRST];
    a->magic=a->hasIcon=0;a->title[0]=0;
    unsigned node;
    if(!fs_lookup(images[i].vol,images[i].path,&node) && !read_art(images[i].vol,node,a))
        logline("Linux application metadata loaded");
}
static void linux_window_spec(unsigned m,WindowSpec *spec){
    if(m<APP_FIRST || m>=LINUX_OWNERS)return;
    AppArt *a=&runningArt[m-APP_FIRST];
    if(a->magic!=ART_MAGIC)return;
    if(a->hasIcon)spec->icon=ART_DYNAMIC|(++artSerial&0x7fffffff);
    if(a->title[0] && !message_string(spec->title,a->title,sizeof spec->title))spec->title[0]=0;
}
static unsigned x_atom(const char *text){
    unsigned h=2166136261u;while(*text)h=(h^(u8)*text++)*16777619u;
    h&=0x01ffffffu;return h<4096?h+4096:h;
}
static void x_art(unsigned m,const u8 *p,unsigned n){
    if(m<APP_FIRST || m>=LINUX_OWNERS || n<24 || p[1])return;
    unsigned key=*(const u32*)(p+8),count=*(const u32*)(p+20);
    AppArt *a=&runningArt[m-APP_FIRST];
    if(key==x_atom("_NET_WM_ICON") && p[16]==32 && count<=(n-24)/4){
        const u32 *v=(const u32*)(p+24),*best=0;
        unsigned bw=0,bh=0,score=~0u;
        for(unsigned k=0;k+2<=count;){
            unsigned w=v[k++],h=v[k++];
            if(!w || !h || w>4096 || h>4096 || w*h>count-k)return;
            unsigned cost=w>=32?w-32:4096-w;
            if(cost<score){best=v+k;bw=w;bh=h;score=cost;}
            k+=w*h;
        }
        if(!best)return;
        for(unsigned y=0;y<32;y++)for(unsigned x=0;x<32;x++){
            u32 c=best[((2*y+1)*bh/64)*bw+(2*x+1)*bw/64];
            a->pixels[y*32+x]=((c>>16)&0xf000)|((c>>12)&0xf00)|((c>>8)&0xf0)|((c>>4)&15);
        }
        a->hasIcon=1;
    }else if((key==39 || key==x_atom("WM_NAME") || key==x_atom("_NET_WM_NAME")) &&
             p[16]==8 && count && count<=n-24){
        unsigned len=count<39?count:39;
        if(len<count)while(len && (p[24+len]&192)==128)len--;
        char name[40];copy(name,p+24,len);name[len]=0;
        if(!message_string(a->title,name,sizeof a->title)){a->title[0]=0;return;}
    }else return;
    a->magic=ART_MAGIC;
    linux_window_spec(m,&apps.slot[m].window);
    if(stats.proc[m].updates){stats.proc[m].updates++;tasks[0].sleeping=0;}
}
#define BUNDLE_FILE 0x80000000u
typedef struct {char name[64];unsigned offset,size;} BundleRecord;
// Single CPU, kernel syscalls run with interrupts masked. Cache one table
// rather than reserving a full copy for every process and its fork state.
static BundleRecord bundleCache[96];
static unsigned cacheNode;
static int bundle_load(LinuxState *s){
    if(!s->libs)return 0;
    if(cacheNode==s->bundle)return 1;
    cacheNode=0;
    if(fs_read_at(1,s->bundle,s->libTable,(u8*)bundleCache,s->libs*72))return 0;
    for(unsigned k=0;k<s->libs;k++){
        BundleRecord *r=&bundleCache[k];
        if(r->name[63] || r->offset>s->libTable || r->size>s->libTable-r->offset)return 0;
    }
    cacheNode=s->bundle;return 1;
}
static void bundle_start(unsigned i){
    LinuxState *s=&linux_state[i];
    art_start(i);
    s->bundle=s->libs=0;
    unsigned node;
    if(images[i].vol!=1 || fs_lookup(1,images[i].path,&node)<0)return;
    unsigned size=fs_size(1,node),tail[2];
    if(i>=APP_FIRST && i<LINUX_OWNERS && runningArt[i-APP_FIRST].magic==ART_MAGIC)size-=sizeof(AppArt);
    if(size<72 || fs_read_at(1,node,size-8,(u8*)tail,8) || tail[0]!=0x314c5453 ||
       !tail[1] || tail[1]>96 || tail[1]*72>size-8)return;
    s->libTable=size-8-tail[1]*72;
    s->bundle=node;s->libs=tail[1];cacheNode=0;
    if(!bundle_load(s)){s->bundle=s->libs=0;return;}
    logline("Store private libraries ready");
}
static unsigned bundle_find(const char *path){
    LinuxState *s=&linux_state[MM(current)];
    if(!bundle_load(s))return 0;
    const char *dirs[]={"/lib/x86_64-linux-gnu/","/usr/lib/x86_64-linux-gnu/","/lib/","/usr/lib/","/lib64/"};
    for(unsigned d=0;d<5;d++){
        unsigned j=0;while(dirs[d][j] && path[j]==dirs[d][j])j++;
        if(dirs[d][j])continue;
        for(unsigned k=0;k<s->libs;k++){
            const char *name=bundleCache[k].name;
            unsigned n=0;while(name[n] && name[n]!='/' && name[n]==path[j+n])n++;
            if(n && !name[n] && !path[j+n])return BUNDLE_FILE|k;
        }
    }
    return 0;
}
static unsigned linux_disk_size(unsigned node){
    if(!(node&BUNDLE_FILE))return fs_size(0,node);
    LinuxState *s=&linux_state[MM(current)];
    unsigned k=node^BUNDLE_FILE;
    return k<s->libs && bundle_load(s)?bundleCache[k].size:0;
}
static int linux_disk_read(unsigned node,unsigned off,u8 *buf,unsigned len){
    if(!(node&BUNDLE_FILE))return fs_read_at(0,node,off,buf,len);
    LinuxState *s=&linux_state[MM(current)];
    unsigned k=node^BUNDLE_FILE;
    if(k>=s->libs || !bundle_load(s) || off>bundleCache[k].size || len>bundleCache[k].size-off)return -1;
    return fs_read_at(1,s->bundle,bundleCache[k].offset+off,buf,len);
}
