#!/bin/bash
# cc.sh OUT SOURCE.c... [-- clang options] -- compile and link for FR6809: OUT.bin (raw, loaded at $1000)
#   FR6809 用に組む。何も書かなければ、C ライブラリ (lib/build) だけ作る。lib/ を直したら lib/build を消す
set -e
D=$(cd "$(dirname "$0")" && pwd); L=$D/llvm-project; B=$L/build/bin; [ -x "$D/bin/clang" ] && B=$D/bin      # 組み済みの配布物なら bin/ に入っている
[ -x "$D/lwtools/bin/lwasm" ] && PATH=$D/lwtools/bin:$PATH; command -v lwasm lwlink > /dev/null || { echo "lwasm / lwlink not found: run ./get_lwtools.sh"; exit 1; }
RT=$L/compiler-rt/lib/builtins; [ -d "$D/builtins" ] && RT=$D/builtins; O=$D/lib/build; W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
CF=(-target fr6809 -Xclang -target-feature -Xclang +int32 -Xclang -target-feature -Xclang +softfp16 -nostdlibinc -isystem "$D/lib/include" -ffunction-sections -O2)
if [ ! -f "$O/ok" ]; then mkdir -p "$O"; rm -f "$O"/*.s                # 小数などの計算は compiler-rt から。足し引き掛けの double は runtime/softdf.s
  (ls "$D"/lib/*.c; cd "$RT"; ls "$PWD"/*.c | grep -E '/((add|sub|mul|div)[sd]f3|fix(uns)?[sd]f[sd]i|float(un)?[sd]i[sd]f|extend(sfdf|hfsf)2|trunc(dfsf|sfhf|dfhf)2|fp_mode|muldi3|(mul|div)[sd]c3|powi[sd]f2|bswap[sd]i2|(abs|neg|add|sub|mul)v[sd]i[23]|mulo[sd]i4|ash[lr]di3|lshrdi3|u?cmpdi2)\.c$' | grep -vE '/(add|sub|mul)df3\.c$') |
    xargs -P "$(nproc)" -I{} sh -c 'o=$1; shift; "$@" -ffreestanding -fno-builtin -w -S "{}" -o "$o/$(basename "{}" .c).s"' sh "$O" "$B/clang" "${CF[@]}" "-ffile-prefix-map=$D/=" "-I$RT"
  cp "$D/runtime/softdf.s" "$O/"; touch "$O/ok"
fi
[ $# = 0 ] && exit
OUT=$1; shift; S=(); while [ $# -gt 0 ] && [ "$1" != -- ]; do S+=("$1"); shift; done; [ "$1" = -- ] && shift; F=(); i=0
for s in "${S[@]}"; do i=$((i+1)); f=$W/u${i}_$(basename "${s%.*}").s; case $s in *.s) cp "$s" "$f";; *) "$B/clang" "${CF[@]}" "$@" -S "$s" -o "$f";; esac; F+=("$f"); done
(cd "$W"; python3 "$D/runtime/farlink.py" -q --gc -o OUT.SYS --rtdir "$D/runtime" --clang "$B/clang" --stack-pages 4 --rtmap fp16k:,fpconv: --rtadd muldi,clz,mem --lib "$O" "${F[@]}" > log 2>&1) || { grep -E 'ERROR|External symbol|^farlink:|Error:' "$W/log" | grep -v CalledProcess | sort -u | head -20 || cat "$W/log"; echo "link failed"; exit 1; }
mv "$W/OUT.SYS" "$OUT.bin"
