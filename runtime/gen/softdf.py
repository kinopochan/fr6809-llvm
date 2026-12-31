#!/usr/bin/env python3
"""softdf.py > softdf.s -- double の足し算・引き算・掛け算 (__adddf3 / __subdf3 / __muldf3) を 6809 で (2026-12-21)。

答えは compiler-rt の C 版とビット単位で同じ: 最近接偶数への丸め、非正規数、無限大、NaN (a が先、quiet ビットを立てて
返す)、0 の符号。引き算は compiler-rt と同じく b の符号を変えて足す。

遠い関数 3 つ (llc の出力と同じ書式なので farlink がそのまま扱う。常駐に置くには 2 KB を超える)。それぞれが下請けの写しを持つ。

VM の約束: a = <0..<7 (上位から)、b = <8..<15、答え = <0..<7。使うのは呼ぶ側が壊れてよい <0..<31 と D, X, CC。

丸めの共通部 (rpack) の入力: M = <0..<7 (先頭の 1 は bit 60 = <0 の bit 4、その下 8 bit が丸め用、最下位 bit は
はみ出したビットの印)、E = <24:<25 (値 = M / 2^60 * 2^(E - 1023))、符号 = <26 ($80 か 0)。"""
import re
L = []
def o(*xs):
    for x in xs: L.append(x if x.endswith(':') else '\t' + x.replace(' ', '\t', 1))
n = [0]
def lab(p='l'):
    n[0] += 1; return f'.Lsd{n[0]}'

def shr_jam(base):
    """<base..base+7> を <28> ビット (1..64、64 = 全部) 右へ。落ちたビットがあれば最下位に 1"""
    f, s1, s2, bl, sk, fin, done = (lab() for _ in range(7))
    o(f'sd_shr{base}:', 'clr <29', 'ldb <28', 'cmpb #64', f'blo {s1}',
      f'lda <{base}', *[f'ora <{base + k}' for k in range(1, 8)], 'sta <29', 'ldd #0', *[f'std <{base + k}' for k in (0, 2, 4, 6)], f'bra {fin}',
      f'{s1}:', 'cmpb #8', f'blo {s2}', 'lda <29', f'ora <{base + 7}', 'sta <29',
      f'ldd <{base + 5}', f'std <{base + 6}', f'ldd <{base + 3}', f'std <{base + 4}', f'ldd <{base + 1}', f'std <{base + 2}',
      f'lda <{base}', f'sta <{base + 1}', f'clr <{base}', 'ldb <28', 'subb #8', 'stb <28', f'bra {s1}',
      f'{s2}:', 'tstb', f'beq {fin}',
      f'{bl}:', f'lsr <{base}', *[f'ror <{base + k}' for k in range(1, 8)], f'bcc {sk}', 'lda #1', 'sta <29', f'{sk}:', 'decb', f'bne {bl}',
      f'{fin}:', 'lda <29', f'beq {done}', f'lda <{base + 7}', 'ora #1', f'sta <{base + 7}', f'{done}:', 'rts')

def cls(base):
    """B = 0 ゼロ / 1 有限 / 2 無限大 / 3 NaN"""
    fin, nan, one = lab(), lab(), lab()
    o(f'sd_cls{base}:', f'ldd <{base}', 'anda #$7F', 'cmpd #$7FF0', f'blo {fin}', f'bhi {nan}',
      *[x for k in (2, 4, 6) for x in (f'ldd <{base + k}', f'bne {nan}')], 'ldb #2', 'rts', f'{nan}:', 'ldb #3', 'rts',
      f'{fin}:', 'cmpd #0', f'bne {one}', *[x for k in (2, 4, 6) for x in (f'ldd <{base + k}', f'bne {one}')], 'clrb', 'rts', f'{one}:', 'ldb #1', 'rts')

def copy_b(): o(*[x for k in (0, 2, 4, 6) for x in (f'ldd <{8 + k}', f'std <{k}')])
def is_special(base, sp):
    """a (b) が 0、無限大、NaN なら sp へ"""
    ok = lab()
    o(f'ldd <{base}', 'anda #$7F', 'cmpd #$7FF0', f'lbhs {sp}', 'cmpd #$0010', f'bhs {ok}', 'cmpd #0', f'bne {ok}',
      f'ldd <{base + 2}', f'bne {ok}', f'ldd <{base + 4}', f'bne {ok}', f'ldd <{base + 6}', f'lbeq {sp}', f'{ok}:')

