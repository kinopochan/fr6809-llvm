#!/usr/bin/env python3
# farlink.py -- all-far link driver for the FR6809 backend.
#
# The FR6809 VM has no near/far distinction in source or IR: every user function
# is far (the uniform-code-residency axiom). The compiler knows nothing about the
# real registers or the 64 KB window -- it emits a plain `jsr <fn>` for every
# call. This driver makes that work by:
#
#   1. compile each source with -ffunction-sections, so every function lands in
#      its own section .text.<name>. Split the assembly into per-function far
#      blobs + a data part (.data/.bss/.rodata). No user code or data is
#      resident -- data gets its own physical blocks, accessed via __phys.
#   2. assign each far function a physical block, sequentially from $20.
#   3. emit a resident *thunk* per function:  f: ldx #__farblk_f ; jmp __farcall_<npages>   (6 bytes)
#      A plain `jsr f` (from crt0, a resident helper, or another far blob)
#      resolves to this thunk, which pages f's block into the code window and
#      tail-calls the trampoline (so f's `rts` returns straight to the caller).
#   4. pass 1: link the resident image (farcrt0 + thunks + runtime clusters +
#      an empty staging-table stub placed last) to pin resident addresses --
#      thunks, helpers -- which standalone far blobs need. No user data here.
#   5. pass 2: link each far function standalone at the code window ($9000).
#      External `jsr g` references resolve to g's thunk address (so far->far and
#      far->resident-helper both work by name); the blob's own name is excluded
#      from the address stub so self-recursion stays a direct in-window call.
#   6. generate the staging table + embed the blobs: farcrt0 walks the table at
#      startup and copies each blob into its block before calling cmain.
#   7. pass 3: re-link the resident image with the real staging table (still
#      last, so the pass-1 resident addresses are unchanged).
#
# A far blob reaches global data by physical address: symbol-address
# materialisation (SETptr -> __phys_<sym>) is resolved from the data blob's link
# map (data_start_block<<12 + offset). String literals and constant pointer
# tables are emitted by clang as `.L` objects in .rodata and *exported* by
# llc2lwasm (TU-prefixed); they land in the data blob and get __phys addresses
# like every other global.
#
# Multi-block far functions (#4): a far function larger than one 4 KB block is
# given a *contiguous run* of blocks (B..B+N-1, N = ceil(size/4096)). The runtime
# trampoline already pages MAXPG (=10) consecutive blocks X..X+9 into the code
# window, so a blob linked contiguously at the window base ($3000) spanning up to
# 40 KB runs unchanged. The driver sizes each blob first (sizes are independent of
# the final block values -- instruction widths are fixed at assemble time), then
# allocates contiguous blocks, then emits the staging table as one {block,src,end}
# triple per 4 KB chunk so farcrt0 (which copies one 4 KB window page at a time)
# stages a multi-block blob without modification.
#
# Limitation: a single far function must still fit the code window (MAXPG = 10
# blocks = 40 KB). A function larger than that needs a wider window (fewer logical
# pages for resident code), handled separately.
#
# usage:  farlink.py -o OUT.SYS [--rtdir DIR] [tool overrides] src...

import argparse
import glob, hashlib, json, threading
import concurrent.futures
import math
import os
import re
import subprocess
import sys

FIRST_BLOCK = 0x20            # first physical block handed to a far function
BLOCK_BYTES = 0x1000          # 4 KB physical block (= one code-window page)
MAXPG = 10                    # code-window size in pages = max blocks per far fn
# 2026-07-12: grew from 4 to 10 (pages 3-12, $3000-$CFFF) -- see rt_farcall.s's
# matching comment. Pages 1-2 are now the resident region (crt0 + per-far-fn
# thunks + mul/div/fp16 lib, measured at ~1.2 KB, comfortable headroom there).
RT_CLUSTERS = ["derefk", "farcall", "mulhi", "mulsi", "mulhisi", "divhi", "divsi", "fp16k", "fpconv"]
# Default runtime = doremi-kintex (2026-11-23). --rtmap old:new,... swaps a cluster for a machine variant
# (doremi_v2: --rtmap derefk:deref,fp16k:fp16) and --rtadd adds clusters (e.g. smp).


def run(cmd):
    subprocess.run(cmd, check=True)


def pmap(fn, items):
    """[fn(x) for x in items], several at a time: the work is in child processes (lwasm, lwlink, clang) that
    only touch files named after their own item. DOOM has ~900 functions (2026-12-19)."""
    with concurrent.futures.ThreadPoolExecutor(min(16, os.cpu_count() or 1)) as ex:
        return list(ex.map(fn, items))


LOCAL_DEF_RE = re.compile(r"^([A-Za-z_][A-Za-z0-9_.$]*):|^\s*\.comm\s+([A-Za-z_][A-Za-z0-9_.$]*)", re.M)
GLOBL_RE = re.compile(r"^\s*\.globl\s+([A-Za-z_][A-Za-z0-9_.$]*)", re.M)
LOCAL_RE = re.compile(r"^\s*\.local\s+([A-Za-z_][A-Za-z0-9_.$]*)", re.M)
STR_LINE_RE = re.compile(r"^\s*\.(asciz|ascii|string)\b")


JUMP_RE = re.compile(r"^\s+(?:jsr|jmp|l?b[a-z]{2})\s+[A-Za-z_][A-Za-z0-9_.$]*\s*(?:;|$)")      # not `jmp [d,x]`


def sub_symbols(names, repl, ln):
    """Replace symbols in one line of compiler output. In an instruction a bare name is a register (a variable
    may be called `x` or `b`): there a variable appears as __phys_<sym> only, a function also after jsr / jmp."""
    if STR_LINE_RE.match(ln):
        return ln
    bare = not re.match(r"\s+[a-z]", ln) or JUMP_RE.match(ln)
    return names.sub(lambda m: (m.group(1) or "") + repl(m.group(2)) if bare or m.group(1) else m.group(0), ln)


def symbols_re(names):
    # whole names: not the b of `vfprintf.b` (a static in a function), but the one of `.section .text.b`
    return re.compile(r"(?:(?<![A-Za-z0-9_$.])|(?<=\.text\.)|(?<=\.rodata\.))(__phys_)?(" + "|".join(map(re.escape, names)) +
                      r")(?![A-Za-z0-9_$.])")


def rename_clashing_statics(units):
    """units = [(base, lines)]. Symbols live in one namespace here, so a `static` whose name another source
    also defines would silently share its address (DOOM: `plr` in am_map.c and hu_stuff.c). Give such a
    static the name <sym>__<base> throughout its own source. Names that do not clash are left alone."""
    owners, local = {}, []
    for base, lines in units:
        text = "".join(lines)
        globl = set(GLOBL_RE.findall(text))
        lcomm = set(LOCAL_RE.findall(text))
        defs = {a or b for a, b in LOCAL_DEF_RE.findall(text)}
        # a .comm without .local is a common (= global) symbol
        comm = set(re.findall(r"^\s*\.comm\s+([A-Za-z_][A-Za-z0-9_.$]*)", text, re.M)) - lcomm
        for d in defs:
            owners.setdefault(d, set()).add(base)
        local.append(defs - globl - comm)
    for (base, lines), loc in zip(units, local):
        clash = sorted(s for s in loc if len(owners[s]) > 1)
        if not clash:
            continue
        tag = re.sub(r"[^A-Za-z0-9_]", "_", base)
        pat = symbols_re(clash)
        for i, ln in enumerate(lines):
            lines[i] = sub_symbols(pat, lambda s: s + "__" + tag, ln)


def live_functions(fars, residents, roots):
    """--gc: far functions reachable from roots. All data is kept, so every function it points at is too."""
    names = {fn for fn, _, _ in fars}
    def refs(lines):
        out = set()
        for ln in lines:
            if STR_LINE_RE.match(ln) or re.match(r"\s*\.(addrsig|type|size|globl|weak|hidden|local)", ln):
                continue                       # (.addrsig_sym is not a use)
            for tok in SYM_RE.findall(ln.split(";", 1)[0]):
                out.add(tok[len("__phys_"):] if tok.startswith("__phys_") else tok)
        return out & names
    graph = {fn: refs(lines) for fn, lines, _ in fars}
    todo = list(roots)
    for _, lines in residents:
        todo += refs(lines)
    live = set()
    while todo:
        fn = todo.pop()
        if fn in live or fn not in graph:
            continue
        live.add(fn)
        todo += graph[fn]
    return live


