// CLONE_VM | CLONE_VFORK | SIGCHLD on a single CPU. The caller is
// suspended in its own slot until exec or exit. Its address space remains
// active so posix_spawn's error word on the shared stack is observable.
static struct {
    Frame frame;
    LinuxState state;
    u64 fs,robust,clear;
    unsigned slot,pid;
    u8 fx[512] __attribute__((aligned(16)));
} spawn_parent;
static int spawning(void){return spawn_parent.slot && spawn_parent.slot==current;}
static s64 linux_spawn(Frame *f){
    unsigned m=MM(current),j=0;
    if(spawn_parent.slot || current!=m || x_active(&linux_state[m]))return -11;
    for(unsigned k=0;k<COUNT;k++)if(k!=m && tasks[k].alive && MM(k)==m)return -11;
    if(!f->rsi || (f->rsi&7) || !linux_range(f->rsi-8,8,1))return -14;
    while(j<COUNT && children[j].pid)j++;
    if(j==COUNT)return -11;
    spawn_parent.slot=m;spawn_parent.pid=stats.proc[m].instance;
    spawn_parent.fs=linux_fs[m];spawn_parent.clear=clear_tid[m];spawn_parent.robust=robust_head[m];
    copy(&spawn_parent.frame,f,sizeof *f);
    copy(&spawn_parent.state,&linux_state[m],sizeof(LinuxState));
    asm volatile("fxsave64 %0":"=m"(spawn_parent.fx)::"memory");
    unsigned pid=++instance;
    children[j]=(Child){spawn_parent.pid,pid,0,0};
    stats.proc[m].instance=linux_tid[m]=pid;
    clear_tid[m]=robust_head[m]=0;f->usp=f->rsi;
    return 0;
}
static unsigned spawn_return(Frame *f){
    unsigned m=current,pid=stats.proc[m].instance;
    unsigned brk=linux_state[m].brk;
    copy(&linux_state[m],&spawn_parent.state,sizeof(LinuxState));
    linux_state[m].brk=brk;
    copy(f,&spawn_parent.frame,sizeof *f);
    linux_fs[m]=spawn_parent.fs;set_msr(0xc0000100,spawn_parent.fs);
    clear_tid[m]=spawn_parent.clear;robust_head[m]=spawn_parent.robust;
    stats.proc[m].instance=linux_tid[m]=spawn_parent.pid;
    asm volatile("fxrstor64 %0"::"m"(spawn_parent.fx):"memory");
    spawn_parent.slot=0;
    return pid;
}