def helpers():
    # ---------------------------------------------------------------- rpack
    up, done, den, nrm, pk, cnt = 'sd_up', 'sd_done', 'sd_den', 'sd_nrm', 'sd_pk', 'sd_cnt'
    o('sd_rpack:', 'ldd <24', 'cmpd #$7FF', 'lbge sd_inf', 'cmpd #0', f'bgt {nrm}',
      # 非正規数: 1 - E ビット右へ (64 以上は全部)
      'coma', 'comb', 'addd #2', 'cmpd #64', f'blo {cnt}', 'ldb #64', f'{cnt}:', 'stb <28', 'jsr sd_shr0', 'clra', 'clrb', f'bra {pk}',
      f'{nrm}:', 'subd #1',
      # 答え = (E - 1) << 52 + M >> 8 (M の bit 60 の 1 が指数に 1 足す)、丸めは M の最下位バイト
      f'{pk}:', 'aslb', 'rola', 'aslb', 'rola', 'aslb', 'rola', 'aslb', 'rola', 'addb <0', 'adca #0', 'std <30',
      'ldb <7', 'stb <27', 'ldd <5', 'std <6', 'ldd <3', 'std <4', 'ldd <1', 'std <2', 'ldd <30', 'ora <26', 'std <0',
      'ldb <27', 'cmpb #$80', f'bhi {up}', f'bne {done}', 'ldb <7', 'lsrb', f'bcc {done}',
      f'{up}:', 'ldd <6', 'addd #1', 'std <6', f'bcc {done}', 'ldd <4', 'addd #1', 'std <4', f'bcc {done}',
      'ldd <2', 'addd #1', 'std <2', f'bcc {done}', 'ldd <0', 'addd #1', 'std <0', f'{done}:', 'rts',
      'sd_inf:', 'lda <26', 'ora #$7F', 'ldb #$F0', 'std <0', 'ldd #0', 'std <2', 'std <4', 'std <6', 'rts',
      'sd_qnan:', 'ldd #$7FF8', 'std <0', 'ldd #0', 'std <2', 'std <4', 'std <6', 'rts')
    shr_jam(0); shr_jam(8); cls(0); cls(8)


