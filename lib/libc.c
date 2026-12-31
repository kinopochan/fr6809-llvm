/* libc.c -- 小さな C ライブラリ
 *
 * memcpy は LLVM ランタイムの rt_mem.s。文字の出口と exit は io.c。
 * ここは機械に触らない。
 */
#include <stdarg.h>
#include <stdint.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

int errno;

/* ---- 文字列 ---- */
void *memset(void *d, int c, size_t n)
{
    /* 最初の 64 バイトを置いて、あとは memcpy (16bit ずつ) で倍々に広げる。1 バイトずつだと桁違いに遅い */
    unsigned char *p = d;
    size_t k = n < 64 ? n : 64, i;
    for (i = 0; i < k; i++) p[i] = (unsigned char)c;
    while (k < n) {
        size_t m = n - k < k ? n - k : k;
        if (m > 4096) m = 4096;
        memcpy(p + k, p, m);
        k += m;
    }
    return d;
}
void *memmove(void *d, const void *s, size_t n)
{
    unsigned char *a = d;
    const unsigned char *b = s;
    if (a == b || n == 0) return d;
    if (a < b || a >= b + n) return memcpy(d, s, n);      /* 前から写してよい */
    while (n--) a[n] = b[n];
    return d;
}
int memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *p = a, *q = b;
    for (; n; n--, p++, q++) if (*p != *q) return *p - *q;
    return 0;
}
size_t strlen(const char *s) { const char *p = s; while (*p) p++; return (size_t)(p - s); }
int strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}
int strncmp(const char *a, const char *b, size_t n)
{
    for (; n; n--, a++, b++) {
        if (*a != *b) return (unsigned char)*a - (unsigned char)*b;
        if (!*a) break;
    }
    return 0;
}
int strcasecmp(const char *a, const char *b)
{
    for (;; a++, b++) {
        int x = tolower((unsigned char)*a), y = tolower((unsigned char)*b);
        if (x != y || !x) return x - y;
    }
}
int strncasecmp(const char *a, const char *b, size_t n)
{
    for (; n; n--, a++, b++) {
        int x = tolower((unsigned char)*a), y = tolower((unsigned char)*b);
        if (x != y || !x) return x - y;
    }
    return 0;
}
char *strcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++)) { } return r; }
char *strncpy(char *d, const char *s, size_t n)
{
    char *r = d;
    for (; n && *s; n--) *d++ = *s++;
    for (; n; n--) *d++ = 0;
    return r;
}
char *strcat(char *d, const char *s) { strcpy(d + strlen(d), s); return d; }
char *strchr(const char *s, int c)
{
    for (;; s++) { if (*s == (char)c) return (char *)s; if (!*s) return 0; }
}
char *strrchr(const char *s, int c)
{
    const char *r = 0;
    for (;; s++) { if (*s == (char)c) r = s; if (!*s) return (char *)r; }
}
char *strstr(const char *h, const char *n)
{
    size_t k = strlen(n);
    for (;; h++) { if (!strncmp(h, n, k)) return (char *)h; if (!*h) return 0; }
}
char *strdup(const char *s)
{
    size_t n = strlen(s) + 1;
    char *p = malloc(n);
    return p ? memcpy(p, s, n) : 0;
}
int abs(int v) { return v < 0 ? -v : v; }
int atoi(const char *s)
{
    int v = 0, neg = 0;
    while (isspace((unsigned char)*s)) s++;
    if (*s == '-' || *s == '+') neg = *s++ == '-';
    while (isdigit((unsigned char)*s)) v = v * 10 + (*s++ - '0');
    return neg ? -v : v;
}
double atof(const char *s)
{
    double v = 0, k = 1;
    int neg = 0;
    while (isspace((unsigned char)*s)) s++;
    if (*s == '-' || *s == '+') neg = *s++ == '-';
    while (isdigit((unsigned char)*s)) v = v * 10.0 + (double)(*s++ - '0');
    if (*s == '.') for (s++; isdigit((unsigned char)*s); s++) { k = k * 10.0; v = v * 10.0 + (double)(*s - '0'); }
    v = v / k;
    return neg ? -v : v;
}

