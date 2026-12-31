/* sfalias.c -- float / double の比較と clz (コンパイラが呼ぶ関数)
 *
 * 戻り値は int の幅によらず 16bit (R0)。バックエンドの約束 (FR6809ISelLowering の getCmpLibcallReturnType /
 * LowerCountOp) で、compiler-rt の比較は機械の語の幅で返すので使えない。ビット列を整数として比べる。
 * 値は「負 / 0 / 正」で、どちらかが NaN のとき、eq / ne / lt / le は 1、gt / ge は -1。 */
typedef union { double d; struct { unsigned hi, lo; } w; } du;      /* ビッグエンディアン */
typedef union { float f; unsigned w; } fu;

static short cmp(unsigned ah, unsigned al, unsigned bh, unsigned bl)
{
    short neg;
    if (!((ah | bh) << 1 | al | bl)) return 0;                      /* +0 と -0 */
    if ((ah ^ bh) >> 31) return ah >> 31 ? -1 : 1;
    neg = ah >> 31 ? -1 : 1;
    if (ah != bh) return ah < bh ? -neg : neg;
    if (al != bl) return al < bl ? -neg : neg;
    return 0;
}
static short nan2(du a, du b)
{
    unsigned x = a.w.hi & 0x7FFFFFFFu, y = b.w.hi & 0x7FFFFFFFu;
    return x > 0x7FF00000u || (x == 0x7FF00000u && a.w.lo) || y > 0x7FF00000u || (y == 0x7FF00000u && b.w.lo);
}
static short dcmp(double p, double q, short n)
{
    du a, b;
    a.d = p; b.d = q;
    return nan2(a, b) ? n : cmp(a.w.hi, a.w.lo, b.w.hi, b.w.lo);
}
static short fcmp(float p, float q, short n)
{
    fu a, b;
    a.f = p; b.f = q;
    if ((a.w & 0x7FFFFFFFu) > 0x7F800000u || (b.w & 0x7FFFFFFFu) > 0x7F800000u) return n;
    return cmp(a.w, 0, b.w, 0);
}
#define D(name, n) short name(double a, double b) { return dcmp(a, b, n); }
#define F(name, n) short name(float a, float b) { return fcmp(a, b, n); }
D(__eqdf2, 1) D(__nedf2, 1) D(__ltdf2, 1) D(__ledf2, 1) D(__gtdf2, -1) D(__gedf2, -1)
F(__eqsf2, 1) F(__nesf2, 1) F(__ltsf2, 1) F(__lesf2, 1) F(__gtsf2, -1) F(__gesf2, -1)

/* 上から続く 0 の数 (ランタイムの rt_clz.s には 64bit しかない)。戻り値は int の幅によらず 16bit
 * (FR6809ISelLowering.cpp の LowerCountOp) */
short __clzsi2(unsigned v)
{
    short n = 0;
    if (!(v >> 16)) { n += 16; v <<= 16; }
    if (!(v >> 24)) { n += 8; v <<= 8; }
    while (!(v & 0x80000000u) && n < 32) { n++; v <<= 1; }
    return n;
}
