#define IO(s,t) static __attribute__((unused)) inline void out##s(u16 port,t v){asm volatile("out" #s " %0,%1"::"a"(v),"Nd"(port));} \
static __attribute__((unused)) inline t in##s(u16 port){t v;asm volatile("in" #s " %1,%0":"=a"(v):"Nd"(port));return v;}
IO(b,u8)
IO(w,u16)
IO(l,u32)

