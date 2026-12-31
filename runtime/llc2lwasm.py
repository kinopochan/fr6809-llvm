#!/usr/bin/env python3
# llc2lwasm.py -- translate FR6809 `llc` (GNU-as flavoured) assembly into lwasm
# object-target syntax so it can be assembled with `lwasm --obj` and linked with
# lwlink. The backend emits real 6809 mnemonics already; only the directive
# vocabulary and the dotted local-label names differ from lwtools.
#
#   usage: llc2lwasm.py < in.s > out.asm   (or: llc2lwasm.py in.s [out.asm])
import sys, re

# LLVM local labels (.LBB0_1, .Lfunc_end0, .L.str, .L.str.1, ...) are illegal as
# lwasm symbols because of the leading/embedded dots. De-dot every .L token by
# removing all its dots, consistently for definitions and references, so e.g.
# `.L.str` -> `Lstr` and `.LBB0_1` -> `LBB0_1`.
#
# In the all-far model a far function's read-only data (string literals, switch
# jump tables, constant pools) is emitted by clang as `.L` objects in .rodata and
# kept resident; the far blob reaches them by physical address (__phys_<sym>), so
# those locals must be *exported* to appear in the resident link map. Once
# exported they live in a single global namespace, where `.L.str` from two
# translation units would collide. `--prefix=<tu>` makes them TU-unique: every
# de-dotted `.L` symbol becomes `<tu>_L...`, applied identically to definitions
# and references (including the `.L` part inside a `__phys_.L...` token) so both
# halves of the same source agree. Code-only locals (.LBB.../.Lfunc_end...) are
# function-scoped and harmless to prefix; only data-section locals get exported.
_LOCAL = re.compile(r"\.(?:L|compoundliteral)[\w.]*")     # (`.compoundliteral.N`: &(T){...} in static data)
_PREFIX = ""
_PHYS_DATA = False
# clang also uniquifies function-local statics as `<owner>.<name-or-N>` with a
# dot NOT at the start of the token (unlike the `.L...` compiler-temporary
# labels above) -- e.g. a `static const` array inside disk_initialize() becomes
# `disk_initialize.cmd0`, or a static's Nth re-declaration becomes `FatFs.0`.
# lwasm doesn't accept a mid-token dot in an ordinary symbol either; turn it
# into an underscore (not stripped, to avoid new collisions) consistently for
# both the definition site and every reference (including inside a
# `__phys_<owner>.<name>` token), same rationale as `_LOCAL` above. Missing
# this case previously showed up as a "no resident symbol for __phys_X"
# warning that was silently defaulted to 0 for a *spurious* truncated import
# artifact (llc2lwasm's own reference scanner splitting the name at the dot);
# but for a *real* reference (2026-07-11, building doremi_os's kernel with
# farlink.py: diskio.c's disk_initialize.cmd0, passed as a pointer to another
# function) the same truncation instead made the symbol impossible to resolve
# at all, since the definition and the reference disagreed on the name.
_MIDDOT = re.compile(r"\b[A-Za-z_][A-Za-z0-9_]*\.[A-Za-z0-9_](?:[A-Za-z0-9_.]*[A-Za-z0-9_])?\b")
def dedot(line):
    line = _LOCAL.sub(
        lambda m: _PREFIX + m.group(0).replace(".", ""), line)
    return _MIDDOT.sub(lambda m: m.group(0).replace(".", "_"), line)

def _fcb(out, vals, per_line=64):
    """fcb lines of at most per_line values: lwasm rejects an over-long line (a 5000-byte initialised
    array used to come out as one, 2026-12-19)."""
    vals = list(vals)
    for i in range(0, len(vals), per_line):
        out.append("\tfcb " + ",".join(str(v) for v in vals[i:i + per_line]))

def _decode_str(tok):
    """Decode an assembler string literal "..." with C escapes to raw bytes."""
    t = tok.strip()
    if len(t) >= 2 and t[0] == '"' and t[-1] == '"':
        t = t[1:-1]
    out = bytearray()
    i = 0
    while i < len(t):
        c = t[i]
        if c != "\\":
            out.append(ord(c) & 0xFF)
            i += 1
            continue
        i += 1                       # consume backslash
        e = t[i]
        simple = {"n": 10, "t": 9, "r": 13, "b": 8, "f": 12, "v": 11,
                  "a": 7, "0": 0, "\\": 92, '"': 34, "'": 39}
        if e == "x":                 # \xNN hex
            j = i + 1
            while j < len(t) and j < i + 3 and t[j] in "0123456789abcdefABCDEF":
                j += 1
            out.append(int(t[i + 1:j], 16) & 0xFF)
            i = j
        elif e in "01234567":        # \ooo octal (1-3 digits)
            j = i
            while j < len(t) and j < i + 3 and t[j] in "01234567":
                j += 1
            out.append(int(t[i:j], 8) & 0xFF)
            i = j
        else:
            out.append(simple.get(e, ord(e)) & 0xFF)
            i += 1
    return bytes(out)

