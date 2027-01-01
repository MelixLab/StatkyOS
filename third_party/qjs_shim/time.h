#ifndef STATKY_QJS_TIME_H
#define STATKY_QJS_TIME_H
#ifdef __cplusplus
extern "C" {
#endif
typedef long time_t;
struct tm { int tm_sec,tm_min,tm_hour,tm_mday,tm_mon,tm_year,tm_wday,tm_yday,tm_isdst; long tm_gmtoff; const char *tm_zone; };
time_t time(time_t *t);
struct tm *localtime_r(const time_t *t,struct tm *out);
struct tm *gmtime_r(const time_t *t,struct tm *out);
#ifdef __cplusplus
}
#endif
#endif