# -ffunction-sections puts function <name> in `.section .text.<name>`, and its
# jump tables in `.section .rodata.<name>`. Resident data rides .data/.bss and
# plain .rodata (string literals, constant pools -- no -fdata-sections).
# A cold / hot / static-constructor function goes to `.text.unlikely.<name>` etc. (main of a program that
# always ends in exit() is enough; 2026-12-20, gcc.c-torture).
FN_SECT_RE = re.compile(r"^\s*\.section\s+\.text\.(?:(?:unlikely|hot|startup|exit|unknown)\.)?([A-Za-z0-9_.$]+)")
RODATA_FN_SECT_RE = re.compile(r"^\s*\.section\s+\.rodata\.([A-Za-z0-9_.$]+)")
# Mergeable constants (`.rodata.str1.1,"aMS"`, `.rodata.cst4,"aM"`) are shared data, never a function's
# own rodata. A string reached only through a data table has no __phys_ reference, and used to be taken
# for the rodata of a far function called "str1.1" (2026-12-19).
MERGE_SECT_RE = re.compile(r'^\s*\.section\s+\.rodata\.\S*,\s*"[a-zA-Z]*M')
# Symbols that 4-byte data points at (`.long .L.str.7`, `.long items+18`): their own chunk is data too.
LONG_REF_RE = re.compile(r"^\s*\.(?:long|4byte)\s+([^;\n]*)", re.M)
SYM_RE = re.compile(r"[A-Za-z_.$][A-Za-z0-9_.$]*")
DATA_SECT_RE = re.compile(r"^\s*\.(data|bss|rodata)\b")
OTHER_SECT_RE = re.compile(r"^\s*\.section\b")
PLAIN_TEXT_RE = re.compile(r"^\s*\.text\b")
# `.comm <sym>,<size>,<align>` (an uninitialised global/static) needs no
# preceding `.section .bss` -- clang emits it bare, often right after the last
# function in the file. Without this, split_asm() below leaves `cur` pointing
# at whatever far-function bucket was still open when it's seen, silently
# filing the symbol into that function's own far blob instead of resident
# data -- it then can't be found when a *different* function references its
# address (2026-07-11, found building doremi_os's kernel as all-far: a
# `static unsigned short cursor` declared after several functions landed in
# the last-opened far function's bucket, breaking every other function's
# `&cursor`).
COMM_RE = re.compile(r"^\s*\.comm\b")


LABEL_DEF_RE = re.compile(r"^([A-Za-z_.$][A-Za-z0-9_.$]*):")


ALIAS_RE = re.compile(r"^\s*(?:\.set\s+)?([A-Za-z_][A-Za-z0-9_.$]*)\s*[=,]\s*([A-Za-z_][A-Za-z0-9_.$]*)\s*(?:;.*)?$")


def resolve_aliases(units):
    """__attribute__((alias("a"))) comes out as `b = a`. Write a for b in every source, so that nothing further
    down needs to know about a second name (2026-12-20, gcc.c-torture alias-2)."""
    alias = {}
    for _, lines in units:
        for i, ln in enumerate(lines):
            if "=" in ln or ".set" in ln:
                m = ALIAS_RE.match(ln)
                if m and not STR_LINE_RE.match(ln):
                    alias[m.group(1)] = m.group(2).removeprefix("__phys_")
                    lines[i] = "\n"
    if not alias:
        return
    def target(s):
        for _ in range(len(alias)):
            s = alias.get(s, s)
        return s
    pat = symbols_re(alias)
    for _, lines in units:
        for i, ln in enumerate(lines):
            if STR_LINE_RE.match(ln):
                continue
            g = GLOBL_RE.match(ln) or re.match(r"^\s*\.(?:weak|type|size|hidden)\s+([A-Za-z_][A-Za-z0-9_.$]*)", ln)
            if g and g.group(1) in alias:
                lines[i] = "\n"
            else:
                lines[i] = sub_symbols(pat, target, ln)


WEAK_RE = re.compile(r"^\s*\.weak\s+([A-Za-z_][A-Za-z0-9_.$]*)", re.M)
ALIAS_DEF_RE = re.compile(r"^([A-Za-z_][A-Za-z0-9_.$]*)\s*=\s", re.M)


def unit_syms(lines):
    """(strong, weak, wanted) symbols of one source"""
    text = re.sub(r"(?m)^\s*\.(?:asciz|ascii|string)\b.*$|;.*$", "", "".join(lines))
    weak = set(WEAK_RE.findall(text))
    defs = {a or b for a, b in LOCAL_DEF_RE.findall(text)} | set(ALIAS_DEF_RE.findall(text))
    comm = set(re.findall(r"^\s*\.comm\s+([A-Za-z_][A-Za-z0-9_.$]*)", text, re.M)) - set(LOCAL_RE.findall(text))
    toks = {x[7:] if x.startswith("__phys_") else x for x in SYM_RE.findall(text)}
    return (set(GLOBL_RE.findall(text)) & defs | comm) - weak, weak & defs, toks - defs


def pick_library(units, lib, have):
    """--lib: like an archive, take only the sources that define something still undefined. have = defined by the
    runtime clusters."""
    syms = pmap(lambda u: unit_syms(u[1]), lib)
    owner = {}
    for k in (1, 0):                       # a strong definition before a weak one, then the first in the list
        for i in reversed(range(len(lib))):
            for x in syms[i][k]:
                owner[x] = i
    done = set(have)
    todo = []
    for _, lines in units:
        st, wk, want = unit_syms(lines)
        done |= st | wk
        todo += want
    got = set()
    while todo:
        x = todo.pop()
        if x in done or x not in owner or owner[x] in got:
            continue
        got.add(owner[x])
        st, wk, want = syms[owner[x]]
        done |= st | wk
        todo += want
    return [lib[i] for i in sorted(got)]


def drop_weak(units, have):
    """A weak definition gives way to a strong one (or to the first weak one) in another source: it gets a name
    nobody uses (--gc then drops it)."""
    syms = [unit_syms(lines) if any(".weak" in ln for ln in lines) else None for _, lines in units]
    if not any(syms):
        return
    strong = set(have)
    for (_, lines), s in zip(units, syms):
        strong |= (s or unit_syms(lines))[0]
    for (base, lines), s in zip(units, syms):
        if not s:
            continue
        gone = s[1] & strong
        strong |= s[1]
        if not gone:
            continue
        pat = re.compile(r"(^|\.(?:weak|type|size)\s+|\.L?text\.)(%s)(?![A-Za-z0-9_$.])" % "|".join(map(re.escape, gone)))
        for i, ln in enumerate(lines):
            if not STR_LINE_RE.match(ln):
                lines[i] = pat.sub(lambda m: m.group(1) + m.group(2) + "__weak_" + re.sub(r"\W", "_", base), ln)


def split_asm(s_lines):
    """Partition a GNU-as listing into (resident_lines, {fn_name: lines}).

    Each `.section .text.<name>` opens a far function; its directive is rewritten
    to `.text` so the far link script (`.text load $9000`) bases the blob at the
    code-window. A `.section .rodata.<name>` (function-local -ffunction-sections
    data) is EITHER:
      - a switch jump table: holds window-logical block addresses (`.LBB...`),
        reached with a plain `ldx #.LJTI...` (not __phys) -- must ride *in its
        function's blob* (same link, same mapped block), or
      - a plain function-local `static const` array whose address escapes (e.g.
        passed as a pointer to another function) -- the compiler reaches it via
        `__phys_<sym>` (SETptrPhys, physical addressing) exactly like any other
        resident global, so it must be RESIDENT, not bundled into one function's
        far blob (2026-07-11, found building doremi_os's kernel as all-far:
        diskio.c's `static const unsigned char cmd0[6]` inside disk_initialize()
        is passed to sd_send_cmd() as a pointer -- clang put it in
        `.rodata.disk_initialize` next to that function's real jump-table-style
        locals, and the old code bundled BOTH kinds identically, breaking the
        __phys_ reference since it never reached the resident data blob).
    Distinguish them by scanning the whole file up front for `__phys_<label>`
    references: a `.rodata.<fn>` chunk whose own label(s) appear in that set is
    resident data; otherwise it rides with its function (the jump-table case).
    Everything else (.data/.bss/plain .rodata + top matter) is resident."""
    text = "".join(s_lines)
    phys_refs = set(PHYS_REF_RE.findall(text))
    for operand in LONG_REF_RE.findall(text):
        phys_refs.update(SYM_RE.findall(operand))

    # Pass 1: chop into chunks tagged ('resident' | fn_name, is_rodata, lines).
    chunks = []
    cur_tag = "resident"
    cur_is_rodata_fn = False
    cur = []

    def flush():
        if cur:
            chunks.append((cur_tag, cur_is_rodata_fn, cur[:]))

    for ln in s_lines:
        mf = FN_SECT_RE.match(ln)
        if mf:
            flush()
            cur_tag, cur_is_rodata_fn, cur = mf.group(1), False, ["\t.text\n"]
            continue
        if MERGE_SECT_RE.match(ln):
            flush()
            cur_tag, cur_is_rodata_fn, cur = "resident", False, [ln]
            continue
        mr = RODATA_FN_SECT_RE.match(ln)
        if mr:
            flush()
            cur_tag, cur_is_rodata_fn, cur = mr.group(1), True, []
            continue
        if DATA_SECT_RE.match(ln) or OTHER_SECT_RE.match(ln) \
                or PLAIN_TEXT_RE.match(ln) or COMM_RE.match(ln):
            flush()
            cur_tag, cur_is_rodata_fn, cur = "resident", False, []
        cur.append(ln)
    flush()

    # Pass 2: route each chunk. A fn-rodata chunk defining a __phys_-referenced
    # label is resident data, not a jump table riding with its function.
    resident = []
    fars = {}
    for tag, is_rodata_fn, lines in chunks:
        if tag == "resident":
            resident.extend(lines)
            continue
        if is_rodata_fn:
            labels = {m.group(1) for ln in lines
                      for m in [LABEL_DEF_RE.match(ln)] if m}
            if labels & phys_refs:
                resident.append("\t.rodata\n")
                resident.extend(lines)
                continue
            fars.setdefault(tag, []).append("\t.text\n")
            fars[tag].extend(lines)
            continue
        # fn-text chunk (the function's own code)
        fars.setdefault(tag, []).extend(lines)
    return resident, fars


