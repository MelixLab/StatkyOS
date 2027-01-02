/* Freestanding memory primitives for SDK-built apps (the shared library
 * itself links against the system UI runtime's copies). */
typedef unsigned int u32;
void *memcpy(void *d,const void *s,unsigned n){
    unsigned char *a=(unsigned char*)d;const unsigned char *b=(const unsigned char*)s;
    for(unsigned i=0;i<n;i++)a[i]=b[i];
    return d;
}
void *memset(void *d,int c,unsigned n){
    unsigned char *a=(unsigned char*)d;for(unsigned i=0;i<n;i++)a[i]=(unsigned char)c;return d;
}
void *memmove(void *d,const void *s,unsigned n){
    unsigned char *a=(unsigned char*)d;const unsigned char *b=(const unsigned char*)s;
    if(a<b)for(unsigned i=0;i<n;i++)a[i]=b[i];
    else for(unsigned i=n;i>0;i--)a[i-1]=b[i-1];
    return d;
}
