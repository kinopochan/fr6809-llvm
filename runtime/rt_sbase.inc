; rt_sbase.inc -- SBASE (direct page $44-$47) = the stack's logical->physical offset (crt0 / farcrt0 include this).
;
; The backend materialises &local as SBASE + zext(S+offset) (FRAMEPTRto32), because the stack is not
; identity-mapped (doremi_v2: page0 = BRAM block $2016, doremi-kintex: page0 = per-CPU BRAM block $FFF2).
; Computed once at startup from the LIVE MMR mapping of S's logical page p (memory-mapped MMR table at
; $FF20 + 2p, page15 = I/O on both machines), so no machine constant is baked in:
;     SBASE = (MMR[p] - p) << 12        (32-bit, big-endian at $44-$47)
; Requires: DP = 0, S already set, the stack stays inside page p, and page p is mapped to a block >= p.
; Clobbers D, X.  (2026-11-20)
; Also PSEL = $1D: the MMR address port maps pages 13 and 14 (doremi-kintex, rt_derefk.s; on doremi_v2 $FF87 is a
; read-only byte of the FPU). (2026-12-21)
        ldb   #$1D
        stb   $FF87
        tfr   s,d
        lsra
        lsra
        lsra
        lsra                      ; A = p = S[15:12]
        sta   <$46                ; temp
        tfr   a,b
        clra
        lslb                      ; D = 2p
        ldx   #$FF20
        abx                       ; X = &MMR[p]
        ldd   ,x                  ; D = physical block of page p
        subb  <$46
        sbca  #0                  ; D = v = block - p
        pshs  b
        lsra
        rorb
        lsra
        rorb
        lsra
        rorb
        lsra
        rorb                      ; D = v >> 4  (high word)
        std   <$44
        puls  a                   ; A = v[7:0]
        anda  #$0F
        lsla
        lsla
        lsla
        lsla
        clrb                      ; D = (v & $F) << 12  (low word)
        std   <$46
