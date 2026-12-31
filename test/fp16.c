/* fp16.c -- _Float16 とベクトル (half4) の計算、比較、変換。答えは PC の gcc で出して -DWANT= で渡す (2027-01-01)
 * -DNORMAL: 非正規数が入る所・出る所を外す (fp16 の回路が 0 とみなす場合に) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
typedef _Float16 h; typedef uint16_t u16; typedef uint32_t u32; typedef int16_t i16; typedef int32_t i32;
#define NI __attribute__((noinline))
#ifndef N
#define N 1500
#endif
#ifdef __FR6809__
typedef h h4 __attribute__((ext_vector_type(4)));
#else
typedef h h4 __attribute__((vector_size(8)));
#endif
h sqrtf16(h); float sqrtf(float);
#ifdef __FR6809__
#define SQ(a) __builtin_sqrtf16(a)
#else
#define SQ(a) ((h)__builtin_sqrtf((float)(a)))
#endif
static u32 hs = 2166136261u, sd = 12345;
static u16 bits(h a) { u16 u; memcpy(&u, &a, 2); return (u & 0x7FFF) > 0x7C00 ? 0x7E00 : u; }
static h mk(u16 u) { h a; memcpy(&a, &u, 2); return a; }
static u32 rnd(void) { sd ^= sd << 13; sd ^= sd >> 17; sd ^= sd << 5; return sd; }
static void add(u32 v) { hs = (hs ^ v) * 16777619u; hs ^= hs >> 13; }
static int den(h a) { u16 u = bits(a); return !(u & 0x7C00) && (u & 0x3FF); }
static void out(h a) {
#ifdef NORMAL
    if (den(a) || !(bits(a) & 0x7FFF) || (bits(a) & 0x7FFF) == 0x400) return;
#endif
    add(bits(a)); }
static NI h f_add(h a, h b) { return a + b; } static NI h f_sub(h a, h b) { return a - b; } static NI h f_mul(h a, h b) { return a * b; } static NI h f_div(h a, h b) { return a / b; }
static NI h f_neg(h a) { return -a; } static NI h f_sqrt(h a) { return SQ(a); } static NI h f_max(h a, h b) { return a > b ? a : b; }
static NI int f_cmp(h a, h b) { return (a < b) | (a <= b) << 1 | (a == b) << 2 | (a != b) << 3 | (a >= b) << 4 | (a > b) << 5; }
static NI h i2h(i32 a) { return (h)a; } static NI h u2h(u32 a) { return (h)a; } static NI h s2h(i16 a) { return (h)a; } static NI i32 h2i(h a) { return (i32)a; }
static NI h f2h(float a) { return (h)a; } static NI float h2f(h a) { return a; } static NI h d2h(double a) { return (h)a; }
static NI h4 v_ma(h4 a, h4 b) { return a * b + a; } static NI h4 v_ds(h4 a, h4 b) { return a / b - b; } static NI h lane(h4 v, int i) { return v[i]; }
static h pick(void) {
    static const u16 e[] = { 0, 0x8000, 0x3C00, 0xBC00, 0x7BFF, 0xFBFF, 0x7C00, 0xFC00, 0x7E00, 0x0400, 0x8400, 0x3555, 0x4248, 1, 0x03FF };
    u32 r = rnd(); h a = (r & 7) == 0 ? mk(e[(r >> 8) % (sizeof(e) / 2)]) : (r & 1) ? mk((u16)(r >> 16)) : mk((u16)(((r >> 16) & 0x8FFF) + 0x3000));
#ifdef NORMAL
    while (den(a)) a = mk((u16)(rnd() >> 16));
#endif
    return a; }
int main(void)
{
    int i, k;
    for (i = 0; i < N; i++) {
        h a = pick(), b = pick(); u32 r = rnd(); float f; u32 fb; h4 x, y, z;
        out(f_add(a, b)); out(f_sub(a, b)); out(f_mul(a, b)); out(f_div(a, b)); out(f_max(a, b)); add(f_cmp(a, b)); add(bits(f_neg(a))); out(f_sqrt(a));
        out(i2h((i32)r >> (r & 31))); out(u2h(r >> (r & 31))); out(s2h((i16)r)); if (h2f(a) > -65000 && h2f(a) < 65000) add((u32)h2i(a));
        f = h2f(a); if (f == f) { memcpy(&fb, &f, 4); add(fb); out(f2h(f * 1.0009765625f)); out(d2h((double)f * 1.00048828125)); }
        for (k = 0; k < 4; k++) { x[k] = pick(); y[k] = pick(); }
        z = v_ma(x, y); for (k = 0; k < 4; k++) out(lane(z, k)); z = v_ds(x, y); for (k = 0; k < 4; k++) out(z[k]);
    }
#if defined(__FR6809__) && !defined(WANT)
#define WANT 0x2f42850e          /* N = 1500 のときの PC の答え */
#endif
#ifdef WANT
    if (hs != WANT) { printf("NG %08lx\n", (unsigned long)hs); abort(); }
#else
    printf("0x%08lx\n", (unsigned long)hs);
#endif
    return 0;
}
