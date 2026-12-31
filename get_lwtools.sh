#!/bin/bash
# get_lwtools.sh -- fetch and build LWTOOLS (the 6809 assembler and linker by William Astle, GPL) into lwtools/bin
#   アセンブラとリンカ (lwasm、lwlink)。もう PATH にあるなら要らない
set -e; cd "$(dirname "$0")"; V=4.21; mkdir -p lwtools/bin; cd lwtools
[ -f lwtools-$V.tar.gz ] || curl -fLO http://www.lwtools.ca/releases/lwtools/lwtools-$V.tar.gz
echo "f668d943ef98be3427d683f5f3903e8e2900eb1cde4a611c988cfbb6c2b39e8f  lwtools-$V.tar.gz" | sha256sum -c
tar xf lwtools-$V.tar.gz; make -C lwtools-$V lwasm lwlink > build.log 2>&1 || { tail build.log; exit 1; }
cp lwtools-$V/lwasm/lwasm lwtools-$V/lwlink/lwlink bin/; echo "OK: lwtools/bin"