def has_content(lines):
    """A resident bucket worth assembling defines at least one symbol -- a global
    (`.globl`) or a local label (e.g. a `.L` string / jump table in .rodata, which
    a far blob reaches by physical address and which is exported by llc2lwasm),
    or a `.comm` (an uninitialised static/global -- has no label of its own yet at
    this pre-conversion stage; llc2lwasm.py synthesizes one later). Missing this
    case drops a TU's *entire* resident bucket when it consists only of `.comm`
    declarations (2026-07-11, found building doremi_os's kernel as all-far: a
    file whose only resident data was `static` .comm variables (`cursor`,
    `vram_buf`) was silently skipped, so nothing could resolve their __phys_)."""
    return any(re.match(r"\s*\.globl\b", ln) or re.match(r"^\S+:", ln)
               or COMM_RE.match(ln)
               for ln in lines)


def read_map_syms(map_path, member):
    """{symbol: addr} for symbols defined in the given .o member of a link map."""
    addr = {}
    sym_re = re.compile(
        r"^Symbol:\s+(\S+)\s+\(" + re.escape(member) + r"\)\s+=\s+([0-9A-Fa-f]+)\s*$")
    with open(map_path) as f:
        for line in f:
            m = sym_re.match(line)
            if m:
                addr[m.group(1)] = int(m.group(2), 16)
    return addr


def read_all_map_syms(map_path):
    """{symbol: addr} for every symbol in a link map, regardless of member."""
    addr = {}
    sym_re = re.compile(r"^Symbol:\s+(\S+)\s+\(\S+\)\s+=\s+([0-9A-Fa-f]+)\s*$")
    with open(map_path) as f:
        for line in f:
            m = sym_re.match(line)
            if m:
                addr[m.group(1)] = int(m.group(2), 16)
    return addr


# A far blob references resident data/strings by their physical address through
# the backend's `__phys_<sym>` absolute constant (SETptrPhys). lwasm slices it
# with `/` and `&` at assemble time, so the value must be a defined equ in the
# blob's own assembly -- collect the references and prepend the equs.
PHYS_REF_RE = re.compile(r"__phys_([A-Za-z0-9_.$]+)")

IMPORT_RE = re.compile(r"^\s*import\s+(\S+)", re.M)
# The label of a `&&label` (GNU C). Its value is an address in the code window, which the standalone sizing link
# already gives; a table of them in static data, or another function, takes it from there (2026-12-20).
BLOCKADDR_RE = re.compile(r"^(\w*Ltmp\d+|\w+__seg):", re.M)      # (__seg: jumped to from another part, split_far)


def eval_expr(expr, lookup):
    """`sym`, `sym+18`, `a-b+4`, `12` -> int. lookup(sym) gives a symbol's value."""
    val, pos = 0, 0
    for m in re.finditer(r"\s*([+-]?)\s*(\$[0-9A-Fa-f]+|0[xX][0-9A-Fa-f]+|\d+|[A-Za-z_][A-Za-z0-9_]*)\s*", expr):
        if m.start() != pos or (pos and not m.group(1)):
            break
        tok = m.group(2)
        v = int(tok[1:], 16) if tok[0] == "$" else int(tok, 0) if tok[0].isdigit() else lookup(tok)
        val += -v if m.group(1) == "-" else v
        pos = m.end()
    if pos != len(expr) or not pos:
        sys.exit("farlink: cannot evaluate data expression '%s'" % expr)
    return val


def assemble_data_raw(asm_paths, lookup=lambda sym: 0):
    """Assemble data-only .asm files to raw binary + symbol map, bypassing
    lwasm/lwlink.  Data sections contain immediate values (fqb/fdb/fcb/zmb/
    align), labels, and pointers (`fqb sym+off`, from llc2lwasm --phys-data),
    whose symbols lookup() resolves.  Sizes do not depend on the values, so the
    first call (offsets only) uses the default and the last one, with the layout
    final, the real physical addresses.  Returns (bytes, {sym: offset}).

    This avoids lwlink's object-size limits that break with large constant
    arrays (e.g. 49 KB teapot edge data)."""
    syms = {}
    buf = bytearray()

    for path in asm_paths:
        with open(path) as f:
            for line in f:
                s = line.split(";", 1)[0].strip()
                if not s:
                    continue
                if s.startswith("section ") or s.startswith("export ") \
                        or s.startswith("import "):
                    continue
                m = re.match(r"([A-Za-z_][A-Za-z0-9_]*):", s)
                if m:
                    syms[m.group(1)] = len(buf)
                    continue
                m = re.match(r"align\s+(\d+)", s)
                if m:
                    boundary = int(m.group(1))
                    if boundary > 1:
                        pad = (boundary - len(buf) % boundary) % boundary
                        buf.extend(b"\x00" * pad)
                    continue
                m = re.match(r"fqb\s+(.*)", s)
                if m:
                    for tok in m.group(1).split(","):
                        val = eval_expr(tok.strip(), lookup) & 0xFFFFFFFF
                        buf.extend(val.to_bytes(4, "big"))
                    continue
                m = re.match(r"fdb\s+(.*)", s)
                if m:
                    for tok in m.group(1).split(","):
                        val = int(tok, 0) & 0xFFFF
                        buf.extend(val.to_bytes(2, "big"))
                    continue
                m = re.match(r"fcb\s+(.*)", s)
                if m:
                    for tok in m.group(1).split(","):
                        buf.append(int(tok, 0) & 0xFF)
                    continue
                m = re.match(r"zmb\s+(\d+)", s)
                if m:
                    buf.extend(b"\x00" * int(m.group(1)))
                    continue
    return bytes(buf), syms


SEG_LABEL_RE = re.compile(r"^(\w*L(?:BB\d+_\d+|tmp\d+)):")
SEG_JT_RE = re.compile(r"^(\w*LJTI\d+_\d+):")
SEG_BRANCH_RE = re.compile(r"^(\s+)(jmp|l?b[a-z]{2})(\s+)([A-Za-z_]\w*)\s*(?:;.*)?$")
SEG_END_RE = re.compile(r"^\s+(?:lbra|bra|jmp|rts|puls\s+.*\bpc)\b")


