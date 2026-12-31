/* 4KB 以上のローカル配列 (コンパイラが物理メモリの 2 つめのスタック __kx_bigsp に置く。FR6809BigLocals.cpp)
 * 再帰・途中の return・2 つ以上の大きな配列・小さな配列との混在・ポインタを渡す・ループの中の配列 */
int printf(const char *, ...);
extern void *__kx_bigsp;   /* rt/start.c */
static unsigned sum(const unsigned char *p, unsigned n) { unsigned s = 0; while (n--) s = s * 31 + *p++; return s; }
__attribute__((noinline)) unsigned rec(int d)
{
  unsigned char big[5000];
  unsigned i, s;
  for (i = 0; i < sizeof big; i++) big[i] = (unsigned char)(i * 7 + d);
  if (d == 0) return sum(big, sizeof big);
  s = rec(d - 1);
  return s ^ sum(big, sizeof big) ^ (unsigned)big[d * 100];
}
__attribute__((noinline)) unsigned two(int early)
{
  long a[1500];
  char small[16];
  short b[3000];
  int i;
  for (i = 0; i < 1500; i++) a[i] = i * 100003L;
  for (i = 0; i < 16; i++) small[i] = (char)i;
  if (early) return (unsigned)a[1499] + small[15];
  for (i = 0; i < 3000; i++) b[i] = (short)(i ^ a[i % 1500]);
  { unsigned s = 0; for (i = 0; i < 1500; i++) s = s * 31 + (unsigned)a[i]; for (i = 0; i < 3000; i++) s = s * 31 + (unsigned short)b[i]; return s + small[3]; }
}
static unsigned two_ref(void)
{
  static long a[1500]; static short b[3000];
  unsigned s = 0; int i;
  for (i = 0; i < 1500; i++) a[i] = i * 100003L;
  for (i = 0; i < 3000; i++) b[i] = (short)(i ^ a[i % 1500]);
  for (i = 0; i < 1500; i++) s = s * 31 + (unsigned)a[i]; for (i = 0; i < 3000; i++) s = s * 31 + (unsigned short)b[i];
  return s + 3;
}
__attribute__((noinline)) unsigned loop(void)
{
  unsigned s = 0;
  int k;
  for (k = 0; k < 3; k++) {
    unsigned char buf[4096];
    int i;
    for (i = 0; i < 4096; i++) buf[i] = (unsigned char)(i + k);
    s += sum(buf, 4096);
  }
  return s;
}
static unsigned rec_ref(int d)
{
  static unsigned char big[5000];
  unsigned i, s, mine, b;
  for (i = 0; i < sizeof big; i++) big[i] = (unsigned char)(i * 7 + d);
  mine = sum(big, sizeof big); b = big[d * 100];
  if (d == 0) return mine;
  s = rec_ref(d - 1);
  return s ^ mine ^ b;
}
int main(void)
{
  void *sp0 = __kx_bigsp;
  unsigned r = rec(12), rr = rec_ref(12);
  unsigned t1 = two(1), t2 = two(0), l = loop();
  unsigned t1r = 1499 * 100003L + 15, t2r = two_ref(), lr = 0; { int k, i; for (k = 0; k < 3; k++) { unsigned x = 0; for (i = 0; i < 4096; i++) x = x * 31 + (unsigned char)(i + k); lr += x; } }
  printf("%x %x %x %x %x %x %x %x ", r, rr, t1, t1r, t2, t2r, l, lr);
  return !(r == rr && t1 == t1r && sp0 == __kx_bigsp && t2 == t2r && l == lr);
}
