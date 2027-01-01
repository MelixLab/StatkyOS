#ifndef STATKY_STDIO_H
#define STATKY_STDIO_H
#include <stddef.h>
#include <stdarg.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct __statky_file FILE;
extern FILE *stdin;
extern FILE *stdout;
extern FILE *stderr;
int printf(const char *fmt, ...);
int fprintf(FILE *f, const char *fmt, ...);
int sprintf(char *buf, const char *fmt, ...);
int snprintf(char *buf, size_t n, const char *fmt, ...);
int vsnprintf(char *buf, size_t n, const char *fmt, va_list ap);
int puts(const char *s);
int putchar(int c);
int fputc(int c, FILE *f);
size_t fwrite(const void *ptr, size_t size, size_t n, FILE *f);
int fflush(FILE *f);
#define EOF (-1)
#ifdef __cplusplus
}
#endif
#endif