def add(fn):
    # ---------------------------------------------------------------- add / sub
    if fn == '__subdf3': o('lda <8', 'eora #$80', 'sta <8')
    is_special(0, 'sd_asp'); is_special(8, 'sd_asp')
    ns, sw = lab(), lab()
    o('ldd <8', 'anda #$7F', 'std <16', 'ldd <0', 'anda #$7F', 'cmpd <16', f'bhi {ns}', f'blo {sw}')
    for k in (2, 4): o(f'ldd <{k}', f'cmpd <{8 + k}', f'bhi {ns}', f'blo {sw}')
    o('ldd <6', 'cmpd <14', f'bhs {ns}', f'{sw}:', *[x for k in (0, 2, 4, 6) for x in (f'ldd <{k}', f'ldx <{8 + k}', f'std <{8 + k}', f'stx <{k}')])
    o(f'{ns}:', 'lda <0', 'anda #$80', 'sta <26', 'eora <8', 'anda #$80', 'sta <27')
    def unpack8(base, store):
        """<base..> を [frac の上 4 bit | 暗黙の 1, 残り 6 バイト, 0] に。指数 (非正規数は 1) を store へ"""
        nn, mm = lab(), lab()
        o(f'ldd <{base}', 'anda #$7F', *['lsra', 'rorb'] * 4, 'cmpd #0', f'bne {nn}', 'ldd #1', f'std <{store}', f'ldd <{base + 1}', 'anda #$0F', f'bra {mm}',
          f'{nn}:', f'std <{store}', f'ldd <{base + 1}', 'anda #$0F', 'ora #$10',
          f'{mm}:', f'std <{base}', f'ldd <{base + 3}', f'std <{base + 2}', f'ldd <{base + 5}', f'std <{base + 4}', f'lda <{base + 7}', 'clrb', f'std <{base + 6}')
    unpack8(0, 24); unpack8(8, 16)
    noshift, c64, sub, rp, nz, l8, bits, nj = (lab() for _ in range(8))
    o('ldd <24', 'subd <16', f'beq {noshift}', 'cmpd #64', f'blo {c64}', 'ldb #64', f'{c64}:', 'stb <28', 'jsr sd_shr8',
      f'{noshift}:', 'tst <27', f'bmi {sub}',
      'ldd <6', 'addd <14', 'std <6', 'ldd <4', 'adcb <13', 'adca <12', 'std <4', 'ldd <2', 'adcb <11', 'adca <10', 'std <2',
      'ldd <0', 'adcb <9', 'adca <8', 'std <0', 'bita #$20', f'beq {rp}',
      'lsr <0', *[f'ror <{k}' for k in range(1, 8)], f'bcc {nj}', 'lda <7', 'ora #1', 'sta <7', f'{nj}:', 'ldd <24', 'addd #1', 'std <24',
      f'{rp}:', 'jmp sd_rpack',
      f'{sub}:', 'ldd <6', 'subd <14', 'std <6', 'ldd <4', 'sbcb <13', 'sbca <12', 'std <4', 'ldd <2', 'sbcb <11', 'sbca <10', 'std <2',
      'ldd <0', 'sbcb <9', 'sbca <8', 'std <0', f'bne {nz}', 'ldd <2', f'bne {nz}', 'ldd <4', f'bne {nz}', 'ldd <6', f'bne {nz}', 'rts',   # 0 ちょうど = +0
      f'{nz}:', f'{l8}:', 'lda <0', f'bne {bits}', 'lda <1', 'cmpa #$10', f'bhs {bits}',
      'ldd <1', 'std <0', 'ldd <3', 'std <2', 'ldd <5', 'std <4', 'lda <7', 'clrb', 'std <6', 'ldd <24', 'subd #8', 'std <24', f'bra {l8}',
      f'{bits}:', 'lda <0', 'bita #$10', 'lbne sd_rpack', 'asl <7', *[f'rol <{k}' for k in range(6, -1, -1)], 'ldd <24', 'subd #1', 'std <24', f'bra {bits}')
    # 0 / 無限大 / NaN (compiler-rt と同じ順)
    a3, b3, a2, a0, retb = (lab() for _ in range(5))
    o('sd_asp:', 'jsr sd_cls8', 'stb <17', 'jsr sd_cls0', 'stb <16', 'cmpb #3', f'bne {a3}', 'lda <1', 'ora #8', 'sta <1', 'rts',
      f'{a3}:', 'lda <17', 'cmpa #3', f'bne {b3}'); copy_b(); o('lda <1', 'ora #8', 'sta <1', 'rts',
      f'{b3}:', 'lda <16', 'cmpa #2', f'bne {a2}', 'lda <17', 'cmpa #2', 'bne sd_rts', 'lda <0', 'eora <8', 'bpl sd_rts', 'jmp sd_qnan',
      f'{a2}:', 'lda <17', 'cmpa #2', f'beq {retb}', 'lda <16', f'bne {a0}', 'lda <17', f'bne {retb}', 'lda <0', 'anda <8', 'sta <0', 'rts',
      f'{a0}:', 'rts', f'{retb}:'); copy_b(); o('sd_rts:', 'rts')


