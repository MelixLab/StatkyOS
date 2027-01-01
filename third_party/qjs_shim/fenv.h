#ifndef STATKY_QJS_FENV_H
#define STATKY_QJS_FENV_H
#ifdef __cplusplus
extern "C" {
#endif
typedef int fenv_t;
#define FE_TONEAREST 0
int fegetround(void);
int fesetround(int mode);
#ifdef __cplusplus
}
#endif
#endif