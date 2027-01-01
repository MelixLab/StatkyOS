#ifndef STATKY_QJS_MATH_H
#define STATKY_QJS_MATH_H
#ifdef __cplusplus
extern "C" {
#endif
double fabs(double x);
double floor(double x);
double ceil(double x);
double trunc(double x);
double round(double x);
double fmod(double x,double y);
double pow(double x,double y);
double sqrt(double x);
double sin(double x);
double cos(double x);
double tan(double x);
double asin(double x);
double acos(double x);
double atan(double x);
double atan2(double y,double x);
double sinh(double x);
double cosh(double x);
double tanh(double x);
double asinh(double x);
double acosh(double x);
double atanh(double x);
double exp(double x);
double expm1(double x);
double log(double x);
double log1p(double x);
double log2(double x);
double log10(double x);
double cbrt(double x);
double hypot(double x,double y);
double ldexp(double x,int e);
double fmin(double a,double b);
double fmax(double a,double b);
long lrint(double x);
int __isnan_double(double x);
int __isfinite_double(double x);
int __isinf_double(double x);
#define isnan(x) __builtin_isnan(x)
#define isfinite(x) __builtin_isfinite(x)
#define isinf(x) __builtin_isinf(x)
#define signbit(x) __builtin_signbit(x)
#define NAN (__builtin_nan(""))
#define INFINITY (__builtin_inf())
#define HUGE_VAL (__builtin_huge_val())
#define M_PI 3.14159265358979323846
#define M_E 2.71828182845904523536
#ifdef __cplusplus
}
#endif
#endif