def split_far(t, fn, asm):
    """A function larger than the code window: cut its assembly between basic blocks into parts of at most one
    window each, [(name, asm path)] with the function's own name for the first (2026-12-20, Lua's luaV_execute).

    Each part is then handled as a far function of its own. Nothing has to be passed between them: the compiler's
    registers are in the direct page and the locals on the stack, so a branch into another part only has to change
    the window. It goes to a stub at the end of its own part: `jsr __segjmp` + {first block, pages, address}
    (rt_farcall.s; keeps D, X, U and CC). Further:
      - the first part gets as many pages as any other: __farwin_core saves and restores that many;
      - a switch table is copied into every part that uses it, with stubs for the cases elsewhere;
      - `&&label` must have one value for all parts: an entry in a table of jumps at the same place in each;
      - a short run of code that many branches go to (the dispatch at the end of an interpreter's cases) is copied
        into every part that needs it (2026-12-21);
      - a call of itself must go through its thunk, as the window may hold another part when it returns."""
    cap = MAXPG * BLOCK_BYTES
    with open(asm) as f:
        body = f.read()
    # --- size of every line: addresses of a listing with dummy symbols (they wrap at 64 KB, the differences do not)
    syms = set(IMPORT_RE.findall(body)) | {"__phys_" + m for m in PHYS_REF_RE.findall(body)}
    lst = "split_%s" % fn
    with open(lst + ".asm", "w") as f:
        f.write("".join("%-25s equ  $1000\n" % s for s in sorted(syms)) + body)
    run([t.lwasm, "--obj", "--list=" + lst + ".lst", "-o", lst + ".o", lst + ".asm"])
    lines = body.splitlines()
    first = len(syms) + 1
    size = [0] * len(lines)
    last = None
    with open(lst + ".lst") as f:
        for ln in f:
            m = re.match(r"([0-9A-F]{4}) ([0-9A-F]+)\s.*?\):(\d{5})", ln)
            c = re.match(r"\s{5}([0-9A-F]+)\s*$", ln)              # a long fcb / fdb goes on in further lines
            if m:
                last = int(m.group(3)) - first
                size[last] = len(m.group(2)) // 2
            elif c and last is not None:
                size[last] += len(c.group(1)) // 2
    # --- head matter, blocks, tables
    blocks, tables, head, cur, where, skip = [], {}, [], None, "head", 0
    for i, ln in enumerate(lines):
        if IMPORT_RE.match(ln) or re.match(r"\s*(export|section|align)\b", ln) or (not ln.strip()):
            continue
        j = SEG_JT_RE.match(ln)
        if j:
            cur = tables.setdefault(j.group(1), [])
            where = "table"
            continue
        if re.match(r"^%s:" % re.escape(fn), ln):
            cur, where = [], "code"
            blocks.append([[], cur, 0])
            continue
        m = SEG_LABEL_RE.match(ln)
        if m or (where == "table" and re.match(r"^\w+:", ln)):
            if where != "code" or cur:              # (two labels on one place stay together)
                cur, where = [], "code"
                blocks.append([[], cur, 0])
            if m:
                blocks[-1][0].append(m.group(1))
                continue
            continue
        if where == "head":
            head.append(ln)
            continue
        # A long run of code without a label may be cut between any two instructions (the stub keeps all registers),
        # except where `bne *+4` skips something.
        if where == "code" and blocks[-1][2] >= 256 and skip <= 0 and size[i]:
            cur = []
            blocks.append([["%s_LBB99999_%d" % (fn, len(blocks))], cur, 0])
        cur.append(ln)
        if where == "code":
            blocks[-1][2] += size[i]
            m = re.search(r"\s\*\+(\d+)", ln.split(";")[0])
            skip = int(m.group(1)) - size[i] if m else skip - size[i]
    table_size = {}
    for name, rows in tables.items():
        table_size[name] = sum(2 * len(r.split(None, 1)[1].split(";")[0].split(",")) for r in rows)
    taken = [l for b in blocks for l in b[0] if re.search(r"Ltmp\d+$", l)]
    hdr = 8 * len(taken)

    def targets(b):
        out = set()
        for ln in b[1]:
            m = SEG_BRANCH_RE.match(ln)
            if m:
                out.add(m.group(4))
            for n in re.findall(r"#(\w*LJTI\d+_\d+)", ln):
                out.add(n)
        return out
    refs = [targets(b) for b in blocks]
    # --- short common tails: label -> the blocks from there up to the one that does not fall through
    at = {l: i for i, b in enumerate(blocks) for l in b[0]}
    uses = {}
    for x in refs:
        for l in x:
            uses[l] = uses.get(l, 0) + 1
    tails = {}
    for l, n in uses.items():
        if n < 4 or l not in at:
            continue
        chain, total = [], 0
        for i in range(at[l], len(blocks)):
            chain.append(i)
            total += blocks[i][2]
            code = [x for x in blocks[i][1] if re.match(r"\s+[a-z]", x)]
            if total > 320 or (code and SEG_END_RE.match(code[-1])):
                break
        if total <= 320 and code and SEG_END_RE.match(code[-1]):
            tails[l] = chain
    # --- fill the parts in order
    parts, home = [], {}
    def size_of(idx):
        """bytes of a part made of these blocks, with everything it has to carry"""
        have = {l for i in idx for l in blocks[i][0]}
        want = set().union(*(refs[i] for i in idx))
        copies = set()
        while True:                                  # (a copied tail may branch to another)
            new = {l for l in want - have if l in tails} - copies
            if not new:
                break
            copies |= new
            for l in new:
                want = want.union(*(refs[i] for i in tails[l]))
        tabs = {n for n in want if n in tables}
        for n in tabs:
            want |= set(re.findall(r"[A-Za-z_]\w*", " ".join(r.split(None, 1)[1].split(";")[0] for r in tables[n])))
        out = {n for n in want - have - copies if SEG_LABEL_RE.match(n + ":")}
        return (sum(blocks[i][2] for i in idx) + sum(blocks[i][2] for l in copies for i in tails[l]) + sum(table_size[n] for n in tabs) + 8 * len(out) + hdr + 3 + 8 + 3 + 2 * len(tabs),
                tabs, out, copies)
    idx = []
    for i in range(len(blocks)):
        if idx and size_of(idx + [i])[0] > cap:
            parts.append(idx)
            idx = []
        idx.append(i)
        if size_of(idx)[0] > cap:
            sys.exit("farlink: %s has a single basic block larger than the code window" % fn)
    parts.append(idx)
    names = [fn] + ["%s__s%d" % (fn, n) for n in range(1, len(parts))]
    for n, idx in enumerate(parts):
        for i in idx:
            for l in blocks[i][0]:
                home[l] = n
    real = lambda l: l + "__seg"                     # where the block is, in its own part
    pages = [max(1, math.ceil(size_of(idx)[0] / BLOCK_BYTES)) for idx in parts]
    pages[0] = max(pages)

    def stub(label, l):
        n = home[l]
        return ["%s:" % label, "\tjsr __segjmp", "\tfdb (__phys_%s/4096)&65535" % names[n], "\tfcb %d" % pages[n],
                "\tfdb %s" % real(l)]
    out = []
    for n, idx in enumerate(parts):
        need, tabs, far, copies = size_of(idx)
        def loc(l):
            """a block's label as seen from this part"""
            if l not in home:
                return l
            return real(l) if home[l] == n else "%s__cp" % l if l in copies else "%s__to" % l
        def put(block, copy=False):
            for ln in block[1]:
                if copy and re.match(r"\w+:", ln):   # Lfunc_end: once is enough
                    continue
                m = SEG_BRANCH_RE.match(ln)
                if m:
                    l = m.group(4)
                    if l in home and home[l] != n and l not in copies:
                        used.add(l)
                    ln = m.group(1) + m.group(2) + m.group(3) + loc(l)
                elif re.match(r"\s+jsr\s+%s\s*(;|$)" % re.escape(fn), ln):
                    ln = "\tjsr %s__self" % fn
                o.append(ln)
        o = ["\tsection .text", "\texport %s" % names[n], "%s:" % names[n]]
        if n == 0 or taken:
            o.append("\tlbra %s__go" % names[n])
        for l in taken:
            o += stub(l, l) if home[l] != n else ["%s:" % l, "\tlbra %s" % real(l), "\tzmb 5"]
        o.append("%s__go:" % names[n])
        used = set()
        for i in idx:
            o += ["%s:" % real(l) for l in blocks[i][0]]
            put(blocks[i])
        # falls through into the next part
        if n + 1 < len(parts):
            code = [x for x in blocks[idx[-1]][1] if re.match(r"\s+[a-z]", x)]
            if not code or not SEG_END_RE.match(code[-1]):
                nxt = blocks[parts[n + 1][0]]
                if not nxt[0]:
                    sys.exit("farlink: cannot cut %s: no label" % fn)
                if nxt[0][0] not in copies:
                    used.add(nxt[0][0])
                o.append("\tlbra %s" % loc(nxt[0][0]))
        for l in sorted(copies):
            o.append("%s__cp:" % l)
            for i in tails[l]:
                put(blocks[i], True)
        for name in sorted(tabs):
            o.append("%s:" % name)
            for r in tables[name]:
                d, ops = r.split(None, 1)
                ls = [x.strip() for x in ops.split(";")[0].split(",")]
                used |= {l for l in ls if l in home and home[l] != n and l not in copies}
                o.append("\t%s %s" % (d, ",".join(loc(l) for l in ls)))
        for l in sorted(used):
            o += stub("%s__to" % l, l)
        if n == 0:                                   # as many pages as the largest part
            o.append("\tzmb %d" % max(0, (pages[0] - 1) * BLOCK_BYTES + 16 - sum(blocks[i][2] for i in idx)))
        text = "\n".join(o) + "\n"
        defined = set(re.findall(r"^(\w+):", text, re.M))
        wanted = set(IMPORT_RE.findall(body)) | {"__segjmp", fn, fn + "__self"} | {real(l) for l in used | set(taken)} \
            | {"__phys_" + x for x in names}
        toks = set(SYM_RE.findall(re.sub(r";.*", "", text)))
        path = "far_%s.asm" % names[n]
        with open(path, "w") as f:
            f.write("".join("\timport %s\n" % x for x in sorted((wanted & toks) - defined)) + text)
        out.append((names[n], path))
    print("split: %s into %d parts of up to %d pages, %d branches between them"
          % (fn, len(parts), pages[0], sum(len(size_of(i)[2]) for i in parts)))
    return out


