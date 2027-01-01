// Minimal libm + clock shim for QuickJS on StatkyOS (x86-64, SSE2 ABI).
// Only the routines referenced by the QuickJS core are implemented.
#include <stdint.h>
#include <stddef.h>
#include <math.h>
#include <time.h>
#include <sys/time.h>

typedef union { double d; uint64_t u; } QDb;

double fabs(double x){ QDb b; b.d=x; b.u&=0x7fffffffffffffffULL; return b.d; }
int __isnan_double(double x){ QDb b; b.d=x; return ((b.u>>52)&0x7ff)==0x7ff && (b.u&0xfffffffffffffULL)!=0; }
int __isfinite_double(double x){ QDb b; b.d=x; return ((b.u>>52)&0x7ff)!=0x7ff; }
int __isinf_double(double x){ QDb b; b.d=x; return ((b.u>>52)&0x7ff)==0x7ff && (b.u&0xfffffffffffffULL)==0; }

double trunc(double x){
    if(__isnan_double(x)||!__isfinite_double(x)||fabs(x)>=4503599627370496.0)return x;
    long long i=(long long)x;
    if(i==0 && x<0)return -(double)0.0;
    return (double)i;
}
double floor(double x){
    if(__isnan_double(x)||!__isfinite_double(x)||fabs(x)>=4503599627370496.0)return x;
    double t=trunc(x);
    return t>x?t-1.0:t;
}
double ceil(double x){
    if(__isnan_double(x)||!__isfinite_double(x)||fabs(x)>=4503599627370496.0)return x;
    double t=trunc(x);
    return t<x?t+1.0:t;
}
double round(double x){ return floor(x+0.5); }
long lrint(double x){ return (long)(x<0?x-0.5:x+0.5); }

double fmod(double x,double y){
    double r=0;
    __asm__ volatile(
        "fldl %2\n\t"
        "fldl %1\n\t"
        "1:\n\t"
        "fprem\n\t"
        "fnstsw %%ax\n\t"
        "testb $4,%%ah\n\t"
        "jnz 1b\n\t"
        "fstpl %0\n\t"
        "fstp %%st(0)\n\t"
        : "=m"(r) : "m"(y), "m"(x) : "ax","st","memory");
    return r;
}
double sqrt(double x){ double r; __asm__ volatile("sqrtsd %1,%0":"=x"(r):"x"(x)); return r; }
double sin(double x){ double r; __asm__ volatile("fsin":"=t"(r):"0"(x):"st"); return r; }
double cos(double x){ double r; __asm__ volatile("fcos":"=t"(r):"0"(x):"st"); return r; }
double tan(double x){ double r; __asm__ volatile("fptan\n\tfstp %%st(0)":"=t"(r):"0"(x):"st"); return r; }
double atan2(double y,double x){
    double r=0;
    __asm__ volatile("fldl %1\n\tfldl %2\n\tfpatan\n\tfstpl %0":"=m"(r):"m"(y),"m"(x):"st","memory");
    return r;
}
double atan(double x){ return atan2(x,1.0); }
double asin(double x){ double t=1.0-x*x; if(t<0)t=0; return atan2(x,sqrt(t)); }
double acos(double x){ double t=1.0-x*x; if(t<0)t=0; return atan2(sqrt(t),x); }
double log(double x){
    double r=0;
    __asm__ volatile("fldln2\n\tfldl %1\n\tfyl2x\n\tfstpl %0":"=m"(r):"m"(x):"st","memory");
    return r;
}
double log2(double x){
    double r=0;
    __asm__ volatile("fld1\n\tfldl %1\n\tfyl2x\n\tfstpl %0":"=m"(r):"m"(x):"st","memory");
    return r;
}
double log10(double x){
    double r=0;
    __asm__ volatile("fldlg2\n\tfldl %1\n\tfyl2x\n\tfstpl %0":"=m"(r):"m"(x):"st","memory");
    return r;
}
double ldexp(double x,int e){
    double ed=(double)e,r=0;
    __asm__ volatile("fldl %1\n\tfldl %2\n\tfscale\n\tfstpl %0\n\tfstp %%st(0)":"=m"(r):"m"(ed),"m"(x):"st","memory");
    return r;
}
double exp(double x){
    if(__isnan_double(x))return x;
    if(x>709.0)return __builtin_inf();
    if(x<-745.0)return 0.0;
    double y=x*1.4426950408889634074;
    double n=floor(y+0.5);
    double f=y-n;
    double p=0;
    __asm__ volatile("fldl %1\n\tf2xm1\n\tfld1\n\tfaddp\n\tfstpl %0":"=m"(p):"m"(f):"st","memory");
    return ldexp(p,(int)n);
}
double expm1(double x){ if(fabs(x)<1e-5)return x+x*x*0.5; return exp(x)-1.0; }
double log1p(double x){ if(fabs(x)<1e-5)return x-x*x*0.5; return log(1.0+x); }
double pow(double x,double y){
    if(y==0.0)return 1.0;
    if(x==1.0)return 1.0;
    if(__isnan_double(x)||__isnan_double(y))return __builtin_nan("");
    if(y==floor(y)&&fabs(y)<=1024.0){
        int neg=y<0;int n=(int)(neg?-y:y);double r=1.0,b=x;
        while(n){if(n&1)r*=b;b*=b;n>>=1;}
        return neg?1.0/r:r;
    }
    if(x<0)return __builtin_nan("");
    return exp(y*log(x));
}
double cbrt(double x){ if(x<0)return -pow(-x,1.0/3.0); return pow(x,1.0/3.0); }
double hypot(double x,double y){ return sqrt(x*x+y*y); }
double sinh(double x){ return (exp(x)-exp(-x))*0.5; }
double cosh(double x){ return (exp(x)+exp(-x))*0.5; }
double tanh(double x){ if(x>20.0)return 1.0; if(x<-20.0)return -1.0; double e=exp(2.0*x); return (e-1.0)/(e+1.0); }
double asinh(double x){ if(x<0)return -asinh(-x); return log(x+sqrt(x*x+1.0)); }
double acosh(double x){ if(x<1.0)return __builtin_nan(""); return log(x+sqrt(x*x-1.0)); }
double atanh(double x){ if(x<=-1.0||x>=1.0)return x==1.0?__builtin_inf():x==-1.0?-__builtin_inf():__builtin_nan(""); return 0.5*log((1.0+x)/(1.0-x)); }
double fmin(double a,double b){ if(__isnan_double(a))return b; if(__isnan_double(b))return a; return a<b?a:b; }
double fmax(double a,double b){ if(__isnan_double(a))return b; if(__isnan_double(b))return a; return a>b?a:b; }

