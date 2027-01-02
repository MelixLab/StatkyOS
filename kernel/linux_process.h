// Single-CPU fork. Snapshot resident pages; untouched VMAs remain lazy.
// The two supervisor-only scratch mappings are removed before returning to user mode.
typedef struct { unsigned parent,pid,status,done; } Child;
static Child children[COUNT];
static int fork_frame(unsigned m,u64 old,u64 *dst,unsigned fixed){
    (void)fixed;
    u64 src=old&~4095ull,pa=frame_alloc();
    if(!pa)return 0;
    map_page2m(&tasks[m],0x3000000,src,0x83);
    map_page2m(&tasks[m],0x3200000,pa,0x83);
    image_flush(0x3000000);image_flush(0x3200000);
    u64 a=0x3000000+(src&0x1fffff),b=0x3200000+(pa&0x1fffff),n=512;
    asm volatile("rep movsq":"+S"(a),"+D"(b),"+c"(n)::"memory");
    *dst=pa|(old&(vm_nx|4095ull));return 1;
}
static u64 fork_high_table(unsigned m,unsigned t,u64 src,int shift){
    u64 dst=frame_alloc();if(!dst)return 0;
    u64 *d=kmap_phys64(dst);
    for(unsigned k=0;k<512;k++)d[k]=0;
    unmap_scratch();
    for(unsigned j=0;j<512;j++){
        u64 old=pt_read(src,j);if(!old)continue;
        u64 nv;
        if(shift>12){
            nv=fork_high_table(m,t,old&~4095ull,shift-9);
            if(!nv)return 0;
            nv|=7;
        }else{
            u64 pa;
            if(!fork_frame(m,old,&pa,0))return 0;
            nv=pa|(old&(vm_nx|4095ull));
            high_pages[t]++;
        }
        pt_write(dst,j,nv);
    }
    return dst|7;
}
static void child_finish(unsigned m,unsigned status){
    unsigned pid=stats.proc[m].instance;
    for(unsigned j=0;j<COUNT;j++){
        Child *ch=children+j;
        if(ch->parent==pid)*ch=(Child){0};
        else if(ch->pid==pid && ch->parent){
            ch->status=status;ch->done=1;
            for(unsigned k=1;k<COUNT;k++)if(tasks[k].alive && wait_kind[k]==7 &&
                stats.proc[MM(k)].instance==ch->parent){
                tasks[k].sleeping=0;wait_kind[k]=0;
            }
        }
    }
}
static unsigned linux_parent(unsigned m){
    for(unsigned j=0;j<COUNT;j++)if(children[j].pid==stats.proc[m].instance)return children[j].parent;
    return 1;
}
static s64 linux_wait4(Frame *f){
    int id=(int)f->rdi;
    if(id==0 || id< -1 || (f->rdx&~3ull))return -22;
    unsigned parent=stats.proc[MM(current)].instance,found=0;
    for(unsigned j=0;j<COUNT;j++){
        Child *ch=children+j;
        if(ch->parent!=parent || (id!=-1 && ch->pid!=(unsigned)id))continue;
        found=1;
        if(!ch->done)continue;
        if((f->rsi && !linux_range(f->rsi,4,1)) || (f->r10 && !linux_range(f->r10,144,1)))return -14;
        if(f->rsi)*(u32*)f->rsi=ch->status;
        if(f->r10)for(unsigned k=0;k<18;k++)((u64*)f->r10)[k]=0;
        unsigned pid=ch->pid;*ch=(Child){0};return pid;
    }
    if(!found)return -10;
    if(f->rdx&1)return 0;
    // Re-enter in the parent's address space to copy the status safely.
    wait_kind[current]=7;tasks[current].sleeping=1;f->ip-=2;return 61;
}
static s64 linux_fork(Frame *f,u64 flags){
    unsigned m=MM(current),t=APP_FIRST,index=0;
    // SIGCHLD, CLONE_NEWUSER and child TID flags. No nested maps.
    if((flags&~0x11200000ull)!=17)return -38;
    unsigned ns=0;
    if(flags&0x10000000){
        if(linux_state[m].userns)return -1;
        ns=new_user_map();if(!ns)return -28;
    }
    u64 stack=f->rax==56?f->rsi:0;
    if(stack && ((stack&7) || !linux_range(stack-8,8,1)))return -14;
    if((flags&0x1200000) && (!f->r10 || !linux_range(f->r10,4,1)))return -14;
    if(m!=current || x_active(&linux_state[m]))return -38;
    for(;t<LINUX_OWNERS;t++){
        if(t==SVC_SLOT || t==BROWSER_SLOT || tasks[t].alive || MM(t)!=t || linux_state[t].brk)continue;
        if((stats.ask|stats.failed|stats.late)&taskbit(t))continue;
        if(slab_base(t)/1024+SIZE/1024>mem_total_kb)return -12;
        break;
    }
    while(index<COUNT && children[index].pid)index++;
    if(t==LINUX_OWNERS || index==COUNT)return -11;
    if(wide_slot[m]){
        unsigned mask=0;
        for(unsigned j=APP_FIRST;j<LINUX_OWNERS;j++)mask|=1u<<wide_slot[j];
        unsigned slot=1;
        while(slot<=WIDE_TABLES && (mask&(1u<<slot)))slot++;
        if(slot>WIDE_TABLES)return -11;
        wide_slot[t]=slot;image_pt[t]=wide_pt[slot-1];
        copy(&wide_meta[slot-1],&wide_meta[wide_slot[m]-1],sizeof(WideImage));
    }else image_pt[t]=small_pt[t-APP_FIRST];
    Task *p=&tasks[t],*src=&tasks[m];
    MM(t)=t;
    for(unsigned j=0;j<512;j++)p->pml4[j]=p->pdpt[j]=0;
    p->pml4[0]=(u64)p->pdpt|7;
    for(unsigned j=0;j<4;j++)p->pdpt[j]=(u64)p->pd[j]|7;
    copy(p->pd,src->pd,sizeof p->pd);
    for(unsigned j=0;j<1024;j++)p->pt[j]=0;
    p->pd[0][BASE>>21]=(u64)p->pt|7;
    p->pd[0][(BASE>>21)+1]=(u64)(p->pt+512)|7;
    map_page2m(p,PKGSURF,pkgwin_phys(t),0x87);
    copy(&linux_state[t],&linux_state[m],sizeof(LinuxState));
    LinuxState *l=&linux_state[t];
    if(ns)l->userns=ns;
    linux_install_vm(t);
    for(unsigned j=0;j<image_count(t);j++)image_pt[t][j]=0;
    image_directory(t,l->base,(l->map-l->base)/4096,1);
    high_pages[t]=0;high_count[t]=high_count[m];
    copy(high_areas[t],high_areas[m],high_count[m]*sizeof(HighArea));
    for(unsigned j=0;j<1024;j++)if(src->pt[j])
        fork_frame(m,src->pt[j],p->pt+j,slab_base(t)+4096*j);
    for(unsigned j=0;j<image_count(t);j++)if(image_pt[m][j] &&
        !fork_frame(m,image_pt[m][j],image_pt[t]+j,j<SLAB_PAGES?slab_base(t)+4096*j:0))goto oom;
    for(unsigned j=0;j<VM_PAGES;j++)if(vm_pt[m][j] &&
        !fork_frame(m,vm_pt[m][j],vm_pt[t]+j,0))goto oom;
    for(unsigned r=(unsigned)(HIGH_LO>>39);r<(unsigned)(HIGH_HI>>39);r++)
        if(src->pml4[r]&1){
            u64 e=fork_high_table(m,t,src->pml4[r]&~4095ull,30);
            if(!e)goto oom;
            p->pml4[r]=e;
        }
    unmap_scratch();
    map_scratch(pkgwin_phys(t));
    copy((void*)0x3000000,(void*)PKGSURF,0x200000);
    unmap_scratch();
    unsigned pid=++instance;
    children[index]=(Child){stats.proc[m].instance,pid,0,0};
    stats.proc[t]=(Process){1,0,0,0,linux_private_kb(t),0,pid,0};
    copy(proc_args+t,proc_args+m,sizeof proc_args[t]);
    copy(&images[t],&images[m],sizeof images[t]);
    copy(&apps.slot[t],&apps.slot[m],sizeof apps.slot[t]);
    apps.slot[t].instance=pid;
    head[t]=tail[t]=pending[t]=wakeAt[t]=elapsed[t]=0;heartbeat[t]=ticks;
    linux_fs[t]=linux_fs[m];linux_tid[t]=pid;
    clear_tid[t]=(flags&0x200000)?f->r10:0;
    robust_head[t]=wait_kind[t]=wait_deadline[t]=0;
    if(flags&0x1000000){
        asm volatile("mov %0,%%cr3"::"r"((u64)p->pml4):"memory");
        *(volatile u32*)f->r10=pid;
        asm volatile("mov %0,%%cr3"::"r"((u64)src->pml4):"memory");
    }
    asm volatile("fxsave64 %0":"=m"(p->fx)::"memory");
    p->saved=(Frame*)(p->stack+sizeof p->stack)-1;
    copy(p->saved,f,sizeof *f);p->saved->rax=0;
    if(stack)p->saved->usp=stack;
    p->caps=0;p->priv=src->priv;p->sleeping=0;p->alive=1;
    loghex("Linux fork parent/child/KB",stats.proc[m].instance,pid,stats.proc[t].privateKB);
    return pid;
oom:
    unmap_scratch();linux_release(t);stats.proc[t].privateKB=0;return -12;
}
