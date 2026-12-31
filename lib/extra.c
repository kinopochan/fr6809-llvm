/* extra.c -- そのほかの関数 (コンパイラが呼ぶ数える関数、並べ替えなど) */
#include <stddef.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
uint64_t __udivmoddi4(uint64_t n, uint64_t d, uint64_t *r);
uint64_t __umoddi3(uint64_t n, uint64_t d) { uint64_t r; __udivmoddi4(n, d, &r); return r; }
int64_t __moddi3(int64_t n, int64_t d) { uint64_t r; __udivmoddi4(n < 0 ? -(uint64_t)n : n, d < 0 ? -(uint64_t)d : d, &r); return n < 0 ? -r : r; }
typedef union { double d; uint64_t u; } du; typedef union { float f; uint32_t u; } fu;
/* 比較と数える関数の戻りは int の幅によらず 16bit (sfalias.c の説明) */
short __unorddf2(double a, double b) { du x, y; x.d = a; y.d = b; return (x.u << 1) > (0x7FFULL << 53) || (y.u << 1) > (0x7FFULL << 53); }
short __unordsf2(float a, float b) { fu x, y; x.f = a; y.f = b; return (x.u << 1) > (0xFFUL << 24) || (y.u << 1) > (0xFFUL << 24); }
static short ctz(uint32_t v) { short n = 0; while (!(v & 1)) { v >>= 1; n++; } return n; }
static short pop(uint32_t v) { short n = 0; while (v) { v &= v - 1; n++; } return n; }
short __ctzsi2(uint32_t v) { return ctz(v); }
short __ctzdi2(uint64_t v) { return (uint32_t)v ? ctz(v) : 32 + ctz(v >> 32); }
short __popcountsi2(uint32_t v) { return pop(v); }
short __popcountdi2(uint64_t v) { return pop(v) + pop(v >> 32); }
short __ffssi2(uint32_t v) { return v ? ctz(v) + 1 : 0; }
short __ffsdi2(uint64_t v) { return v ? __ctzdi2(v) + 1 : 0; }
short __paritysi2(uint32_t v) { return pop(v) & 1; }
short __paritydi2(uint64_t v) { return __popcountdi2(v) & 1; }
int ffs(int v) { return __ffssi2(v); }
int ffsll(long long v) { return __ffsdi2(v); }
int ffsl(long v) { return __ffssi2(v); }
long labs(long v) { return v < 0 ? -v : v; }
long long llabs(long long v) { return v < 0 ? -v : v; }
void *mempcpy(void *d, const void *s, size_t n) { extern void *memcpy(void *, const void *, size_t); return (char *)memcpy(d, s, n) + n; }
void *memchr(const void *s, int c, size_t n) { const unsigned char *p = s; for (; n--; p++) if (*p == (unsigned char)c) return (void *)p; return 0; }
int isprint(int c) { return c >= 32 && c < 127; }
double fabs(double v) { du x; x.d = v; x.u &= ~0ULL >> 1; return x.d; }
double floor(double v) { double t; if (!(v < 1e15 && v > -1e15)) return v; t = (double)(long long)v; return t > v ? t - 1 : t; }
void qsort(void *b, size_t n, size_t w, int (*f)(const void *, const void *))
{
    char *a = b, c; size_t i, j, k;
    for (i = 1; i < n; i++) for (j = i; j && f(a + (j - 1) * w, a + j * w) > 0; j--) for (k = 0; k < w; k++) { c = a[(j - 1) * w + k]; a[(j - 1) * w + k] = a[j * w + k]; a[j * w + k] = c; }
}
/* 平方根。1 ビットずつ、正しく丸める */
float sqrtf(float v) {
    fu x; uint32_t m, r = 0, q = 0, b; int e; x.f = v;
    if (!(x.u << 1) || x.u == 0x7F800000u || (x.u << 1) > 0xFF000000u) return v;
    if (x.u >> 31) { x.u = 0x7FC00000u; return x.f; }
    e = (int)(x.u >> 23); m = x.u & 0x7FFFFFu; if (e) m |= 0x800000u; else for (e = 1; !(m & 0x800000u); e--) m <<= 1;
    e -= 127; if (e & 1) { m <<= 1; e--; }
    m <<= 1; for (b = 0x1000000u; b; b >>= 1) { uint32_t t = r + b; if (t <= m) { r = t + b; m -= t; q += b; } m <<= 1; }
    if (m) q += q & 1;
    x.u = (q >> 1) + ((uint32_t)((e >> 1) + 126) << 23); return x.f; }
double sqrt(double v) {
    du x; uint64_t m, r = 0, q = 0, b; int e; x.d = v;
    if (!(x.u << 1) || x.u == 0x7FFULL << 52 || (x.u << 1) > 0xFFEULL << 52) return v;
    if (x.u >> 63) { x.u = 0xFFFULL << 51; return x.d; }
    e = (int)(x.u >> 52); m = x.u & ((1ULL << 52) - 1); if (e) m |= 1ULL << 52; else for (e = 1; !(m >> 52); e--) m <<= 1;
    e -= 1023; if (e & 1) { m <<= 1; e--; }
    m <<= 1; for (b = 1ULL << 53; b; b >>= 1) { uint64_t t = r + b; if (t <= m) { r = t + b; m -= t; q += b; } m <<= 1; }
    if (m) q += q & 1;
    x.u = (q >> 1) + ((uint64_t)((e >> 1) + 1022) << 52); return x.d; }
_Float16 sqrtf16(_Float16 v) { return sqrtf(v); }                       /* float で正しく丸めた物を、もう一度丸めても同じ */
