#ifndef KX_STDLIB_H
#define KX_STDLIB_H
#include <stddef.h>
void *malloc(size_t n);
void *calloc(size_t n, size_t s);
void *realloc(void *p, size_t n);
void free(void *p);
int atoi(const char *s);
double atof(const char *s);
int abs(int v);
void exit(int code) __attribute__((noreturn));
int atexit(void (*f)(void));
int system(const char *s);
char *getenv(const char *s);
void abort(void) __attribute__((noreturn));
long labs(long v);
long long llabs(long long v);
void qsort(void *b, size_t n, size_t w, int (*f)(const void *, const void *));
#endif
