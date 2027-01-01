# fr6809-llvm

A C compiler for the 6809 that does not know about 64KB: an LLVM backend for [FR6809](https://github.com/kinopochan/fr6809),
with 32-bit pointers, big arrays, big programs, and up to 256MB of memory.

6809 なのに 64KB の壁がない C コンパイラです。LLVM のバックエンドで、自作 CPU [FR6809](https://github.com/kinopochan/fr6809) 用です。([日本語の説明](#日本語))

    static unsigned char sieve[200000];      /* an array of 200KB, on a 6809 */

This repository holds only what we added. `build.sh` fetches the exact upstream LLVM commit and puts it together.

| | |
|---|---|
| `src/` | New files, laid out as in the LLVM tree. The backend is `src/llvm/lib/Target/FR6809/` |
| `llvm.patch` | Changes to existing LLVM files |
| `runtime/` | The linker driver `farlink.py`, startup code, and arithmetic in 6809 assembly |
| `lib/` | A small C library. `io.c` is the only file that knows the machine |
| `test/` | Random test programs, checked against the answers of your PC |
| `cc.sh` | Compiles and links one program |
| `release.sh` | Makes the archive for Releases |

Base: LLVM 23 development, commit `3b63f045b9a994e275d8fd186f2de96939c38378` (2026-06-12).

## Get the built compiler

For x86-64 Linux with glibc 2.38 or later (Ubuntu 24.04 and WSL2 with it are fine), take the archive from
[Releases](https://github.com/kinopochan/fr6809-llvm/releases). It needs Python 3, and curl, make and a C compiler for `get_lwtools.sh`,
which fetches and builds the assembler. Nothing is installed; delete the directory to remove it.

    tar xf fr6809-llvm-*-linux-x86_64.tar.xz
    cd fr6809-llvm-*-linux-x86_64
    ./get_lwtools.sh
    ./cc.sh hello examples/hello.c

`hello.bin` runs on the emulator of [fr6809](https://github.com/kinopochan/fr6809): `emu/build.sh`, then `emu/emu hello.bin`.

## Build and try

You need git, CMake, Ninja, Python 3, curl, make and a C++ compiler. Tested on x86-64 Linux.
The build takes about 4GB of disk space, and about 20 minutes on our 44-thread machine.

The assembler and linker are [LWTOOLS](http://www.lwtools.ca/) by William Astle. If `lwasm` and `lwlink` are not in
your PATH, `build.sh` fetches and builds them, inside this directory.

    git clone https://github.com/kinopochan/fr6809
    git clone https://github.com/kinopochan/fr6809-llvm
    cd fr6809-llvm
    ./build.sh
    ./cc.sh hello examples/hello.c
    ../fr6809/emu/build.sh
    ../fr6809/emu/emu hello.bin

`hello.bin` also runs on the RTL. In `../fr6809`, `sim/run.sh prog ../fr6809-llvm/hello.bin` does that.

## How it works

- **The registers are in memory.** The compiler sees 32 registers of 16 bits, which live in the direct page. A, B, X and the
  others are used only inside the instruction patterns
- **A pointer is a physical address.** To follow one, the program hands it to the page table (`rtl/mmr.sv` of FR6809), which
  maps the page and answers with the address to use
- **Every function is far.** `farlink.py` gives each function its own 4KB pages, and a call maps them in. The source needs no
  `near`, `far` or bank numbers. A function too big for the window (24KB in `cc.sh`)
  is cut up automatically
- The price is speed. A program that fits in 64KB will be faster in assembly, or with a compiler made for 64KB

It needs the page table: a plain 6809 cannot run the output.

## `_Float16` and vectors

Our own computer has a unit for half precision (`_Float16`, and four of them at a time), and the backend can use it.
The small machine of `fr6809` has none, so `cc.sh` passes `+softfp16`: the same C works, computed in software, with the
same answers. If you have such a unit, leave out the option (`-Xclang -target-feature -Xclang +softfp16`) and supply the
`__fp16_*` functions. With `-simd16` instead, only the vectors are taken apart.

`float` and `double` are always computed in software.

## Limits

- C only. C++ has not been tried, and there is no debugger support
- `int` is 32 bits in `cc.sh` (16 without `+int32`; the library is written for 32)
- The C library is small: no files, no `setjmp`, and only a few math functions (`floor`, `sqrt`)
- The output goes through text assembly. clang cannot make object files by itself

## Tests

`test/run.sh` compiles random programs at five optimization levels and runs them on the emulator.

In our own setup, with a larger C library, the GCC torture tests that can be built also pass, apart from a short list.
Lua passes its own test suite, and Doom and OpenTyrian run on the real machine or its emulator.

## License

- `src/` and `llvm.patch`: Apache License 2.0 with LLVM Exceptions, the same as LLVM ([LICENSE](LICENSE)). The backend was
  started from LLVM's MSP430 backend
- everything else (`runtime/`, `lib/`, `test/`, `examples/`, the scripts): [0BSD](LICENSE-0BSD)

LWTOOLS (GPL) is not included; it is fetched from its own site.

---

## 日本語

「どれみ」という自作コンピュータのために作った C コンパイラです。6809 は 64KB までしか見えない CPU ですが、このコンパイラで書くと、
200KB の配列も、何百 KB のプログラムも、ふつうの C のまま動きます。`far` や、バンクの番号を書く必要はありません。

- コンパイラから見えるレジスタは、ダイレクトページに置いた 16bit が 32 本です。A や X は、裏方として働きます
- ポインタは 32bit の物理番地です。たどるときに、ページ表 (FR6809 の `rtl/mmr.sv`) に渡して、窓に出してもらいます
- 関数は 1 つずつ別のページに置き、呼ぶときに窓へ出します
- そのぶん遅くなります。64KB に収まる物なら、アセンブラや、64KB 用のコンパイラのほうが速いです

`_Float16` (半精度の小数) とそのベクトルは、どれみでは専用の回路で計算します。`fr6809` の小さな機械には回路が無いので、`cc.sh` は
ソフトで計算する設定 (`+softfp16`) にしてあります。遅いだけで、答えは同じです。

組み済みのコンパイラが [Releases](https://github.com/kinopochan/fr6809-llvm/releases) にあります (Ubuntu 24.04 くらい新しい Linux 用。WSL2 でも使えます)。
広げて `./get_lwtools.sh` でアセンブラを取ってくれば、すぐ使えます。

自分で組むときは、`build.sh` が LLVM の本家から決まった版を取ってきて、重ねて組みます。

ライセンスは、LLVM に足した分が LLVM と同じ (Apache 2.0 + LLVM 例外)、ほかは 0BSD です。

きのぽと Claude (Anthropic の AI) が一緒に作りました。
Made by kinopochan together with Claude, an AI by Anthropic.