/* ---- メモリ (番地の順の一本のリスト、空きは後ろとつなぐ) ---- */
extern unsigned char *kx_heap_lo, *kx_heap_hi;
typedef struct blk { struct blk *next; size_t size; int used; int pad; } blk;     /* 16 バイト */
static blk *heap;
void *malloc(size_t n)
{
    blk *b;
    n = (n + 15) & ~(size_t)15;
    if (!heap) {
        heap = (blk *)kx_heap_lo;
        heap->next = 0; heap->used = 0;
        heap->size = (size_t)(kx_heap_hi - kx_heap_lo) - sizeof(blk);
    }
    for (b = heap; b; b = b->next) {
        if (b->used) continue;
        while (b->next && !b->next->used) { b->size += sizeof(blk) + b->next->size; b->next = b->next->next; }
        if (b->size < n) continue;
        if (b->size >= n + sizeof(blk) + 16) {
            blk *r = (blk *)((unsigned char *)(b + 1) + n);
            r->next = b->next; r->used = 0; r->size = b->size - n - sizeof(blk);
            b->next = r; b->size = n;
        }
        b->used = 1;
        return b + 1;
    }
    return 0;
}
void free(void *p) { if (p) ((blk *)p)[-1].used = 0; }
void *calloc(size_t n, size_t s) { void *p = malloc(n * s); return p ? memset(p, 0, n * s) : 0; }
void *realloc(void *p, size_t n)
{
    void *q;
    size_t old;
    if (!p) return malloc(n);
    old = ((blk *)p)[-1].size;
    if (old >= n) return p;
    q = malloc(n);
    if (q) { memcpy(q, p, old); free(p); }
    return q;
}

/* ---- printf の中心 ---- */
typedef struct { char *s; size_t n, len; } out_t;
static void oc(out_t *o, char c) { if (o->len + 1 < o->n) o->s[o->len] = c; o->len++; }

