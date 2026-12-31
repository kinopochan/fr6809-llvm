#!/usr/bin/env python3
"""gen_bits.py 本数 --seed n -- ビットの取り出し、定数の掛け算、64bit の即値・比較・シフト (2026-12-21)。答えは Python で出す。"""
import argparse, os, random
ap = argparse.ArgumentParser(); ap.add_argument('n', type=int); ap.add_argument('--seed', type=int, default=1); a = ap.parse_args()
D = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'build/gen'); os.makedirs(D, exist_ok=True)
W = dict(i16=16, u16=16, i32=32, u32=32, i64=64, u64=64, u8=8, i8=8)
def wrap(v, t): v &= (1 << W[t]) - 1; return v - (1 << W[t]) if t[0] == 'i' and v >> (W[t] - 1) else v
def lit(v, t): v = wrap(v, t); return f'({t})0x{v & ((1 << W[t]) - 1):x}ull'
for n in range(a.n):
    R = random.Random(f'{a.seed}/{n}'); fs, cs = [], []
    for i in range(40):
        t = R.choice(['i16', 'u16', 'i32', 'u32', 'i64', 'u64', 'i64', 'u64']); w = W[t]; r = R.choice(['u8', 'i8', 'u16', 'i16', 'u32', 'i32', 'u64', 'i64'])
        edge = lambda: R.choice([0, 1, -1, 1 << (w - 1), (1 << (w - 1)) - 1, R.getrandbits(w), R.getrandbits(w), R.getrandbits(8), -R.getrandbits(8), 1 << R.randrange(w), R.getrandbits(w) & ~0xFFFF])
        k, m, c = R.randrange(w), R.choice([255, 127, 15, 1, 7, 63, R.randint(1, 255), 0xFFFF]), edge()
        op = R.choice(['bf', 'bf', 'sh', 'sh', 'mul', 'mul', 'mulz', 'imm', 'imm', 'cmp', 'cmp', 'cmp2', 'sel', 'mulbb'])
        xs = [wrap(edge(), t) for _ in range(6)]; mc = R.choice([3, 5, 12, 20, 255, 7, 100, R.randint(2, 255)])
        o = R.choice(['+', '-', '&', '|', '^']); q = R.choice(['<', '<=', '>', '>=', '==', '!=']); s = R.choice(['<<', '>>'])
        ev = lambda x, o, y: eval(f'x {o} y', dict(x=x, y=y))
        if op == 'bf': e, f = f'(x >> {k}) & {m}', lambda x: (x >> k) & m
        elif op == 'sh': e, f = (f'({t})((u{w})x << {k})', lambda x: wrap(x << k, t)) if s == '<<' else (f'x >> {k}', lambda x: x >> k)
        elif op == 'mul': e, f = f'({t})((u{max(w, 32)})x * {mc})', lambda x: wrap(x * mc, t)
        elif op == 'mulz': e, f = f'(u32)(u16)x * {mc}u + (u32)((x >> {k}) & 255) * {mc}u', lambda x: ((x & 0xFFFF) * mc + ((x >> k) & 255) * mc) & 0xFFFFFFFF
        elif op == 'mulbb': e, f = f'(u32)(u8)x * (u8)(x >> {w - 8})', lambda x: (x & 255) * ((x >> (w - 8)) & 255)
        elif op == 'imm': e, f = f'({t})((u{w})x {o} (u{w}){lit(c, t)})', lambda x: wrap(ev(x, o, wrap(c, t)), t)
        elif op == 'cmp': e, f = f'(x {q} {lit(c, t)}) ? 5 : 9', lambda x: 5 if ev(x, q, wrap(c, t)) else 9
        elif op == 'cmp2': e, f = f'x {q} y', lambda x: None
        else: e, f = f'x {q} y ? x : y', lambda x: None
        two = op in ('cmp2', 'sel')
        fs.append(f'static NI {r} f{i}({t} x{f", {t} y" if two else ""}) {{ return ({r})({e}); }}' if R.random() < .6 or r != 'u8' else
                  f'static NI {r} f{i}({t} x{f", {t} y" if two else ""}) {{ {r} z = ({r})({e}); if (z) g++; return z; }}')
        for x in xs:
            y = wrap(R.choice([x, x + 1, x - 1, edge(), x ^ (1 << R.randrange(w))]), t)
            v = f(x) if not two else (int(ev(x, q, y)) if op == 'cmp2' else x if ev(x, q, y) else y)
            cs.append(f'    if (f{i}({lit(x, t)}{", " + lit(y, t) if two else ""}) != {lit(v, r)}) bad({i}, {x & 0xFFFF});')
    src = '#include <stdint.h>\nextern int printf(const char *, ...); extern void abort(void);\n#define NI __attribute__((noinline))\n' + ''.join(f'typedef {"u" if t[0] == "u" else ""}int{W[t]}_t {t}; ' for t in W) + \
        '\nvolatile int g, nbad;\nstatic NI void bad(int i, int x) { printf("f%d x=%d\\n", i, x); nbad++; }\n' + '\n'.join(fs) + '\n' + \
        '\n'.join(f'static NI void m{j}(void)\n{{\n' + '\n'.join(cs[j * 30:j * 30 + 30]) + '\n}' for j in range(len(cs) // 30)) + \
        '\nint main(void)\n{\n' + ''.join(f'    m{j}();\n' for j in range(len(cs) // 30)) + '    if (nbad) abort();\n    return 0;\n}\n'
    open(f'{D}/bits{a.seed}_{n}.c', 'w').write(src)
print('bits:', a.n, '個')
