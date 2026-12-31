/* stdio.h -- 小さな C ライブラリ。ファイルはない */
#ifndef KX_STDIO_H
#define KX_STDIO_H
#include <stddef.h>
#include <stdarg.h>
typedef struct kx_file FILE;
extern FILE *const stdin, *const stdout, *const stderr;
#define EOF (-1)
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#define PF(a, b) __attribute__((format(printf, a, b)))
int printf(const char *f, ...) PF(1, 2);
int fprintf(FILE *fp, const char *f, ...) PF(2, 3);
int sprintf(char *s, const char *f, ...) PF(2, 3);
int snprintf(char *s, size_t n, const char *f, ...) PF(3, 4);
int vprintf(const char *f, va_list ap);
int vfprintf(FILE *fp, const char *f, va_list ap);
int vsnprintf(char *s, size_t n, const char *f, va_list ap);
int sscanf(const char *s, const char *f, ...);
int puts(const char *s);
int putchar(int c);
int fputc(int c, FILE *fp);
int fputs(const char *s, FILE *fp);
#define putc fputc
FILE *fopen(const char *path, const char *mode);
int fclose(FILE *fp);
size_t fread(void *p, size_t size, size_t n, FILE *fp);
size_t fwrite(const void *p, size_t size, size_t n, FILE *fp);
int fseek(FILE *fp, long off, int whence);
long ftell(FILE *fp);
int fflush(FILE *fp);
int feof(FILE *fp);
int remove(const char *path);
int rename(const char *a, const char *b);
#endif