int vsnprintf(char *s, size_t n, const char *f, va_list ap)
{
    out_t o = { s, n, 0 };
    for (; *f; f++) {
        char buf[24], sign = 0, c;
        const char *p;
        int left = 0, zero = 0, alt = 0, width = 0, prec = -1, lng = 0, len, pad, zeros = 0, neg = 0;
        if (*f != '%') { oc(&o, *f); continue; }
        for (f++;; f++) {
            if (*f == '-') left = 1;
            else if (*f == '0') zero = 1;
            else if (*f == '+') sign = '+';
            else if (*f == ' ') { if (!sign) sign = ' '; }
            else if (*f == '#') alt = 1;
            else break;
        }
        if (*f == '*') { width = va_arg(ap, int); if (width < 0) { left = 1; width = -width; } f++; }
        else while (isdigit(*f)) width = width * 10 + (*f++ - '0');
        if (*f == '.') {
            prec = 0; f++;
            if (*f == '*') { prec = va_arg(ap, int); f++; }
            else while (isdigit(*f)) prec = prec * 10 + (*f++ - '0');
        }
        while (*f == 'l' || *f == 'h' || *f == 'z') { if (*f == 'l') lng++; f++; }
        c = *f;
        if (!c) break;
        if (c == 's') {
            p = va_arg(ap, const char *);
            if (!p) p = "(null)";
            for (len = 0; (prec < 0 || len < prec) && p[len]; len++) { }
            sign = 0;
        } else if (c == 'c') {
            buf[0] = (char)va_arg(ap, int); p = buf; len = 1; sign = 0;
        } else if (c == 'd' || c == 'i' || c == 'u' || c == 'x' || c == 'X' || c == 'o' || c == 'p') {
            const char *dig = c == 'X' ? "0123456789ABCDEF" : "0123456789abcdef";
            unsigned base = (c == 'o') ? 8 : (c == 'x' || c == 'X' || c == 'p') ? 16 : 10;
            uint32_t v;
            char *e = buf + sizeof(buf);
            if (lng > 1) v = (uint32_t)va_arg(ap, long long);       /* 64bit は下の 32bit だけ */
            else v = va_arg(ap, uint32_t);
            if (c == 'd' || c == 'i') { if ((int32_t)v < 0) { neg = 1; v = 0 - v; } }
            else sign = 0;
            if (neg) sign = '-';
            p = e;
            while (v) {
                uint32_t q = base == 10 ? v / 10 : base == 16 ? v >> 4 : v >> 3;
                *(char *)--p = dig[v - q * base];
                v = q;
            }
            len = (int)(e - p);
            if (prec < 0 && len == 0) prec = 1;
            if (alt && c == 'x' && len) { *(char *)--p = 'x'; *(char *)--p = '0'; len += 2; }
            if (prec > len) zeros = prec - len;
            else if (prec < 0 && zero && !left) { zeros = width - len - (sign != 0); if (zeros < 0) zeros = 0; }
            if (prec == 1 && zero && !left && len == 0) { zeros = width - (sign != 0); if (zeros < 1) zeros = 1; }
        } else if (c == 'f') {
            double d = va_arg(ap, double);
            uint32_t ip, fp, sc = 1;
            int k;
            char *e = buf + sizeof(buf);
            if (prec < 0) prec = 6;
            if (prec > 8) prec = 8;
            if (d < 0) { sign = '-'; d = -d; }
            for (k = 0; k < prec; k++) sc *= 10;
            ip = (uint32_t)(int32_t)d;
            fp = (uint32_t)(int32_t)((d - (double)(int32_t)ip) * (double)(int32_t)sc + 0.5);
            if (fp >= sc) { fp -= sc; ip++; }
            p = e;
            for (k = 0; k < prec; k++) { uint32_t q = fp / 10; *(char *)--p = (char)('0' + (fp - q * 10)); fp = q; }
            if (prec) *(char *)--p = '.';
            do { uint32_t q = ip / 10; *(char *)--p = (char)('0' + (ip - q * 10)); ip = q; } while (ip);
            len = (int)(e - p);
            if (zero && !left) { zeros = width - len - (sign != 0); if (zeros < 0) zeros = 0; }
        } else {
            buf[0] = c; p = buf; len = 1; sign = 0;       /* %% もここ */
        }
        pad = width - len - zeros - (sign != 0);
        if (!left) while (pad-- > 0) oc(&o, ' ');
        if (sign) oc(&o, sign);
        while (zeros-- > 0) oc(&o, '0');
        while (len-- > 0) oc(&o, *p++);
        if (left) while (pad-- > 0) oc(&o, ' ');
    }
    if (n) s[o.len < n ? o.len : n - 1] = 0;
    return (int)o.len;
}
int snprintf(char *s, size_t n, const char *f, ...)
{
    va_list ap; int r;
    va_start(ap, f); r = vsnprintf(s, n, f, ap); va_end(ap);
    return r;
}
int sprintf(char *s, const char *f, ...)
{
    va_list ap; int r;
    va_start(ap, f); r = vsnprintf(s, 0x7FFFFFFF, f, ap); va_end(ap);
    return r;
}
int vfprintf(FILE *fp, const char *f, va_list ap)
{
    static char b[512];             /* スタックを節約 */
    int r = vsnprintf(b, sizeof(b), f, ap);
    fputs(b, fp);
    return r;
}
int vprintf(const char *f, va_list ap) { return vfprintf(stdout, f, ap); }
int fprintf(FILE *fp, const char *f, ...)
{
    va_list ap; int r;
    va_start(ap, f); r = vfprintf(fp, f, ap); va_end(ap);
    return r;
}
int printf(const char *f, ...)
{
    va_list ap; int r;
    va_start(ap, f); r = vfprintf(stdout, f, ap); va_end(ap);
    return r;
}