def measure_blob_size(t, far_link, fn, asm):
    """Raw size (bytes) of a far function's blob, independent of block assignment, and its `&&label`s.

    lwasm fixes every instruction width at assemble time (externals take the
    worst-case extended form); lwlink only patches values into those fixed slots,
    never resizing. So the blob size is determined purely by the assembly text,
    not by the addresses that will be resolved later -- which lets us size each
    blob *before* assigning blocks, breaking the size<->block chicken-and-egg.

    We assemble a self-contained copy of the blob with every external (imports and
    __phys_<sym>) defined as a dummy >= $100 equ (so the chosen addressing mode
    matches the real flow, where these resolve to resident/window addresses, all
    >= $1000), then link it standalone to get the byte count."""
    with open(asm) as f:
        body = f.read()
    syms = set(IMPORT_RE.findall(body))
    syms |= {"__phys_" + m for m in PHYS_REF_RE.findall(body)}
    hdr = "".join("%-25s equ  $1000\n" % s for s in sorted(syms))
    labels = BLOCKADDR_RE.findall(body)
    src = hdr + "".join("\texport %s\n" % s for s in labels) + body
    # FARLINK_CACHE=<dir>: the size of a blob depends on this text alone; a test suite links the same libraries
    # into every program (2026-12-20).
    memo = os.environ.get("FARLINK_CACHE")
    if memo:
        memo = os.path.join(memo, hashlib.sha256((fn + "\n" + src).encode()).hexdigest())
        if os.path.exists(memo):
            with open(memo) as f:
                size, at = json.load(f)
            return size, at
    sz_asm = "size_%s.asm" % fn
    with open(sz_asm, "w") as f:
        f.write(src)
    sz_o = "size_%s.o" % fn
    run([t.lwasm, "--obj", "-o", sz_o, sz_asm])
    sz_bin = "size_%s.bin" % fn
    run([t.lwlink, "--format=raw", "--script=" + far_link, "-e", fn,
         *(["--map=size_%s.map" % fn] if labels else []), "-o", sz_bin, sz_o])
    at = read_all_map_syms("size_%s.map" % fn) if labels else {}
    res = os.path.getsize(sz_bin), {s: at[s] for s in labels}
    if memo:
        tmp = "%s.%d.%d" % (memo, os.getpid(), threading.get_ident())
        with open(tmp, "w") as f:
            json.dump(res, f)
        os.replace(tmp, memo)
    return res


def rt_src(rtdir, c):
    """Runtime cluster name -> source. A name with a '/' is a program's own resident assembly, rt_<x>.s."""
    if "/" not in c:
        return os.path.join(rtdir, "rt_%s.s" % c)
    if not re.match(r"rt_\w+\.s$", os.path.basename(c)):
        sys.exit("farlink: resident assembly must be called rt_<name>.s: " + c)
    return os.path.abspath(c)


