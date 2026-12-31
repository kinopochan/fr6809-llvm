/* shmul.c -- 変数回のシフト (8/16/32/64bit、全部の回数) と 16bit どうしの掛け算を、1 ビットずつの計算と比べる (2026-12-31) */
typedef unsigned char u8; typedef signed char i8; typedef unsigned short u16; typedef short i16; typedef unsigned int u32; typedef int i32; typedef unsigned long long u64; typedef long long i64;
#ifndef SEED
#define SEED 1
#endif
#ifndef N
#define N 60
#endif
extern void abort(void);
static u32 sd = SEED * 2654435761u; static u32 rnd(void) { sd ^= sd << 13; sd ^= sd >> 17; sd ^= sd << 5; return sd; }
#define NI __attribute__((noinline))
#define OPS(T, U, S) NI T shl##T(T a, u8 n) { return (T)((U)a << n); } NI T shr##T(T a, u8 n) { return (T)((U)a >> n); } NI T sar##T(T a, u8 n) { return (T)((S)a >> n); } \
  NI T self##T(T a) { return (T)((U)a << ((u8)a & (sizeof(T) * 8 - 1))); } NI T selr##T(T a) { return (T)((S)a >> ((u8)a & (sizeof(T) * 8 - 1))); } \
  NI T zig##T(T a, i16 e) { return e < 0 ? (T)((U)a >> -e) : (T)((U)a << e); } \
  NI u8 keep##T(T a, u8 n, T *r) { *r = (T)((U)a << n); r[1] = (T)((S)a >> n); return n; }
OPS(u8, u8, i8) OPS(u16, u16, i16) OPS(u32, u32, i32) OPS(u64, u64, i64)
#define REF(T, W) static T rl##T(T a, u8 n) { while (n--) a = (T)(a + a); return a; } static T rr##T(T a, u8 n, u8 s) { volatile T v = a; u8 top = s && a >> (W - 1); while (n--) { v = (T)(v / 2); if (top) v |= (T)1 << (W - 1); } return v; }
REF(u8, 8) REF(u16, 16) REF(u32, 32) REF(u64, 64)
#define CK(x) do { if (!(x)) abort(); } while (0)
#define RUN(T, W) for (k = 0; k < N; k++) { T a = (T)(((u64)rnd() << 32) | rnd()), r[2]; if (k == 1) a = 0; if (k == 2) a = (T)-1; if (k == 3) a = (T)1 << (W - 1); if (k == 4) a = (T)~((T)1 << (W - 1)); \
  for (n = 0; n < W; n++) { CK(shl##T(a, n) == rl##T(a, n)); CK(shr##T(a, n) == rr##T(a, n, 0)); CK(sar##T(a, n) == rr##T(a, n, 1)); CK(zig##T(a, n) == rl##T(a, n)); CK(zig##T(a, -(i16)n) == rr##T(a, n, 0)); \
    CK(keep##T(a, n, r) == n && r[0] == rl##T(a, n) && r[1] == rr##T(a, n, 1)); } \
  n = (u8)a & (W - 1); CK(self##T(a) == rl##T(a, n)); CK(selr##T(a) == rr##T(a, n, 1)); }
NI i32 ss(i16 a, i16 b) { return (i32)a * b; } NI u32 uu(u16 a, u16 b) { return (u32)a * b; } NI i32 su(i16 a, u16 b) { return (i32)((i32)a * (i32)b); } NI i32 sq(i16 a) { return (i32)a * a; } NI u32 uq(u16 a) { return (u32)a * a; }
NI i32 kn(i16 a) { return (i32)a * -1234; } NI i32 kp(i16 a) { return (i32)a * 23170; } NI u32 ku(u16 a) { return (u32)a * 51111u; } NI i32 lw(i32 a, i16 b) { return a * b; }
static u32 ref(u32 a, u32 b) { u32 r = 0; while (b) { if (b & 1) r += a; a += a; b /= 2; } return r; }
#define Q(n) NI i16 qs##n(i32 a) { return (i16)(a >> n); } NI u16 qu##n(u32 a) { return (u16)(a >> n); } NI i16 qm##n(i16 a, i16 b) { return (i16)(((i32)a * b) >> n); }
Q(1) Q(2) Q(3) Q(4) Q(5) Q(6) Q(7) Q(9) Q(10) Q(11) Q(12) Q(13) Q(14) Q(15) Q(17) Q(20) Q(23)
#define QC(n) CK((u16)qs##n((i32)c) == (u16)rru32(c, n, 1)); CK(qu##n(c) == (u16)rru32(c, n, 0)); CK((u16)qm##n(a, b) == (u16)rru32(ref((u32)(i32)a, (u32)(i32)b), n, 1));
int main(void)
{
    static const i16 E[] = { 0, 1, -1, 2, 255, 256, -256, 257, 127, 128, -128, 32767, -32768, -32767, 0x7F00, (i16)0xFF00, (i16)0x80FF }; u16 k, j; u8 n; const u8 ne = sizeof E / sizeof *E;
    RUN(u8, 8) RUN(u16, 16) RUN(u32, 32) RUN(u64, 64)
    for (k = 0; k < ne * ne + 40 * N; k++) {
        i16 a = k < ne * ne ? E[k / ne] : (i16)rnd(), b = k < ne * ne ? E[k % ne] : (i16)rnd(); u32 A = (u32)(i32)a, U = (u16)a, c = rnd();
        CK((u32)ss(a, b) == ref(A, (u32)(i32)b)); CK(uu(a, b) == ref(U, (u16)b)); CK((u32)su(a, b) == ref(A, (u16)b)); CK((u32)sq(a) == ref(A, A)); CK(uq(a) == ref(U, U));
        CK((u32)kn(a) == ref(A, (u32)-1234)); CK((u32)kp(a) == ref(A, 23170)); CK(ku(a) == ref(U, 51111u)); CK((u32)lw(c, b) == ref(c, (u32)(i32)b));
        if (k < ne * ne || k % 8 == 0) { QC(1) QC(2) QC(3) QC(4) QC(5) QC(6) QC(7) QC(9) QC(10) QC(11) QC(12) QC(13) QC(14) QC(15) QC(17) QC(20) QC(23) }
    }
    (void)j; return 0;
}
