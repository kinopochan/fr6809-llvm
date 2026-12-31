#!/bin/bash
# run.sh [N] -- compile random C programs at -O0/1/2/3/s, run them on the emulator, and compare with the answers of this PC
#   でたらめな C を N 本ずつ (既定 20) 作り、エミュレータで走らせて、PC の答えと比べる。test/*.c も走らせる
#   Needs ../fr6809 (github.com/kinopochan/fr6809; or FR6809=dir), and gcc for this PC (x86-64)
cd "$(dirname "$0")/.."; N=${1:-20}; export P=${FR6809:-$PWD/../fr6809}; [ -x "$P/emu/emu" ] || "$P/emu/build.sh" || exit 1; ./cc.sh || exit 1
rm -rf test/build; for k in rnd args edge; do python3 test/gen.py $k $N; done; python3 test/gen_bits.py $N
one() {
  f=$1; o=$2; w=$(mktemp -d)
  if ! ./cc.sh $w/t $f -- -O$o -fwrapv -ffp-contract=off -w > $w/log 2>&1; then echo "FAIL $f -O$o: $(grep -m1 -i error $w/log)"
  else timeout 100 "$P/emu/emu" $w/t.bin > $w/log 2>&1; r=$?; [ $r = 0 ] && echo PASS || echo "FAIL $f -O$o: exit $r $(tail -c 100 $w/log)"; fi
  rm -rf $w; }
export -f one
for f in test/*.c test/build/gen/*.c; do for o in 0 1 2 3 s; do echo $f $o; done; done | xargs -P "$(nproc)" -L1 bash -c 'one $0 $1' > test/build/result
grep -v ^PASS test/build/result | head -20; p=$(grep -c ^PASS test/build/result); f=$(grep -vc ^PASS test/build/result); echo "passed $p, failed $f"; [ $f = 0 ] && [ $p -gt 0 ]