class Tools:
    def __init__(self, args):
        self.clang = args.clang
        self.llc = args.llc
        self.lwasm = args.lwasm
        self.lwlink = args.lwlink
        self.conv = ["python3", os.path.join(args.rtdir, "llc2lwasm.py")]
        self.gen_rt = os.path.join(args.rtdir, "gen_rt_addrs.py")
        self.rtdir = args.rtdir
        self.triple = args.triple
        # -ffunction-sections is mandatory for the all-far split.
        self.cflags = args.cflags.split() + ["-ffunction-sections"]

    def compile_s(self, src, base):
        s = base + ".s"
        if src.endswith(".s"):              # already compiled (with -ffunction-sections)
            with open(src) as f:
                return f.readlines()
        if src.endswith(".c"):
            run([self.clang, "-target", self.triple, *self.cflags, "-S", src, "-o", s])
        elif src.endswith(".ll"):
            run([self.llc, "-mtriple=" + self.triple, src, "-o", s])
        else:
            sys.exit("farlink: unsupported source %s" % src)
        with open(s) as f:
            return f.readlines()

    def convert_lines(self, lines, base, export_sym=None, prefix=None, phys_data=False):
        """GNU-as lines -> lwasm syntax (llc2lwasm) -> .asm text (not assembled).

        export_sym forces a symbol to be exported even if it is local (a `static`
        far function has no `.globl`, but its blob is linked standalone with that
        name as the entry, so it must be visible). prefix makes `.L` locals
        TU-unique (so exported resident rodata from different sources cannot
        collide); pass the source basename, identically for its resident and far
        parts, so both halves reference the same prefixed names."""
        s = base + ".split.s"
        with open(s, "w") as f:
            f.writelines(lines)
        asm = base + ".asm"
        conv = [*self.conv]
        if prefix:
            conv.append("--prefix=" + prefix)
        if phys_data:
            conv.append("--phys-data")
        run([*conv, s, asm])
        if export_sym:
            with open(asm) as f:
                body = f.read()
            if not re.search(r"^\s*export\s+%s\b" % re.escape(export_sym),
                             body, re.M):
                with open(asm, "w") as f:
                    f.write("\texport %s\n" % export_sym + body)
        return asm

    def asm_lines_to_obj(self, lines, base, export_sym=None, prefix=None):
        """convert_lines + assemble to a relocatable object."""
        asm = self.convert_lines(lines, base, export_sym, prefix)
        o = base + ".o"
        run([self.lwasm, "--obj", "-o", o, asm])
        return o

    def asm_obj(self, src, o, defs=()):
        run([self.lwasm, "--obj", "--includedir=" + self.rtdir, *defs, "-o", o, src])
        return o

    def rt_objs(self):
        objs = []
        for c in RT_CLUSTERS:
            o = os.path.splitext(os.path.basename(rt_src(self.rtdir, c)))[0] + ".o"
            self.asm_obj(rt_src(self.rtdir, c), o,
                         ["--define=MAXPG=%d" % MAXPG] if c == "farcall" else [])
            objs.append(o)
        return objs


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("-o", "--output", required=True)
    ap.add_argument("--rtdir", default=os.path.dirname(os.path.abspath(__file__)))
    ap.add_argument("--clang", default="clang")
    ap.add_argument("--llc", default="llc")
    ap.add_argument("--lwasm", default="lwasm")
    ap.add_argument("--lwlink", default="lwlink")
    ap.add_argument("--triple", default="fr6809")
    ap.add_argument("--cflags", default="-O1 -ffreestanding")
    ap.add_argument("--rtmap", default="", help="old:new,... runtime cluster substitutions (old: = leave it out)")
    ap.add_argument("--rtadd", default="", help="extra runtime clusters, comma separated")
    ap.add_argument("--lib", default="", help="sources (or directories of .s) to take only as far as they are needed, "
                    "comma separated")
    ap.add_argument("--gc", action="store_true", help="drop far functions not reachable from cmain")
    ap.add_argument("--window-pages", type=int, default=0, metavar="N",
                    help="use only N pages of the code window (functions larger than that are cut up: split_far)")
    ap.add_argument("--stack-pages", type=int, default=0, metavar="N",
                    help="run cmain on an N*4 KB stack in ordinary RAM (the top N pages of the code window, "
                         "which shrinks to match) instead of the rest of page 0")
    # Per-CPU copies (2026-12-19, DOOM on 8 CPUs). The functions and data of the --cpu-private sources exist once
    # per CPU: CPU k runs its own copy of the code, linked against its own copy of the data. Every call goes
    # through a resident thunk, so all that differs in the resident 8 KB of CPU k is the block number in the
    # private functions' thunks; CPU k maps pages 1-2 to a patched copy of its own. Private functions, their
    # blocks and their thunks are contiguous and in the same order in each copy, so patching = adding a constant.
    # The program provides the start-up code (symbols: see write_farblk) and fills the data copies.
    ap.add_argument("--cpu-copies", type=int, default=0, metavar="N", help="N extra copies (CPU 1..N)")
    ap.add_argument("--cpu-private", default="", help="sources (base names) to copy per CPU, comma separated")
    ap.add_argument("-q", "--quiet", action="store_true", help="no per-function list")
    ap.add_argument("sources", nargs="+")
    args = ap.parse_args()
    global RT_CLUSTERS, MAXPG
    MAXPG -= args.stack_pages
    if args.window_pages:
        MAXPG = min(MAXPG, args.window_pages)
    if MAXPG < 1:
        sys.exit("farlink: --stack-pages leaves no code window")
    if args.rtmap:
        m = dict(kv.split(":", 1) for kv in args.rtmap.split(",") if kv)
        RT_CLUSTERS = [x for x in (m.get(c, c) for c in RT_CLUSTERS) if x]
    if args.rtadd:
        RT_CLUSTERS = RT_CLUSTERS + [c for c in args.rtadd.split(",") if c]
    t = Tools(args)

    doremi_link = os.path.join(args.rtdir, "doremi.link")
    far_link = os.path.join(args.rtdir, "far.link")

    # --- 1. compile + split each source into resident-data + per-fn far asm ----
    # Split everything first (no assembly yet): blocks must be assigned before the
    # resident image is built, because a static function-pointer table (vtable) in
    # resident data bakes in __phys_<fn> = block<<12. Far blobs are likewise
    # assembled later (pass 2), once pass 1 has pinned the resident addresses a
    # blob may reference by __phys.
    resident_buckets = []              # (base, resident_lines) -- data only
    far_buckets = []                   # (fn_name, far_lines, base)
    bases = [os.path.splitext(os.path.basename(src))[0] for src in args.sources]
    units = list(zip(bases, pmap(lambda sb: t.compile_s(*sb), zip(args.sources, bases))))
    if "mem" not in RT_CLUSTERS:           # the compiler calls memcpy for big copies: rt_mem.s, unless the program has its own
        sy = [unit_syms(u[1]) for u in units]
        if any("memcpy" in w for _, _, w in sy) and not any("memcpy" in s | k for s, k, _ in sy):
            RT_CLUSTERS = RT_CLUSTERS + ["mem"]
    if "memset" not in RT_CLUSTERS and any(w & {"__rt_memset", "__rt_memmove"} for u in units for w in [unit_syms(u[1])[2]]):
        RT_CLUSTERS = RT_CLUSTERS + [c for c in ("mem", "memset") if c not in RT_CLUSTERS]
    rt_defs = set()
    for c in RT_CLUSTERS:
        with open(rt_src(args.rtdir, c)) as f:
            txt = f.read()
        rt_defs |= set(re.findall(r"^\s*export\s+(\S+)", txt, re.M))
        if "/" in c:                       # what the program's own assembly calls
            units.append((os.path.basename(c), ["\t.extern %s\n" % x for x in IMPORT_RE.findall(txt)]))
    if args.lib:
        files = [f for d in args.lib.split(",") for f in (sorted(glob.glob(d + "/*.s")) if os.path.isdir(d) else [d])]
        bs = [os.path.splitext(os.path.basename(f))[0] for f in files]
        units += pick_library(units, list(zip(bs, pmap(lambda x: t.compile_s(*x), zip(files, bs)))), rt_defs)
    drop_weak(units, rt_defs)
    rename_clashing_statics(units)
    resolve_aliases(units)
    for base, unit_lines in units:
        resident, fars = split_asm(unit_lines)
        if has_content(resident):
            resident_buckets.append((base, resident))
        for fn, lines in fars.items():
            far_buckets.append((fn, lines, base))

    priv_src = set(x for x in args.cpu_private.split(",") if x) if args.cpu_copies else set()
    if priv_src - set(bases):
        sys.exit("farlink: --cpu-private: no such source: " + ", ".join(sorted(priv_src - set(bases))))
    resident_buckets.sort(key=lambda x: x[0] not in priv_src)      # private data first (stable)
    if not far_buckets:
        sys.exit("farlink: no functions found")
    if args.gc:
        roots = ["cmain"]
        for c in RT_CLUSTERS:
            if "/" in c:               # the program's own resident assembly may call functions too
                with open(rt_src(args.rtdir, c)) as f:
                    roots += IMPORT_RE.findall(f.read())
        live = live_functions(far_buckets, resident_buckets, roots)
        print("gc: %d of %d functions kept" % (len(live), len(far_buckets)))
        far_buckets = [x for x in far_buckets if x[0] in live]

    # --- 2. convert far blobs, size them, assign contiguous blocks -----------
    far_buckets.sort(key=lambda x: (x[2] not in priv_src, x[0]))
    fn_names = [fn for fn, _, _ in far_buckets]
    priv_fns = [fn for fn, _, base in far_buckets if base in priv_src]
    copies = range(1, args.cpu_copies + 1)

    # Convert each far blob to lwasm syntax now (block-independent); pass 2 reuses
    # these .asm files (it re-reads them to prepend the resolved equs).
    far_files = pmap(                  # (fn_name, asm_path)
        lambda x: (x[0], t.convert_lines(x[1], "far_" + x[0], export_sym=x[0], prefix=x[2])),
        far_buckets)

    # Size each blob.  Block assignment is deferred until after pass 1 -- we need
    # the image extent to ensure code blocks don't overlap the boot-loaded image.
    blocks = {}                        # fn -> start block
    nblocks = {}                       # fn -> blocks occupied
    blob_sizes = {}                    # fn -> exact byte size
    # Too big for the window: cut up (split_far). Only text of more than half a window is worth measuring for it.
    def maybe_split(x):
        fn, asm = x
        if os.path.getsize(asm) < MAXPG * BLOCK_BYTES:          # a line of assembly is longer than its code
            return [x]
        n = sum(1 for ln in open(asm) if re.match(r"\s+[a-z]", ln))
        if n < MAXPG * BLOCK_BYTES // 5:
            return [x]
        if n < MAXPG * BLOCK_BYTES * 4 // 5 and measure_blob_size(t, far_link, fn, asm)[0] <= MAXPG * BLOCK_BYTES:
            return [x]
        return split_far(t, fn, asm)
    far_files = pmap(maybe_split, far_files)
    priv_set0 = set(priv_fns)
    priv_fns = [n for x in far_files if x[0][0] in priv_set0 for n, _ in x]
    if any(len(x) > 1 for x in far_files):
        RT_CLUSTERS = RT_CLUSTERS + ["segjmp"]
    far_files = [y for x in far_files for y in x]
    fn_names = [fn for fn, _ in far_files]
    sizes = pmap(lambda x: measure_blob_size(t, far_link, *x), far_files)
    label_addr = {}                    # `&&label` -> address in the code window
    for (fn, asm), (size, labels) in zip(far_files, sizes):
        label_addr.update(labels)
        n = max(1, math.ceil(size / BLOCK_BYTES))
        if n > MAXPG:
            sys.exit("farlink: far function %s is %d bytes (%d blocks) but the "
                     "code window is only %d blocks (%d KB)"
                     % (fn, size, n, MAXPG, MAXPG * BLOCK_BYTES // 1024))
        nblocks[fn] = n
        blob_sizes[fn] = size

    # --- 2b. data blob: build data.bin for symbol offsets ---------------------
    # Data is NOT staged to separate blocks -- the boot loader already places the
    # entire image (including data) into contiguous SDRAM starting at $1000.
    # __phys addresses point directly to the boot-loaded position, computed after
    # pass 1 once the image layout is known.
    data_asms = []
    for base, data_lines in resident_buckets:
        asm = t.convert_lines(data_lines, base + "_data", prefix=base, phys_data=True)
        data_asms.append(asm)
    npriv_data = sum(1 for base, _ in resident_buckets if base in priv_src)

    data_syms = {}
    data_size = 0
    data_phys_syms = {}
    if data_asms:
        # offsets and size only: pointers are filled in at 4d, when the layout is final
        data_bin, data_syms = assemble_data_raw(data_asms)
        data_size = len(data_bin)
    priv_data = len(assemble_data_raw(data_asms[:npriv_data])[0])
    priv_stride = (priv_data + 2 * BLOCK_BYTES - 1) // BLOCK_BYTES * BLOCK_BYTES   # any start offset in a block

    # Temporary block assignment for pass 1 (may be bumped after pass 1).
    code_total = sum(blob_sizes[fn] for fn in fn_names)
    code_nblocks = sum(nblocks[fn] for fn in fn_names)
    priv_nblk = sum(nblocks[fn] for fn in priv_fns)
    code_total += args.cpu_copies * sum(blob_sizes[fn] for fn in priv_fns)
    code_nblocks += args.cpu_copies * priv_nblk
    if priv_nblk > 255:
        sys.exit("farlink: %d blocks of private code, more than 255" % priv_nblk)
    ram = {}                           # cpucode / cpures / cpudata -> first block (--cpu-copies)
    first_block = FIRST_BLOCK

    def assign_blocks(fb):
        cur = fb
        for fn in fn_names:
            blocks[fn] = cur
            cur += nblocks[fn]
        ram["code"] = cur
        cur += args.cpu_copies * priv_nblk
        ram["res"] = cur
        cur += args.cpu_copies * 2
        ram["data"] = cur
        cur += args.cpu_copies * priv_stride // BLOCK_BYTES
        return cur                     # then the stacks, stack_pages for each CPU

    stack_block = assign_blocks(first_block)    # --stack-pages: right after the code

    # __farblk_<fn> = <block> absolute symbols, referenced by the thunks.
    def write_farblk():
        with open("farblk.s", "w") as f:
            f.write("; GENERATED by farlink.py -- far block assignments.\n")
            f.write("        section rtabs\n")
            for fn in fn_names:
                f.write("        export  __farblk_%s\n" % fn)
            for fn in fn_names:
                f.write("__farblk_%-16s equ  $%04X\n" % (fn, blocks[fn]))
            if args.stack_pages:
                f.write("        export  __farstack_blk\n__farstack_blk equ  $%04X\n" % stack_block)
            if args.cpu_copies:
                # block of private function f on CPU k = its block on CPU 0 + __cpu_codedelta + k * __cpu_nblk
                for s, v in (("__cpu_resblk", ram["res"]), ("__cpu_nblk", priv_nblk),
                             ("__cpu_codedelta", ram["code"] - first_block - priv_nblk),
                             ("__cpu_stackpages", args.stack_pages),
                             ("__cpu_stackmmr", 0xFF20 + 2 * (13 - args.stack_pages))):
                    f.write("        export  %s\n%s equ  $%04X\n" % (s, s, v))
        t.asm_obj("farblk.s", "farblk.o")
    write_farblk()

    # Only functions that something calls by name need one; the rest (DOOM's A_* actions, thinkers) are reached
    # through pointers, i.e. __farcall_indirect (2026-12-19).
    called = {"cmain"}
    for asm in [a for _, a in far_files] + [os.path.join(args.rtdir, "farcrt0.s")] + [rt_src(args.rtdir, c) for c in RT_CLUSTERS]:
        with open(asm) as f:
            called |= {s[:-6] if s.endswith("__self") else s for s in IMPORT_RE.findall(f.read())}
    thunk_fns = [fn for fn in fn_names if fn in called]
    npriv_thunks = sum(1 for fn in priv_fns if fn in called)

    # --- 3. resident thunks: `jsr <fn>` (from anywhere) -> page in + trampoline -
    with open("thunks.s", "w") as f:
        f.write("; GENERATED by farlink.py -- resident far-call thunks.\n")
        f.write("        section .text\n")
        for n in sorted(set(nblocks[fn] for fn in thunk_fns)):
            f.write("        import  __farcall_%d\n" % n)
        for fn in thunk_fns:
            f.write("        export  %s\n" % fn)
            f.write("        import  __farblk_%s\n" % fn)
        if args.cpu_copies:
            f.write("        export  __cpu_thunks\n        export  __cpu_thunks_end\n__cpu_thunks:\n")
        for i, fn in enumerate(thunk_fns):
            if args.cpu_copies and i == npriv_thunks:
                f.write("__cpu_thunks_end:\n")
            f.write("%s:\n        ldx  #__farblk_%s\n        jmp  __farcall_%d\n"
                    % (fn, fn, nblocks[fn]))
    t.asm_obj("thunks.s", "thunks.o")

    rt_objs = t.rt_objs()

    # --- 4. pass 1: pin resident addresses (empty staging stub placed last) ---
    with open("farstage_stub.s", "w") as f:
        f.write("; GENERATED by farlink.py -- empty staging table for pass 1.\n")
        f.write("        section .farstage\n")
        f.write("        export  __farstage_table\n")
        f.write("__farstage_table:\n        fdb $FFFF\n")
    t.asm_obj("farstage_stub.s", "farstage_stub.o")

    t.asm_obj(os.path.join(args.rtdir, "farcrt0.s"), "farcrt0.o",
              ["--define=STACKPGS=%d" % args.stack_pages] if args.stack_pages else [])
    pass1 = ["farcrt0.o", "thunks.o", *rt_objs, "farblk.o",
             "farstage_stub.o"]
    run([t.lwlink, "--format=raw", "--script=" + doremi_link, "--map=pass1.map",
         "-o", "pass1.bin", *pass1])

    # --- 4b. ensure code blocks don't overlap the boot-loaded image ----------
    # The boot loader places the image at SDRAM $1000+.  Data stays in place
    # (no staging), so code blocks must be ABOVE the image extent.
    p1_syms = read_all_map_syms("pass1.map")
    table_base = p1_syms["__farstage_table"]
    # Resident code (below the startup-only staging table) must stay out of the code window.
    if table_base > 0x3000:
        sys.exit("farlink: resident code ends at $%04X, past the code window at $3000 "
                 "(%d thunks of 6 bytes)" % (table_base, len(thunk_fns)))
    table_size = code_nblocks * 8 + 2   # only code entries (no data staging)
    image_file_size = (table_base + table_size - 0x1000) + code_total + data_size
    image_end_block = 1 + math.ceil(image_file_size / BLOCK_BYTES)

    if first_block < image_end_block:
        first_block = image_end_block
        stack_block = assign_blocks(first_block)
        write_farblk()
        # Redo pass 1 with updated farblk
        run([t.lwlink, "--format=raw", "--script=" + doremi_link,
             "--map=pass1.map", "-o", "pass1.bin", *pass1])
        # table_base may shift by a few bytes; re-read
        p1_syms = read_all_map_syms("pass1.map")
        table_base = p1_syms["__farstage_table"]
        table_size = code_nblocks * 8 + 2

    # --- 4c. compute data __phys from boot-loaded position ------------------
    # data.bin is appended after the code blobs in the final image, padded to
    # the largest alignment in it (at least 4; __attribute__((aligned(64))) etc.).
    # The boot loader identity-maps: file byte F -> physical $1000+F.
    data_phys_base_raw = table_base + table_size + code_total
    data_align = 4
    for asm in data_asms:
        with open(asm) as f:
            data_align = max([data_align] + [int(x) for x in re.findall(r"^\s*align\s+(\d+)", f.read(), re.M)])
    data_pad = -data_phys_base_raw % data_align
    data_phys_base = data_phys_base_raw + data_pad
    for sym, offset in data_syms.items():
        data_phys_syms[sym] = data_phys_base + offset
    priv_syms = {s for s, o in data_syms.items() if o < priv_data}
    # CPU k's private data: same offset in its blocks as the original, copy k at __cpu_data + (k - 1) * __cpu_stride
    cpu_data = (ram["data"] << 12) + data_phys_base % BLOCK_BYTES
    if args.cpu_copies:
        data_phys_syms.update({"__cpu_priv": data_phys_base, "__cpu_privsize": priv_data,
                               "__cpu_data": cpu_data, "__cpu_stride": priv_stride})

    # The value of a pointer to far function fn (copy k): its first byte, with its size in pages in the unused
    # address bits 31:28 (0 = more than 7), so that __farcall_indirect pages only what it needs.
    def fn_phys(fn, k=0):
        n = nblocks[fn]
        return (n if n <= 7 else 0) << 28 | (block_of(fn, k) if k else blocks[fn]) << 12

    # --- 4d. data blob, now with its pointers --------------------------------
    # A pointer in data (string table, struct field, function table) is a 32-bit
    # physical address: data -> its boot-loaded place, function -> block<<12.
    # It has to wait for 4b/4c: 4b may move the far blocks past a large image.
    if data_asms:
        def data_lookup(sym):
            name = sym[len("__phys_"):] if sym.startswith("__phys_") else sym
            if name in blocks:
                return fn_phys(name)
            if name in data_phys_syms:
                return data_phys_syms[name]
            if name in label_addr:
                return label_addr[name]
            if name in p1_syms:             # runtime helper: identity-mapped
                return p1_syms[name]
            if name.startswith("__near_"):  # this CPU's own BRAM (FR6809ISelLowering.cpp)
                return 0x0FFF2000 + int(name[7:], 16)
            sys.exit("farlink: data refers to unknown symbol '%s'" % name)
        data_bin, _ = assemble_data_raw(data_asms, data_lookup)
        assert len(data_bin) == data_size
        with open("data.bin", "wb") as f:
            f.write(data_bin)

    # --- 5. address stubs for standalone far blobs ---------------------------
    # resident runtime helpers (by their public export ABI)...
    rt_srcs = [rt_src(args.rtdir, c) for c in RT_CLUSTERS]
    run(["python3", t.gen_rt, "pass1.map", "rt_addrs.s", *rt_srcs])
    t.asm_obj("rt_addrs.s", "rt_addrs.o")
    with open("rt_addrs.s") as f:           # helper names (resolved via rt_addrs.o)
        rt_exports = set(re.findall(r"export\s+(\S+)", f.read()))
    # ...and every function's thunk address (so `jsr g` in a blob hits g's thunk).
    thunk_addr = read_map_syms("pass1.map", "thunks.o")
    missing = [fn for fn in thunk_fns if fn not in thunk_addr]
    if missing:
        sys.exit("farlink: thunks absent from pass-1 map: " + ", ".join(missing))
    # ...and the physical addresses of resident symbols a far blob may reference
    # (identity-mapped, so a resident symbol's pass-1 link address *is* physical).
    resident_syms = read_all_map_syms("pass1.map")

    # --- 6. pass 2: link each far function standalone at the code window ------
    def link_blob(x):
        fn, asm, k = x                  # k = CPU copy (0 = the original)
        tag = "_c%d" % k if k else ""
        with open(asm) as f:
            body = f.read()
        imports = set(re.findall(r"^\s*import\s+(\S+)", body, re.M))
        # fn's own name is defined in its object (the entry); exclude it from the
        # stub so it is not doubly defined -- self-recursion is then a direct
        # in-window `jsr fn`, every other call goes through the named thunk.
        stub = "fnaddr_%s%s.s" % (fn, tag)
        with open(stub, "w") as f:
            f.write("; GENERATED by farlink.py -- thunk addresses for %s.\n" % fn)
            f.write("        section rtabs\n")
            callees = [g for g in fn_names if g != fn and g in imports]
            for g in callees:
                f.write("        export  %s\n" % g)
            for g in callees:
                f.write("%-20s equ  $%04X\n" % (g, thunk_addr[g]))
        stub_o = "fnaddr_%s%s.o" % (fn, tag)
        t.asm_obj(stub, stub_o)

        # A far blob reaches data by physical address: SETptrPhys ->
        # __phys_<sym> resolved from the data blob's link map (block<<12 +
        # offset).  Function pointers are block<<12 (as before).  Runtime
        # helpers remain resident (identity-mapped pass-1 addresses).
        equs = []
        for base in sorted(set(PHYS_REF_RE.findall(body))):
            if base in fn_names:
                equs.append("__phys_%-18s equ  $%06X" % (base, fn_phys(base, k)))
                continue
            if base in data_phys_syms:
                d = cpu_data + (k - 1) * priv_stride - data_phys_base if k and base in priv_syms else 0
                equs.append("__phys_%-18s equ  $%06X" % (base, data_phys_syms[base] + d))
                continue
            if base in resident_syms:
                equs.append("__phys_%-18s equ  $%04X" % (base, resident_syms[base]))
                continue
            sys.exit("farlink: __phys_%s: symbol %s not found in data blob, "
                     "resident, or far functions" % (base, base))
        # Direct references: blob imports for resident runtime helpers.  Data
        # symbols are in physical blocks and CANNOT be reached by a 16-bit
        # address -- the backend must use __phys for them.
        for s in sorted(imports):
            if (s.startswith("__phys_") or s.startswith("__farblk_")
                    or s in rt_exports or s in fn_names):
                continue
            if s in data_phys_syms:
                sys.exit("farlink: blob %s imports data symbol '%s' directly "
                         "(not via __phys); data is in physical blocks" % (fn, s))
            if s in resident_syms or s in label_addr:
                equs.append("%-25s equ  $%04X" % (s, resident_syms.get(s, label_addr.get(s))))
            elif s.endswith("__self"):
                equs.append("%-25s equ  $%04X" % (s, thunk_addr[s[:-6]]))
        asm = "lnk_%s%s.asm" % (fn, tag)
        with open(asm, "w") as f:
            f.write(body)
        if equs:
            hdr = ("; GENERATED by farlink.py -- resident-symbol addresses this\n"
                   "; blob references (physical = identity-mapped link address).\n"
                   + "\n".join(equs) + "\n")
            with open(asm, "w") as f:
                f.write(hdr + body)
        obj = "far_" + fn + tag + ".o"
        t.asm_obj(asm, obj)

        blob = fn + tag + ".bin"
        run([t.lwlink, "--format=raw", "--script=" + far_link, "-e", fn,
             "--map=%s%s.map" % (fn, tag), "-o", blob, obj, "rt_addrs.o", stub_o])
        return (fn + tag, block_of(fn, k), blob, nblocks[fn])
    def block_of(fn, k):
        if not k or fn not in priv_set:
            return blocks[fn]
        return ram["code"] + (k - 1) * priv_nblk + blocks[fn] - first_block
    priv_set = set(priv_fns)
    blobs = pmap(link_blob, [(fn, asm, 0) for fn, asm in far_files] +
                 [(fn, asm, k) for k in copies for fn, asm in far_files if fn in priv_set])  # (key, block, path, blocks)

    # --- 7. staging table + embedded blobs -----------------------------------
    # Table format: {dest_block(2), src_block(2), src_off(2), count(2)} = 8 bytes
    # per entry, terminated by dest_block = $FFFF.  src_block and src_off are
    # computed numerically from the blob's absolute image address -- no 16-bit
    # logical address references, so the image can exceed 64 KB.
    #
    # farcrt0 maps page 12 to src_block, page 13 to dest_block, reads from
    # $C000+src_off, writes to $D000.  If the copy crosses a source-block
    # boundary (X reaches $D000), farcrt0 remaps page 12 to the next block.

    # Collect CODE-ONLY staging entries.  Data is not staged -- it stays at its
    # boot-loaded position in SDRAM (the boot loader identity-maps the image).
    entries = []                        # (dest_block, blob_key, blob_off, count)
    for fn, blk, blob, nb in blobs:
        size = os.path.getsize(blob)
        n = max(1, math.ceil(size / BLOCK_BYTES))
        if n != nb:
            sys.exit("farlink: %s blob is %d bytes (%d blocks) but %d were "
                     "reserved -- sizing drifted, block layout is invalid"
                     % (fn, size, n, nb))
        for i in range(n):
            off = i * BLOCK_BYTES
            cnt = min(BLOCK_BYTES, size - off)
            entries.append((blk + i, fn, off, cnt))

    # Predict each code blob's absolute address in the final image.
    blob_abs = {}
    cursor = table_base + table_size
    for fn, _, blob, _ in blobs:
        blob_abs[fn] = cursor
        cursor += os.path.getsize(blob)

    with open("farstage.s", "w") as f:
        f.write("; GENERATED by farlink.py -- far staging table (blobs appended).\n")
        f.write("        section .farstage\n")
        f.write("        export  __farstage_table\n")
        f.write("__farstage_table:\n")
        for dest_blk, bkey, off, cnt in entries:
            src_abs = blob_abs[bkey] + off
            src_block = src_abs >> 12
            src_off   = src_abs & 0xFFF
            f.write("        fdb $%04X,$%04X,$%04X,$%04X ; blk%02X<-blk%02X+$%03X (%d B)\n"
                    % (dest_blk, src_block, src_off, cnt,
                       dest_blk, src_block, src_off, cnt))
        f.write("        fdb $FFFF\n")                  # terminator
    t.asm_obj("farstage.s", "farstage.o")

    # --- 8. pass 3: link resident image + staging table, then append blobs ---
    pass3 = ["farcrt0.o", "thunks.o", *rt_objs, "farblk.o",
             "farstage.o"]
    run([t.lwlink, "--format=raw", "--script=" + doremi_link,
         "--map=" + args.output + ".map", "-o", args.output, *pass3])

    # Append code blobs + data blob directly -- bypasses lwasm/lwlink entirely
    # for large data, avoiding the object-size limit in lwtools 4.21.
    # Data blob is padded to a 4-byte-aligned file position so that `align 4`
    # symbols in data.bin (e.g. teapot_edges32) land on real 4-byte physical
    # boundaries in SDRAM.
    with open(args.output, "ab") as f:
        for fn, _, blob, _ in blobs:
            with open(blob, "rb") as b:
                f.write(b.read())
        if data_size:
            pos = f.tell()
            phys = 0x1000 + pos          # boot-loaded physical address
            pad = -phys % data_align
            if pad:
                f.write(b"\x00" * pad)
            with open("data.bin", "rb") as b:
                f.write(b.read())

    size = os.path.getsize(args.output)
    print("built %s (%d bytes);" % (args.output, size))
    print("  far fns: %d, resident code ends at $%04X" % (len(blobs), table_base))
    for fn, blk, blob, n in [] if args.quiet else blobs:
        rng = "$%02X" % blk if n == 1 else "$%02X-$%02X" % (blk, blk + n - 1)
        print("    %-16s -> block %-9s (%d B, %d blk)"
              % (fn, rng, os.path.getsize(blob), n))
    if args.cpu_copies:
        print("  %d CPU copies: %d functions, %d blocks of code, %d B of data each; RAM used up to $%06X"
              % (args.cpu_copies, len(priv_fns), priv_nblk, priv_data,
                 (stack_block + (args.cpu_copies + 1) * args.stack_pages) << 12))
    if data_size:
        print("  data: %d B at phys $%06X (boot-loaded, no staging)"
              % (data_size, data_phys_base))


if __name__ == "__main__":
    main()
