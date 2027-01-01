#ifndef STATKY_QJS_SYS_TIME_H
#define STATKY_QJS_SYS_TIME_H
#ifdef __cplusplus
extern "C" {
#endif
typedef long time_t;
typedef long suseconds_t;
struct timeval { time_t tv_sec; suseconds_t tv_usec; };
struct timezone { int tz_minuteswest; int tz_dsttime; };
int gettimeofday(struct timeval *tv,void *tz);
#ifdef __cplusplus
}
#endif
#endif