def _is_number(tok):
    """True if tok is a pure numeric literal (no symbol reference)."""
    t = tok.strip()
    try:
        int(t, 0)          # decimal / 0x.. / 0o.. / 0b..
        return True
    except ValueError:
        return False

# 6809 mnemonics + register/operand tokens that must never be mistaken for an
# external symbol reference.
_MNEM = set("""
abx adca adcb adda addb addd anda andb andcc asl asla aslb asr asra asrb
bcc bcs beq bge bgt bhi bhs bita bitb ble blo bls blt bmi bne bpl bra brn
bsr bvc bvs clr clra clrb cmpa cmpb cmpd cmps cmpu cmpx cmpy com coma comb
cwai daa dec deca decb eora eorb exg inc inca incb jmp jsr lbcc lbcs lbeq
lbge lbgt lbhi lbhs lble lblo lbls lblt lbmi lbne lbpl lbra lbrn lbsr lbvc
lbvs lda ldb ldd lds ldu ldx ldy leas leau leax leay lsl lsla lslb lsr lsra
lsrb mul neg nega negb nop ora orb orcc psha pshs pshu pula puls pulu rol
rola rolb ror rora rorb rti rts sbca sbcb sex sta stb std sts stu stx sty
suba subb subd swi swi2 swi3 sync tfr tst tsta tstb fcb fdb fqb fcc fcn rmb
section export import a b d x y u s pc cc dp pcr
""".split())

