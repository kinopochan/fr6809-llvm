#!/bin/bash
# build.sh -- fetch LLVM (the exact upstream commit), add FR6809, and build clang; also fetches the assembler (get_lwtools.sh)
#   LLVM の本家から決まった版を取ってきて、src/ を重ね、llvm.patch を当てて組む。もう一度走らせると、変わった所だけ組み直す
set -e
cd "$(dirname "$0")"; BASE=3b63f045b9a994e275d8fd186f2de96939c38378
command -v lwasm lwlink > /dev/null || [ -x lwtools/bin/lwasm ] || ./get_lwtools.sh
if [ ! -f llvm-project/.fr6809-base ]; then
  mkdir -p llvm-project; git -C llvm-project init -q
  git -C llvm-project fetch --depth 1 https://github.com/llvm/llvm-project.git $BASE
  git -C llvm-project checkout -q --detach FETCH_HEAD; echo $BASE > llvm-project/.fr6809-base
fi
if ! cmp -s llvm.patch llvm-project/.fr6809-patch; then                # 前に当てた分を戻してから、今の分を当てる
  [ -f llvm-project/.fr6809-patch ] && git -C llvm-project apply -R .fr6809-patch
  git -C llvm-project apply ../llvm.patch; cp llvm.patch llvm-project/.fr6809-patch
fi
(cd src && find . -type f) | while read -r f; do cmp -s "src/$f" "llvm-project/$f" || { mkdir -p "llvm-project/$(dirname "$f")"; cp "src/$f" "llvm-project/$f"; }; done
[ -f llvm-project/build/build.ninja ] || cmake -G Ninja -S llvm-project/llvm -B llvm-project/build -DCMAKE_BUILD_TYPE=Release -DLLVM_ENABLE_PROJECTS=clang \
  -DLLVM_TARGETS_TO_BUILD= -DLLVM_EXPERIMENTAL_TARGETS_TO_BUILD=FR6809 -DLLVM_DEFAULT_TARGET_TRIPLE=fr6809 -DLLVM_PARALLEL_LINK_JOBS=4 \
  -DLLVM_INCLUDE_TESTS=OFF -DLLVM_INCLUDE_BENCHMARKS=OFF -DLLVM_INCLUDE_EXAMPLES=OFF $(command -v ld.lld > /dev/null && echo -DLLVM_USE_LINKER=lld) "$@"
[ -n "$CONFIGURE_ONLY" ] && exit
ninja -C llvm-project/build clang llc
rm -rf lib/build; ./cc.sh
echo "OK: ./cc.sh hello examples/hello.c"
