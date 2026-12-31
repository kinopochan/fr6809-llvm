/* rt_memset.s / rt_mem.s: 大きさ・ずれ・4KB の境目・重なりをいろいろ。答えは 1 バイトずつ volatile で作る。前後もはみ出しを見る */
int printf(const char *, ...);
typedef unsigned char u8; typedef unsigned long u32;
#define N 24000
static u8 a[N], b[N];
static u32 seed = 12345;
static u32 rnd(void) { seed = seed * 1103515245UL + 12345; return seed >> 8; }
__attribute__((noinline)) void set(u8 *d, int c, u32 n) { __builtin_memset(d, c, n); }
__attribute__((noinline)) void move(u8 *d, const u8 *s, u32 n) { __builtin_memmove(d, s, n); }
__attribute__((noinline)) void copy(u8 *d, const u8 *s, u32 n) { __builtin_memcpy(d, s, n); }
static u32 page(u8 *p) { return (4096 - ((u32)p & 4095)) & 4095; }        /* 次の境目まで */
static int bad(void) { volatile u8 *p = a, *q = b; int i; for (i = 0; i < N; i++) if (p[i] != q[i]) return i + 1; return 0; }
int main(void)
{
  int t; volatile u8 *q = b; int i;
  for (i = 0; i < N; i++) a[i] = q[i] = (u8)(i * 7 + (i >> 8));
  for (t = 0; t < 60; t++) {
    u32 n = t % 4 == 0 ? rnd() % 40 : t % 4 == 1 ? rnd() % 300 : rnd() % 9500, d = rnd() % 10000, s, k;
    int r, c = (int)rnd();
    if (t % 3 == 0) d = page(a) + 4096 - rnd() % 5;                       /* 書き先の頭が境目のそば */
    s = t % 5 == 0 ? rnd() % 10000 : d + rnd() % 9 - 4;                   /* 少しだけずれて重なる */
    if (t % 5 == 1) s = d + 4096 - rnd() % 3;
    if (t % 5 == 2 && d > 4097) s = d - 4096 + rnd() % 3;
    if ((long)s < 0) s = 0;
    set(a + d, c, n); for (k = 0; k < n; k++) q[d + k] = (u8)c;
    for (k = 0; k < n; k += 3) a[d + k] = q[d + k] = (u8)(k ^ t);
    if ((r = bad())) { printf("memset t=%d d=%lu n=%lu at %d", t, d, n, r - 1); return 1; }
    move(a + d, a + s, n);
    if (d <= s) for (k = 0; k < n; k++) q[d + k] = q[s + k]; else for (k = n; k-- > 0;) q[d + k] = q[s + k];
    if ((r = bad())) { printf("memmove t=%d d=%lu s=%lu n=%lu at %d", t, d, s, n, r - 1); return 1; }
    n = n > 9000 ? 9000 : n; s = d % 2000; k = 12000 + t;
    copy(a + k, a + s, n); for (i = 0; i < (int)n; i++) q[k + i] = q[s + i];
    if ((r = bad())) { printf("memcpy t=%d n=%lu at %d", t, n, r - 1); return 1; }
  }
  { static u8 z[5]; u8 v[200]; set(z + 1, 0x1ff, 0); set(v, 0x1ab, 200); if (z[0] | z[1] || v[0] != 0xab || v[199] != 0xab) return 2; }
  printf("ok ");
  return 0;
}