// ---- clock / time ---------------------------------------------------------
static unsigned long long qjs_clock_ms=1798416000000ULL; // 2026-12-28 UTC
int gettimeofday(struct timeval *tv,void *tz){
    (void)tz;if(!tv)return 0;
    qjs_clock_ms+=10;
    tv->tv_sec=(time_t)(qjs_clock_ms/1000);
    tv->tv_usec=(suseconds_t)((qjs_clock_ms%1000)*1000);
    return 0;
}
time_t time(time_t *t){ time_t v=(time_t)(qjs_clock_ms/1000); if(t)*t=v; return v; }
struct tm *localtime_r(const time_t *t,struct tm *out){
    if(!out)return 0;
    struct tm *m=out;for(size_t i=0;i<sizeof(*m);i++)((unsigned char*)m)[i]=0;
    if(t)m->tm_sec=(int)(*t%60);m->tm_gmtoff=0;m->tm_zone="UTC";return out;
}
struct tm *gmtime_r(const time_t *t,struct tm *out){ return localtime_r(t,out); }

// ---- compiler-rt 128-bit helpers used by QuickJS BigInt --------------------
typedef unsigned __int128 QjsU128;
QjsU128 __udivti3(QjsU128 n,QjsU128 d){
    if(!d)return 0;
    QjsU128 q=0,r=0;
    for(int i=127;i>=0;i--){
        r=(r<<1)|((n>>i)&1);
        if(r>=d){r-=d;q|=((QjsU128)1<<i);}
    }
    return q;
}
QjsU128 __umodti3(QjsU128 n,QjsU128 d){
    if(!d)return 0;
    QjsU128 r=0;
    for(int i=127;i>=0;i--){
        r=(r<<1)|((n>>i)&1);
        if(r>=d)r-=d;
    }
    return r;
}