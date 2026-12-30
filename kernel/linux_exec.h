// Build the replacement in an unused slot so a loader error leaves the
// calling image executable. Only files resolved beneath /Linux are eligible.
static int exec_vector(u64 vec,unsigned *count){
    *count=0;
    if(!vec)return 0;
    for(;;){
        if(!linux_range(vec,8,0))return -14;
        u64 str=*(u64*)vec;
        if(!str)return 0;
        unsigned index=exec_args.argc+exec_args.envc;
        if(index>=64)return -7;
        unsigned off=exec_args.size;
        int n=linux_path_read(str,exec_args.data+off,sizeof exec_args.data-off);
        if(n<0)return n==-36?-7:n;
        exec_args.off[index]=off;exec_args.size+=n+1;
        (*count)++;vec+=8;
    }
}
static s64 linux_exec(u64 path,u64 argv,u64 env){
    unsigned m=MM(current);
    if(m!=current || x_active(&linux_state[m]))return -38;
    for(unsigned j=0;j<COUNT;j++)if(j!=m && tasks[j].alive && MM(j)==m)return -38;
    char full[128]="/Linux";
    int n=linux_path_read(path,full+6,sizeof full-6);
    if(n<0)return n;
    if(!n || full[6]!='/')return -2;
    unsigned node,check,vol=0;
    int rc;
#ifdef LINUX_TRACE
    logline(full);
#endif
    if(device_path(full+6,"/proc/self/exe") || (images[m].vol && device_path(full+6,images[m].path))){
        vol=images[m].vol;
        n=0;while(images[m].path[n])n++;
        copy(full,images[m].path,n+1);
        if(fs_lookup(vol,full,&node)<0)return -2;
    }else{
        rc=linux_resolve(-100,path,0,&node,0);
        if(rc)return rc;
        if(fs_lookup(0,full,&check)<0 || check!=node)return -13;
        n+=6;
    }
    u8 magic[4];
    if(fs_read_at(vol,node,0,magic,4)<0 || magic[0]!=127 || magic[1]!='E' ||
       magic[2]!='L' || magic[3]!='F')return -8;
    exec_args.size=exec_args.argc=exec_args.envc=0;
    rc=exec_vector(argv,&exec_args.argc);if(rc)return rc;
    if(!exec_args.argc){
        exec_args.argc=1;exec_args.off[0]=0;exec_args.data[0]=0;exec_args.size=1;
    }
    rc=exec_vector(env,&exec_args.envc);if(rc)return rc;
    unsigned t=APP_FIRST;
    for(;t<LINUX_OWNERS;t++){
        if(t==SVC_SLOT || t==BROWSER_SLOT || tasks[t].alive || MM(t)!=t || linux_state[t].brk)continue;
        if((stats.ask|stats.failed|stats.late)&taskbit(t))continue;
        if(slab_base(t)/1024+SIZE/1024>mem_total_kb)return -12;
        break;
    }
    if(t==LINUX_OWNERS)return -11;
    images[t].vol=vol;images[t].args[0]=0;
    copy(images[t].path,full,n+1);
    const char *leaf=full;
    for(const char *s=full;*s;s++)if(*s=='/')leaf=s+1;
    if(!message_string(apps.slot[t].name,leaf,sizeof apps.slot[t].name))return -36;
    exec_args.active=1;
    create(t,0,0,0);
    exec_args.active=0;
    if(!tasks[t].alive)return -8;
    LinuxState *old=linux_state+m,*next=linux_state+t;
    unsigned base=next->base,brk=next->brk,map=next->map,heap=next->heap;
    copy(next,old,sizeof *next);
    next->base=base;next->brk=brk;next->heap=heap;next->map=map;
    next->remaining=next->click=0;
    for(unsigned j=1;j<=64;j++)if(next->sigact[j]!=1)next->sigact[j]=0;
    for(unsigned j=0;j<LINUX_FILES;j++)if(next->cloexec[j]){
        next->files[j].open=0;next->cloexec[j]=0;
    }
    stats.proc[t].instance=apps.slot[t].instance=linux_tid[t]=stats.proc[m].instance;
    tasks[t].priv=tasks[m].priv;
    if(spawning()){logline("Linux spawn committed");return spawn_return(tasks[m].saved);}
    linux_release(m);
    tasks[m].alive=stats.proc[m].alive=pending[m]=0;
    linux_tid[m]=clear_tid[m]=robust_head[m]=0;
    logline("Linux exec committed");
    return 0;
}