def convert(lines):
    # Pass 1: collect locally defined symbols (labels + exports) and every
    # symbol referenced as an operand, so undefined references can be imported.
    # Also note local labels (`.L`-derived) defined while in a data section: in
    # the all-far model a far blob reaches its resident read-only data by physical
    # address, so the driver needs those symbols in the link map -> export them.
    defined, referenced, data_locals = set(), set(), set()
    label_re = re.compile(r"^([A-Za-z_.][A-Za-z0-9_.]*):")
    sym_re = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")
    in_data = False
    for raw in lines:
        # Track the active section to tell data labels (export) from code ones.
        sm = re.match(r"\s*\.section\s+(\S+)", raw)
        if sm:
            name = sm.group(1)
            in_data = not (name == ".text" or name.startswith(".text.")
                           or name.startswith(".far."))
        elif re.match(r"\s*\.text\b", raw):
            in_data = False
        elif re.match(r"\s*\.(data|bss)\b", raw):
            in_data = True
        # See the matching guard below: don't de-dot inside string literals.
        s = raw if re.match(r"\s*\.(asciz|ascii|string)\b", raw.strip()) else dedot(raw)
        code = s.split(";", 1)[0]          # drop comments
        mlab = label_re.match(code.strip())
        if mlab:
            defined.add(mlab.group(1))
            # `.L`-derived locals in data become `<prefix>L...` after dedot.
            if in_data and raw.strip().startswith(".L"):
                data_locals.add(mlab.group(1))
        mg = re.match(r"\s*\.globl\s+([A-Za-z0-9_]+)", code)
        if mg:
            defined.add(mg.group(1))
        # operand symbols: everything after the mnemonic on instruction lines
        parts = code.strip().split(None, 1)
        if len(parts) == 2 and re.match(r"(?:jsr|jmp|l?b[a-z]{2})$", parts[0]) \
                and re.match(r"[A-Za-z_]\w*$", parts[1].strip()):
            referenced.add(parts[1].strip())   # `jsr x`: a function may be called like a register or an instruction
        elif len(parts) == 2 and parts[0].lower() in _MNEM:
            # $hex constants ($FF84 in `ldb [$FF84]`, $FF88 ...) are numbers, not symbols (2026-11-25)
            for t in sym_re.findall(re.sub(r"\$[0-9A-Fa-f]+\b", " ", parts[1])):
                if t.lower() not in _MNEM:
                    referenced.add(t)
    imports = sorted(referenced - defined)

    out = []
    if imports:
        out.append("\t; external references resolved by lwlink")
        out += ["\timport %s" % s for s in imports]
    if data_locals:
        out.append("\t; resident read-only data reached by far code via __phys")
        out += ["\texport %s" % s for s in sorted(data_locals)]

    for ln in lines:
        # Strip trailing GNU comment markers we don't need to touch; lwasm also
        # uses ';' for comments so inline comments survive untouched.
        s = ln.rstrip("\n")
        stripped = s.strip()

        # Dotted local labels (.L...) are illegal as lwasm symbols -> de-dot.
        # Applied to the whole line so both definitions and references agree.
        # EXCEPT .asciz/.ascii/.string: their operand is a quoted string
        # literal, not an identifier, and dedot() cannot tell the difference
        # (it's a blind text regex) -- it was rewriting dots *inside string
        # contents* (e.g. clang's `.asciz "HELLO.DRX"` silently became the
        # bytes for "HELLO_DRX"), corrupting any string literal that happens
        # to contain a bare dotted word. The directive name itself never
        # needs de-dotting, so skip these lines entirely.
        if not re.match(r"\s*\.(asciz|ascii|string)\b", stripped):
            s = dedot(s)

        # Directive handling keys off the first token.
        m = re.match(r"\s*(\.[A-Za-z0-9_]+)", s)
        if m:
            d = m.group(1)
            if d in (".text", ".data", ".bss"):
                out.append("\tsection %s" % d)
                continue
            if d == ".globl":
                sym = s.split(None, 1)[1].split(";")[0].strip()
                out.append("\texport %s" % sym)
                continue
            if d == ".local":
                # Local-linkage marker for a following .comm; drop it. We still
                # export the .comm symbol so the resident link map lists it.
                continue
            if d == ".comm":
                # Uninitialised common symbol = clang's .bss. The flat image has
                # no nobits section, so emit it as explicit zero bytes in .data
                # with a label, and export it so residlink resolves __phys_<sym>.
                parts = s.split(None, 1)[1].split(",")
                sym = parts[0].strip()
                size = parts[1].strip()
                out.append("\tsection .data")
                out.append("%s:" % sym)
                out.append("\tzmb " + size)
                out.append("\texport %s" % sym)
                continue
            if d in (".short", ".hword", ".2byte"):
                out.append("\tfdb " + s.split(None, 1)[1])
                continue
            if d in (".byte", ".1byte"):
                out.append("\tfcb " + s.split(None, 1)[1])
                continue
            if d in (".long", ".4byte"):
                operand = s.split(None, 1)[1].split(";")[0].strip()
                # lwasm/lwlink can relocate 2-byte references (fdb) but not
                # 4-byte ones (fqb). A 4-byte symbol value is a 32-bit physical
                # pointer. Three cases:
                #  - __phys_<fn>: a function pointer's physical code entry
                #    (block<<12, high word != 0). The driver supplies it as an
                #    absolute equ, so slice it big-endian at assemble time.
                #  - other symbol: a resident data address (high word 0,
                #    identity-mapped); a zero high word + relocatable low word.
                #  - pure number: keep the plain 4-byte fqb (no relocation).
                #  - --phys-data (farlink.py's data blob): hand any symbol
                #    expression on whole; farlink evaluates it to a physical
                #    address once the image layout is final (2026-12-19).
                if _PHYS_DATA and not _is_number(operand):
                    out.append("\tfqb " + operand)
                elif operand.startswith("__phys_"):
                    out.append("\tfdb %s/65536" % operand)
                    out.append("\tfdb %s&65535" % operand)
                elif _is_number(operand):
                    out.append("\tfqb " + operand)
                else:
                    out.append("\tfdb 0")
                    out.append("\tfdb " + operand)
                continue
            if d in (".quad", ".8byte"):
                # 64-bit data (long long / double initialisers). 2026-11-21: this
                # directive used to fall through and be dropped silently, leaving
                # the label with 0 bytes (the next variable then shared its
                # address). Big-endian: four fdb words, most significant first.
                operand = s.split(None, 1)[1].split(";")[0].strip()
                if not _is_number(operand):
                    sys.exit("llc2lwasm: .quad with a non-numeric operand is not supported: " + s)
                v = int(operand, 0) & 0xFFFFFFFFFFFFFFFF
                out.append("\tfdb " + ",".join(str((v >> sh) & 0xFFFF) for sh in (48, 32, 16, 0)))
                continue
            if d in (".asciz", ".ascii", ".string"):
                # lwasm's fcc/fcn copy the literal characters and do NOT decode
                # C escapes, so `.ascii "\000\001"` (which clang emits for byte
                # arrays / strings with non-printables) would store the literal
                # bytes '\','0',... Decode the escapes here and emit an explicit
                # fcb byte list; .asciz/.string append a NUL terminator.
                # Don't split on ';' here: the operand is a quoted string that
                # may legitimately contain a ';' (clang emits no trailing comment
                # on these data lines).
                raw = s.split(None, 1)[1].strip()
                data = _decode_str(raw)
                if d != ".ascii":
                    data += b"\x00"
                _fcb(out, data)
                continue
            if d == ".zero":
                # .zero N     -> zmb N   (N zero bytes)
                # .zero N,V   -> fcb V,V,...,V  (N bytes of value V)
                args = s.split(None, 1)[1].split(",")
                count = args[0].strip()
                if len(args) > 1:
                    val = args[1].strip()
                    n = int(count, 0)
                    _fcb(out, [val] * n)
                else:
                    out.append("\tzmb " + count)
                continue
            if d == ".section":
                # Map a `.section <name>` directive to a lwasm `section`. clang
                # emits code/data with the section's full ELF name -- including
                # per-symbol variants under -ffunction-sections (.text.<fn>) and
                # the always-`.section`-spelled .bss (zero-init globals). Collapse
                # them to our three flat-image sections. .rodata rides .data (the
                # raw image is not write-protected). A lone __far fn (split out by
                # farlink before this step) is .far.<name> -> .text. Anything else
                # (.note/.addrsig/...) carries no meaning for the flat link.
                name = s.split(None, 1)[1].split(",")[0].strip()
                if name == ".text" or name.startswith(".text.") \
                        or name.startswith(".far."):
                    out.append("\tsection .text")
                elif (name == ".data" or name.startswith(".data.")
                        or name == ".bss" or name.startswith(".bss.")
                        or name.startswith(".rodata")):
                    # All non-code lands in .data: a flat raw image has no nobits
                    # section, and lwlink emits no file bytes for a section named
                    # `.bss` (even `fqb 0` content), which would shift every later
                    # section's file offset out of step with its load address --
                    # fatal for the staging table the boot ROM reads by address.
                    # So zero-init globals (.bss) and read-only data (.rodata)
                    # become explicit bytes in .data.
                    out.append("\tsection .data")
                continue
            if d in (".p2align", ".balign", ".align"):
                # Honor alignment. clang emits ".p2align N" (N = log2 of the byte
                # boundary). The 6809 CPU is byte-addressed and needs none, but HW
                # that fetches wider words (e.g. the wireframe engine's 32-bit
                # GVRAM edge read) needs the symbol on a real boundary. Emit lwasm
                # `align` so the datum lands aligned within its section.
                op = s.split(None, 1)[1].split(",")[0].strip()
                try:
                    n = int(op, 0)
                except ValueError:
                    continue
                boundary = (1 << n) if d == ".p2align" else n
                if boundary > 1:
                    out.append("\talign %d" % boundary)
                continue
            # Everything else (.file .type .size .cfi_* .ident) carries
            # no meaning for our flat raw link -> drop.
            continue

        out.append(s)
    return _drop_self_store(out)