/* ---- sscanf: 空白、そのままの文字、%d %i %x %o だけ ---- */
int sscanf(const char *s, const char *f, ...)
{
    va_list ap;
    int got = 0;
    va_start(ap, f);
    for (; *f; f++) {
        if (isspace((unsigned char)*f)) { while (isspace((unsigned char)*s)) s++; continue; }
        if (*f != '%') { if (*s != *f) break; s++; continue; }
        f++;
        {
            uint32_t v = 0, base = *f == 'x' ? 16 : *f == 'o' ? 8 : 10;
            int neg = 0, nd = 0;
            while (isspace((unsigned char)*s)) s++;
            if (*s == '-' || *s == '+') neg = *s++ == '-';
            if (*f == 'i' && *s == '0') { if ((s[1] | 32) == 'x') { base = 16; s += 2; } else base = 8; }
            else if (*f == 'x' && *s == '0' && (s[1] | 32) == 'x') s += 2;
            for (;; s++, nd++) {
                uint32_t d = isdigit((unsigned char)*s) ? (uint32_t)(*s - '0')
                           : isalpha((unsigned char)*s) ? (uint32_t)(tolower((unsigned char)*s) - 'a' + 10) : 99;
                if (d >= base) break;
                v = v * base + d;
            }
            if (!nd) break;
            *va_arg(ap, int *) = (int)(neg ? 0 - v : v);
            got++;
        }
    }
    va_end(ap);
    return got;
}

/* ---- 64bit の割り算 (コンパイラが呼ぶ) ---- */
typedef union { uint64_t q; struct { uint32_t hi, lo; } w; } u64w;      /* ビッグエンディアン */
#ifdef __FR6809__
uint64_t __udivmoddi4(uint64_t n, uint64_t d, uint64_t *rem)
{
    u64w a, b, q;
    uint32_t rh = 0, rl = 0, k;
    a.q = n; b.q = d;
    if (b.w.hi == 0) {              /* 割る数が 32bit: 上は 32bit の割り算、下は 32 回 */
        uint32_t dv = b.w.lo, r = 0, lo = a.w.lo;
        q.w.hi = 0;
        if (a.w.hi >= dv) { q.w.hi = a.w.hi / dv; r = a.w.hi - q.w.hi * dv; } else r = a.w.hi;
        for (k = 0; k < 32; k++) {
            uint32_t c = r & 0x80000000u;
            r = (r << 1) | (lo >> 31);
            lo <<= 1;
            if (c || r >= dv) { r -= dv; lo |= 1; }
        }
        q.w.lo = lo;
        if (rem) { b.w.hi = 0; b.w.lo = r; *rem = b.q; }
        return q.q;
    }
    q = a;
    for (k = 0; k < 64; k++) {
        uint32_t c = rh & 0x80000000u;
        rh = (rh << 1) | (rl >> 31);
        rl = (rl << 1) | (q.w.hi >> 31);
        q.w.hi = (q.w.hi << 1) | (q.w.lo >> 31);
        q.w.lo <<= 1;
        if (c || rh > b.w.hi || (rh == b.w.hi && rl >= b.w.lo)) {
            uint32_t t = rl;
            rl -= b.w.lo;
            rh = rh - b.w.hi - (t < b.w.lo);
            q.w.lo |= 1;
        }
    }
    if (rem) { b.w.hi = rh; b.w.lo = rl; *rem = b.q; }
    return q.q;
}
uint64_t __udivdi3(uint64_t n, uint64_t d) { return __udivmoddi4(n, d, 0); }
int64_t __divdi3(int64_t n, int64_t d)
{
    uint64_t q = __udivmoddi4(n < 0 ? 0 - (uint64_t)n : (uint64_t)n, d < 0 ? 0 - (uint64_t)d : (uint64_t)d, 0);
    return (n < 0) != (d < 0) ? (int64_t)(0 - q) : (int64_t)q;
}
#endif