def mul(fn):
    # ---------------------------------------------------------------- mul
    is_special(0, 'sd_msp'); is_special(8, 'sd_msp')
    o('lda <0', 'eora <8', 'anda #$80', 'pshs a')
    def unpack7(base, dst, ex):
        """仮数を dst..dst+6 に (暗黙の 1 は bit 52)。非正規数は bit 52 に 1 が来るまで左へ寄せ、その分だけ指数を減らす。
        指数: ex = 'm' なら <30:<31、'x' なら X"""
        nn, dn, lp = lab(), lab(), lab()
        st = (lambda: 'std <30') if ex == 'm' else (lambda: 'tfr d,x')
        dec = ['ldd <30', 'subd #1', 'std <30'] if ex == 'm' else ['leax -1,x']
        o(f'ldd <{base}', 'anda #$7F', *['lsra', 'rorb'] * 4, st(),
          f'ldd <{base + 1}', 'anda #$0F', f'std <{dst}', f'ldd <{base + 3}', f'std <{dst + 2}', f'ldd <{base + 5}', f'std <{dst + 4}', f'lda <{base + 7}', f'sta <{dst + 6}')
        o('ldd <30' if ex == 'm' else 'cmpx #0', f'beq {dn}', f'lda <{dst}', 'ora #$10', f'sta <{dst}', f'bra {nn}',
          f'{dn}:', 'ldd #1', st(), f'{lp}:', f'lda <{dst}', 'bita #$10', f'bne {nn}', f'asl <{dst + 6}', *[f'rol <{dst + k}' for k in range(5, -1, -1)], *dec, f'bra {lp}', f'{nn}:')
        for _ in range(2): o(f'asl <{dst + 6}', *[f'rol <{dst + k}' for k in range(5, -1, -1)])     # 先頭を bit 54 へ
    unpack7(0, 16, 'm'); unpack7(8, 23, 'x')
    o('tfr x,d', 'addd <30', 'subd #1023', 'pshs d')
    # 積 P = <0..<13> (上位から)。桁 c (下から) ごとに A[i] * B[c - i] を 24 bit (<30>:<14>:<15>) に足す
    A = lambda i: 22 - i
    B = lambda j: 29 - j
    o('lda <22', 'ldb <29', 'mul', 'stb <13', 'tfr a,b', 'clra', 'std <14', 'clr <30')
    for c in range(1, 13):
        for i in range(max(0, c - 6), min(6, c) + 1):
            k = lab(); o(f'lda <{A(i)}', f'ldb <{B(c - i)}', 'mul', 'addd <14', 'std <14', f'bcc {k}', 'inc <30', f'{k}:')
        if c < 12: o('ldb <15', f'stb <{13 - c}', 'lda <30', 'ldb <14', 'std <14', 'clr <30')
        else: o('std <0')        # 一番上の 2 バイト (<30> は 0)
    nc, nj2 = lab(), lab()
    o('lda <8', *[f'ora <{k}' for k in range(9, 14)], 'sta <28', 'puls d', 'std <24', 'puls a', 'sta <26',
      'lda <0', 'bita #$20', f'beq {nc}', 'lsr <0', *[f'ror <{k}' for k in range(1, 8)], f'bcc {nj2}', 'lda #1', 'sta <28', f'{nj2}:',
      'ldd <24', 'addd #1', 'std <24', f'{nc}:', 'lda <28', 'lbeq sd_rpack', 'lda <7', 'ora #1', 'sta <7', 'jmp sd_rpack')
    m3, m2, mb2, zero, inf = (lab() for _ in range(5))
    o('sd_msp:', 'lda <0', 'eora <8', 'anda #$80', 'sta <26', 'jsr sd_cls8', 'stb <17', 'jsr sd_cls0', 'stb <16', 'cmpb #3', f'bne {m3}', 'lda <1', 'ora #8', 'sta <1', 'rts',
      f'{m3}:', 'lda <17', 'cmpa #3', f'bne {m2}'); copy_b(); o('lda <1', 'ora #8', 'sta <1', 'rts',
      f'{m2}:', 'lda <16', 'cmpa #2', f'bne {mb2}', 'lda <17', 'lbeq sd_qnan', 'jmp sd_inf',
      f'{mb2}:', 'lda <17', 'cmpa #2', f'bne {zero}', 'lda <16', 'lbeq sd_qnan', 'jmp sd_inf',
      f'{zero}:', 'lda <26', 'clrb', 'std <0', 'ldd #0', 'std <2', 'std <4', 'std <6', 'rts')

out = ['; ' + l if l else ';' for l in __doc__.split('\n')] + ['']
for k, (fn, f) in enumerate((('__adddf3', add), ('__subdf3', add), ('__muldf3', mul))):
    L.clear()
    f(fn); helpers()
    # 下請けの名前もこの関数の中だけの物に
    t = '\n'.join(L)
    for nm in sorted(set(re.findall(r'\bsd_\w+', t)), key=len, reverse=True):
        t = re.sub(r'\b%s\b' % nm, '.L%s_%s' % (fn[2:], nm[3:]), t)
    out += [f'\t.section\t.text.{fn},"ax",@progbits', f'\t.globl\t{fn}', '\t.p2align\t1', f'\t.type\t{fn},@function', f'{fn}:', t,
            f'.Lfunc_end{k}:', f'\t.size\t{fn}, .Lfunc_end{k}-{fn}', '']
print('\n'.join(out))