def _drop_self_store(lines):
    """`ldd <x` right before `std <x` (same DP operand): the store writes back the value just loaded,
    and sets N/Z/V exactly as the load did -- drop the std. It comes out of the VM templates when the
    register allocator gives the source and the destination the same register (`ldd $ra / std $rd / asl
    $rd+1 ...`). Only DP operands (`<...`), never I/O; a label in between resets (another path may come
    in there with a different D). 2026-12-18 (sw/donut: in every step of a shift loop)."""
    res, prev = [], None
    for ln in lines:
        code = ln.split(";", 1)[0].strip()
        if not code:
            res.append(ln); continue
        if code.endswith(":") or not ln[:1].isspace():
            prev = None; res.append(ln); continue
        parts = code.split(None, 1)
        op = parts[0].lower()
        arg = parts[1].strip() if len(parts) > 1 else ""
        if op == "std" and prev == arg and arg.startswith("<"):
            continue
        prev = arg if op == "ldd" and arg.startswith("<") else None
        res.append(ln)
    return res

def main():
    global _PREFIX, _PHYS_DATA
    args = sys.argv[1:]
    # --prefix=<tu> makes `.L` locals TU-unique once exported (all-far rodata).
    pos = []
    for a in args:
        if a.startswith("--prefix="):
            p = a.split("=", 1)[1]
            _PREFIX = re.sub(r"[^A-Za-z0-9_]", "_", p) + "_" if p else ""
        elif a == "--phys-data":
            _PHYS_DATA = True
        else:
            pos.append(a)
    args = pos
    inp = open(args[0]) if args and args[0] != "-" else sys.stdin
    data = inp.read().splitlines()
    res = convert(data)
    txt = "\n".join(res) + "\n"
    if len(args) >= 2:
        open(args[1], "w").write(txt)
    else:
        sys.stdout.write(txt)

if __name__ == "__main__":
    main()
