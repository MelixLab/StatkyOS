// Store.stx can only install single ELF files from the catalog or the launcher bridge.
// The personal disk is independent of the disposable system image.
// Keep original .deb bytes untouched. Bind cached metadata to the volume's
// file identity, length and first sector; never use it to authorize execution.
static void art_key(char *s,unsigned node,unsigned size,unsigned first){
    for(int j=0;j<24;j++){
        unsigned v=j<8?node:j<16?size:first;
        s[j]="0123456789abcdef"[(v>>(4*(j%8)))&15];
    }
    s[24]=0;
}
static int package_art(unsigned vol,unsigned node,AppArt *a,int save){
    if(vol!=1 || !node)return -1;
    unsigned fingerprint,size,first;
    if(fs_deb_key(node,&fingerprint,&size,&first)<0)return -1;
    char key[25];art_key(key,fingerprint,size,first);
    unsigned dir,idx;
    if(fs_lookup(1,"/StoreInfo",&dir)<0){
        if(!save || !can_perm(1,0,FM_WRITE))return -1;
        int d=fs_create(1,0,"StoreInfo",FS_DIR,effective_uid());if(d<0)return -1;dir=d;
    }
    if(save){
        if(!can_perm(1,dir,FM_WRITE))return -1;
        int f=fs_create(1,dir,key,FS_FILE,effective_uid());if(f<0)return -1;
        if(fs_write(1,f,a,sizeof *a)<0){fs_delete(1,f);return -1;}
        return 0;
    }
    if(fs_lookup_child(1,dir,key,&idx)<0 || !can_perm(1,idx,FM_READ) ||
       fs_read_at(1,idx,0,(u8*)a,sizeof *a) || a->magic!=ART_MAGIC)return -1;
    return 0;
}
static int store_action(FsReq *r){
    unsigned op=r->vol,dir=0,src=0,node=0;
    const char *folder="/StoreApps";
    // COM2 is dedicated to the store. COM1 remains the boot log.
    if(op==STORE_OPEN || op==STORE_READ){
        unsigned vol=op==STORE_OPEN?images[current].debVol:r->parent;
        unsigned file=op==STORE_OPEN?images[current].debNode:r->inode;
        if(!file || !can_perm(vol,file,FM_READ) || fs_attr(vol,file,r)<0 || r->type!=FS_FILE)return -1;
        unsigned len=0;while(len<27 && r->name[len])len++;
        if(len<5 || !device_path(r->name+len-4,".deb"))return -1;
        if(op==STORE_OPEN){r->parent=vol;r->inode=file;return 0;}
        if(r->count>=r->size)return -1;
        unsigned take=r->size-r->count;
        if(take>sizeof r->data)take=sizeof r->data;
        return fs_read_at(vol,file,r->count,(u8*)r->data,take)?-1:(int)take;
    }
    if(op==STORE_STAGE || op==STORE_PUBLISH || op==STORE_LIST){
        const char *dest=r->flags==1?folder:"/Downloads";
        if(fs_lookup(1,dest,&dir)<0){
            if(op!=STORE_STAGE || !can_write_vol(1) || !can_perm(1,0,FM_WRITE))return -1;
            int d=fs_create(1,0,dest+1,FS_DIR,effective_uid());
            if(d<0)return -1;
            dir=d;
        }
        if(op==STORE_LIST)return can_perm(1,dir,FM_READ)?fs_table(1,dir,r):-1;
        if(!can_write_vol(1) || !can_perm(1,dir,FM_WRITE))return -1;
        if(op==STORE_STAGE)return store_stage(current,dir,r->size,effective_uid());
        unsigned n=0;
        while(n<27 && r->name[n]){
            char c=r->name[n++];
            if(!(c>='a' && c<='z') && !(c>='0' && c<='9') && c!='-' && c!='+' && c!='.')return -1;
        }
        if(n<5 || r->name[n] || !device_path(r->name+n-4,r->flags==1?".elf":".deb") || !fs_lookup_child(1,dir,r->name,0))return -1;
        if(r->flags==1){
            u8 h[64];
            if(fs_read_at(1,r->inode,0,h,64) || h[0]!=127 || h[1]!='E' || h[2]!='L' || h[3]!='F' ||
               h[4]!=2 || h[5]!=1 || (h[16]!=2 && h[16]!=3) || h[17] || h[18]!=62 || h[19])return -1;
        }
        if(store_publish(current,r->inode,dir,r->name)<0)return -1;
        if(!r->flags && ((AppArt*)r->data)->magic==ART_MAGIC)
            package_art(1,r->inode,(AppArt*)r->data,1);
        logline(r->flags==1?"Store installed":"Store saved /home/Downloads");logline(r->name);
        return 0;
    }
    if(op==STORE_SEND || op==STORE_DATA){
        if(!r->size || r->size>sizeof r->data || inb(0x2fd)==255)return -1;
        if(op==STORE_SEND){
        outb(0x2f9,0);outb(0x2fb,128);outb(0x2f8,1);outb(0x2f9,0);
        outb(0x2fb,3);outb(0x2fa,7);outb(0x2fc,11);
        }
        for(unsigned j=0;j<r->size;j++){
            int n=50000;
            while(!(inb(0x2fd)&32))if(!--n)return -1;
            outb(0x2f8,r->data[j]);
        }
        return 0;
    }
    if(op==STORE_RECEIVE){
        unsigned n=0;
        for(int idle=0;n<sizeof r->data && idle<80;idle++){
            unsigned status=inb(0x2fd);
            if(status==255 || (status&2))return -1;
            if(status&1){r->data[n++]=inb(0x2f8);idle=0;}
            else if(!n)break;
        }
        return n;
    }
    unsigned catalog=0,sourceVol=2;
    if((op==STORE_SOURCE || op==STORE_ADD) && fs_lookup(2,"/Catalog",&catalog)<0)
        sourceVol=0;
    if(op<=STORE_INSTALLED){
        unsigned vol=op==STORE_SOURCE?sourceVol:1;
        r->count=0;
        if(fs_lookup(vol,op==STORE_SOURCE?"/Catalog":folder,&dir)<0)
            return vol==1 && can_perm(1,0,FM_READ)?0:-1;
        if(!can_perm(vol,dir,FM_READ))return -1;
        return fs_table(vol,dir,r);
    }
    char name[28];unsigned i=0;
    while(i<23 && r->name[i] && r->name[i]!='.'){
        char c=r->name[i];
        if(!((c>='a' && c<='z') || (c>='0' && c<='9') || c=='-' || c=='_' || c=='+'))return -1;
        name[i++]=c;
    }
    if(!i || i>22 || !device_path(r->name+i,".elf"))return -1;
    for(unsigned k=0;k<5;k++)name[i+k]=".elf"[k];
    if(op==STORE_ADD || op==STORE_DOWNLOAD){
        const u8 *payload=0;
        if(!can_write_vol(1))return -1;
        if(op==STORE_DOWNLOAD){
            if(!r->first || !r->size || r->size>524288 || !valid(r->first,r->size,0))return -2;
            payload=(const u8 *)(unsigned long)r->first;
        }else if(fs_lookup(sourceVol,"/Catalog",&catalog)<0 ||
           fs_lookup_child(sourceVol,catalog,name,&src)<0 || !can_perm(sourceVol,src,FM_READ) ||
           fs_attr(sourceVol,src,r)<0 || r->type!=FS_FILE)return -1;
        if(fs_lookup(1,folder,&dir)<0){
            if(!can_perm(1,0,FM_WRITE))return -1;
            int d=fs_create(1,0,"StoreApps",FS_DIR,effective_uid());
            if(d<0)return -4;
            dir=d;
        }
        if(!can_perm(1,dir,FM_WRITE) || !fs_lookup_child(1,dir,name,&node))return -1;
        int res=store_copy(sourceVol,src,dir,name,r->size,effective_uid(),payload);
        if(!res){logline("Store installed");logline(name);}
        return res;
    }
    if(fs_lookup(1,folder,&dir)<0 || fs_lookup_child(1,dir,name,&node)<0 ||
       !can_perm(1,node,FM_READ) || fs_attr(1,node,r)<0 || r->type!=FS_FILE)return -1;
    if(op==STORE_REMOVE && can_write_vol(1) && can_perm(1,node,FM_DELETE)){
        if(fs_delete(1,node)<0)return -3;
        logline("Store removed");logline(name);return 0;
    }
    if(op==STORE_RUN){
        SpawnReq app={1,node};
        logline("Store launch");logline(name);
        return spawn_file(&app,"")<0?-5:0;
    }
    return -1;
}
