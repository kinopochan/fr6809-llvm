#!/bin/bash
# release.sh VERSION -- make dist/fr6809-llvm-VERSION-linux-x86_64.tar.xz: the compiler, already built, with the C library, cc.sh and the sample
#   配布物を作る。build.sh を一度走らせてから。余計な部品に頼らないように、別の場所 (llvm-project/build-release) で組み直す
#   LWTOOLS は GPL なので入れない。広げた人が ./get_lwtools.sh で取ってくる
set -e
cd "$(dirname "$0")"; V=${1:?version}; N=fr6809-llvm-$V-linux-x86_64; P=llvm-project; B=$P/build-release; D=dist/$N
[ -f $B/build.ninja ] || cmake -G Ninja -S $P/llvm -B $B -DCMAKE_BUILD_TYPE=Release -DLLVM_ENABLE_PROJECTS=clang \
  -DLLVM_TARGETS_TO_BUILD= -DLLVM_EXPERIMENTAL_TARGETS_TO_BUILD=FR6809 -DLLVM_DEFAULT_TARGET_TRIPLE=fr6809 -DLLVM_PARALLEL_LINK_JOBS=4 \
  -DLLVM_INCLUDE_TESTS=OFF -DLLVM_INCLUDE_BENCHMARKS=OFF -DLLVM_INCLUDE_EXAMPLES=OFF $(command -v ld.lld > /dev/null && echo -DLLVM_USE_LINKER=lld) \
  -DLLVM_ENABLE_LIBXML2=OFF -DLLVM_ENABLE_ZLIB=OFF -DLLVM_ENABLE_ZSTD=OFF -DLLVM_ENABLE_LIBEDIT=OFF -DLLVM_STATIC_LINK_CXX_STDLIB=ON -DCMAKE_EXE_LINKER_FLAGS=-static-libgcc \
  -DLLVM_VERSION_SUFFIX= -DLLVM_APPEND_VC_REV=OFF -DCLANG_VENDOR="FR6809 $V"
ninja -C $B clang clang-resource-headers
rm -rf "$D"; mkdir -p "$D/bin" "$D/lib/clang" "$D/builtins"
cp -L $B/bin/clang "$D/bin/clang"; strip "$D/bin/clang"; cp -r $B/lib/clang/* "$D/lib/clang/"
cp $P/compiler-rt/lib/builtins/*.{c,h,inc} "$D/builtins/"; cp $P/compiler-rt/LICENSE.TXT "$D/builtins/"
rm -rf lib/build; ./cc.sh
sed -i "/^[[:space:]]*\.\(file\|ident\)[[:space:]]/d" lib/build/*.s        # 組んだ場所のフォルダ名を残さない
cp -r README.md LICENSE LICENSE-0BSD cc.sh get_lwtools.sh examples runtime lib "$D/"; find "$D" -name __pycache__ -prune -exec rm -rf {} +
echo "$V, LLVM $(cat $P/.fr6809-base), $(git rev-parse --short HEAD 2> /dev/null)" > "$D/VERSION"
tar -C dist --sort=name --owner=0 --group=0 --numeric-owner -I 'xz -T0 -9' -cf "dist/$N.tar.xz" "$N"
(cd dist; sha256sum "$N.tar.xz" > "$N.tar.xz.sha256"; ls -l "$N.tar.xz")
