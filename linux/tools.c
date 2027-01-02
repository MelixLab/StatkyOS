// Small, freestanding Linux command-line programs. Build the same source
// on Linux with a normal ELF linker; no Statky code or library is linked.
typedef unsigned long U;
typedef long I;
static I sys(I n,I a,I b,I c){
    asm volatile("syscall":"+a"(n):"D"(a),"S"(b),"d"(c):"rcx","r11","memory");
    return n;
}
static int len(const char *s){int n=0;while(s[n])n++;return n;}
static int match(const char *s,const char *t){
    while(*t && *s==*t){s++;t++;}
    return !*t && (!*s || *s=='.');
}
static void writebuf(const char *s,int n){
    while(n>0){I k=sys(1,1,(I)s,n);if(k<=0)return;s+=k;n-=k;}
}
static void say(const char *s){writebuf(s,len(s));}
static void line(const char *s){say(s);say("\n");}
static void num(U v){char s[24];int n=24;do{s[--n]='0'+v%10;v/=10;}while(v);writebuf(s+n,24-n);}
static int number(const char *s){int n=0;while(*s>='0' && *s<='9' && n<100000)n=10*n+*s++-'0';return n;}
static char buf[8192],uts[390];
static int contains(char *s,int n,const char *p){
    for(int i=0;i<n;i++){
        int j=0;while(i+j<n && p[j] && s[i+j]==p[j])j++;
        if(!p[j])return 1;
    }
    return 0;
}
int main(int argc,char **argv){
    char *cmd=argv[0];for(char *p=cmd;*p;p++)if(*p=='/')cmd=p+1;
    const char *arg=argc>1?argv[1]:"";
    if(match(arg,"net")){
        static char rb[2048];
        I s=sys(41,2,1,0);line("NETSOCKET");
        if(s<0){line("socket failed");return 1;}
        unsigned char sa[16]={2,0,0x46,0xa0,10,0,2,2,0,0,0,0,0,0,0,0};
        I r=sys(42,s,(I)sa,16);
        if(r<0){line("connect failed");return 1;}
        line("NETCONNECTED");
        const char *q="GET / HTTP/1.0\r\nHost: test\r\n\r\n";
        sys(1,s,(I)q,31);
        I n=sys(0,s,(I)rb,sizeof rb);
        if(n<=0){line("recv failed");return 1;}
        line("NETREPLY");
        writebuf(rb,(int)(n>900?900:n));
        return 0;
    }
    if(match(cmd,"statbox")){
        if(argc<2){line("arch basename cat dirname echo false grep head hostname id ls nl pwd rev seq stat true uname uptime wc");return 0;}
        argv++;argc--;cmd=argv[0];arg=argc>1?argv[1]:"";
    }
#define IS(s) match(cmd,s)
    if(IS("true"))return 0;
    if(IS("false"))return 1;
    if(IS("echo")){for(int i=1;i<argc;i++){if(i>1)say(" ");say(argv[i]);}line("");return 0;}
    if(IS("pwd")){if(sys(79,(I)buf,sizeof buf,0)<0)return 1;line(buf);return 0;}
    if(IS("uname") || IS("arch") || IS("hostname")){
        if(sys(63,(I)uts,0,0)<0)return 1;
        if(IS("uname") && match(arg,"-a")){
            for(int j=0;j<5;j++){if(j)say(" ");say(uts+j*65);}line("");
        }else line(uts+65*(IS("arch")||match(arg,"-m")?4:IS("hostname")?1:match(arg,"-r")?2:0));
        return 0;
    }
    if(IS("id")){say("uid=");num(sys(102,0,0,0));say(" gid=");num(sys(104,0,0,0));line("");return 0;}
    if(IS("uptime")){U ts[2];if(sys(228,7,(I)ts,0))return 1;num(ts[0]);line(" s");return 0;}
    if(IS("seq")){
        int a=argc>=3?number(arg):1,b=number(argc>=3?argv[2]:arg);
        if(b-a>512)return 1;
        for(int j=a;j<=b;j++){num(j);line("");}return 0;
    }
    if(IS("basename") || IS("dirname")){
        int n=len(arg);while(n>1 && arg[n-1]=='/')n--;
        int k=n;while(k && arg[k-1]!='/')k--;
        if(IS("basename"))writebuf(arg+k,n-k);
        else if(!k)say(".");else writebuf(arg,k==1?1:k-1);
        line("");return 0;
    }
    if(IS("ls") && !*arg)arg="/";
    if(IS("grep")){if(argc<3){line("grep PATTERN FILE");return 2;}arg=argv[2];}
    if(!IS("ls") && !IS("cat") && !IS("grep") && !IS("head") && !IS("nl") && !IS("rev") && !IS("stat") && !IS("wc")){
        line("Unknown applet");return 127;
    }
    if(!*arg){line("Expected a file path");return 2;}
    I fd=sys(2,(I)arg,0,0);
    if(fd<0){line("Cannot open file");return 1;}
    if(IS("ls")){
        I n;
        while((n=sys(217,fd,(I)buf,sizeof buf))>0){
            for(int i=0;i<n;i+=*(unsigned short*)(buf+i+16)){
                say(buf+i+19);if(buf[i+18]==4)say("/");line("");
            }
        }
        return n<0;
    }
    if(IS("stat")){
        U info[18];if(sys(5,fd,(I)info,0))return 1;
        say(arg);say("  inode ");num(info[1]);say("  bytes ");num(info[6]);line("");return 0;
    }
    int lines=0,words=0,inword=0,total=0,found=0;
    static char row[1024];int m=0;
    I n;
    while((n=sys(0,fd,(I)buf,sizeof buf))>0){
        if(IS("cat")){writebuf(buf,n);continue;}
        total+=n;
        for(int i=0;i<n;i++){
            unsigned char ch=buf[i];
            if(ch>' ' && !inword)words++;
            inword=ch>' ';
            if(ch=='\n')lines++;
            if(IS("wc"))continue;
            if(ch!='\n' && m<1023){row[m++]=ch;continue;}
            if(IS("grep") && !contains(row,m,argv[1])){m=0;continue;}
            if(IS("nl")){num(lines);say("  ");}
            if(IS("rev"))for(int k=0;k<m/2;k++){char c=row[k];row[k]=row[m-1-k];row[m-1-k]=c;}
            writebuf(row,m);line("");m=0;found=1;
            if(IS("head") && lines==10)return 0;
        }
    }
    if(n<0)return 1;
    if(m && (!IS("grep") || contains(row,m,argv[1]))){writebuf(row,m);line("");found=1;}
    if(IS("wc")){num(lines);say(" ");num(words);say(" ");num(total);say(" ");line(arg);}
    sys(3,fd,0,0);return IS("grep")&&!found;
}
