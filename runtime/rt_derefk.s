; rt_derefk.s -- doremi-kintex version of rt_deref.s (same helpers; __mmr_win uses
;   the MMR's address port instead of shifting nibbles and MMRW). Chosen by
;   Makefile DEREFRT=derefk. 2026-11-22.
; rt_deref.s -- pointer deref helpers (selective-linking cluster of fr6809_rt).
;
; "Physical-memory-native VM" deref helpers. The backend never dereferences a
; pointer inline; it materialises X = the direct-page byte address of a 4-byte
; big-endian 32-bit physical pointer and calls one of these, which page the
; target 4 KB physical block into the data far window and access it.
;
;   __ld16 : X -> ptr ;            returns 16-bit value in D
;   __ld8  : X -> ptr ;            returns  8-bit value in B
;   __st16 : X -> ptr , D = value
;   __st8  : X -> ptr , B = value
;   __ld32 : X -> ptr ;            X = high word, D = low word
;   __st32 : X -> ptr ; value on the hw stack (high word, then low word)
;
; Pointer byte layout (big-endian, up to 28-bit PA in a 32-bit slot; doremi_v2 uses 26 bits,
; doremi-kintex 28 bits -- 2026-11-20):
;   [X+0]=addr[31:24] [X+1]=addr[23:16] [X+2]=addr[15:8] [X+3]=addr[7:0]
; Paging: phys_page(16b)=addr[27:12], offset(12b)=addr[11:0]; MMRW opcode $14,
; postbyte[3:0]=logical page, data=D[13:0].
;
; The far window is TWO consecutive logical pages, $D000-$EFFF (pages 13+14),
; mapped to the target physical block N (page 13) and the NEXT block N+1
; (page 14). This makes a multi-byte access whose offset reaches the end of a
; 4 KB block straddle correctly: e.g. a 16-bit load of an object at physical
; offset $FFF reads window $DFFF (block N, last byte) and $E000 (block N+1,
; first byte) -- both real data, instead of spilling the 2nd byte into the
; unmapped logical page 15 ($F000, I/O). The 1-page window this replaced silently
; corrupted any array element / struct field that landed on a block boundary
; (position-dependent, value-independent -- a flat-pointer abstraction leak).
;
; 2026-07-12: moved here from pages 12-13 ($C000-$DFFF) specifically to stop
; overlapping the far-CALL code window (rt_farcall.s, pages 9-12, $9000-$CFFF):
; a far function whose own code reached page 12 would have its instruction
; fetch hijacked mid-execution by the very first pointer deref it performed.
; Page 14 defaults to ROM at reset (doremi.c: mmr_tbl[14] = PA_BLK_ROM) but
; that is a boot-time default only -- nothing needs it mapped to ROM once the
; kernel is running, so repointing it every deref is safe. This also frees
; page 12 ($C000-$CFFF) for resident code/data (residlink's far-window guard
; moves its ceiling from $C000 to $D000 to match).
; The linker must keep $D000-$EFFF free of resident code/data.
; __mmr_win is private to this cluster (the 6 helpers share it).

WINPG_LO equ  13              ; lower far-window page  (target block N)
WINPG_HI equ  14              ; upper far-window page  (block N+1, for boundary straddle)
WINBASE  equ  WINPG_LO*$1000  ; = $D000

         section .text
         export  __ld16
         export  __ld8
         export  __st16
         export  __st8
         export  __ld32
         export  __st32
         export  __mmr_win   ; used by the inline 64-bit deref templates

; __mmr_win : X = ptr DP address -> X = effective window address, page WINPG
;             remapped to the target physical block. Clobbers D, X, CC only.
;             Preserves the DP register file and Y/U (uses only the hw stack).
;
; 2026-11-22: the last mapped address (b0, b1, b2&$F0 = the 4 KB block) is kept
; in DP $48-$4A (WTAG). If the pointer is in the same block, the window is
; already right: skip the block-number arithmetic and both MMRWs (most derefs
; walk one array / one row / one I/O page). $48 = $FF means "nothing mapped"
; (a real pointer has b0[7:4] = 0). Anything else that remaps page 13/14 must
; set $48 = $FF: crt0 / farcrt0 / rt_smp start-up, rt_fp16.s (v2 FPU window).
; DP is per CPU (own BRAM), so each CPU has its own tag.
WTAG     equ  $48             ; DP $48:$49 = b0:b1, $4A = b2 & $F0
; doremi-kintex: the MMR's address port (doremi-kintex rtl/mmr16.v, CPU-local
; I/O): write the 28-bit address to MADDR, the hardware puts addr >> 12 into
; MMR[n] (and +1 into MMR[n+1]), and MLOG reads back n << 12 | addr[11:0].
MADDR    equ  $FF80           ; b0 b1 b2 b3 (the b3 write commits)
MLOG     equ  $FF84           ; logical address of that byte (= the window address)
; PSEL ($FF87: bit3-0 = page, bit4 = also page+1) is $1D = pages 13 and 14, always: rt_sbase.inc writes it once at
; start-up, and code that uses the port with another value puts $1D back (2026-12-21; it used to be written every time)
; 2026-11-25: タグで「同じブロックなら張り替えない」をやめ、毎回張る。doremi-kintex sw/bench (実機) で、
; 張り替え (MADDR に 4 バイト + MLOG) とタグの比べ (8 命令) がほぼ同じ値段だった (2 ブロック交互 452 = 1 ブロック 224 x 2)。
; タグ ($48-$4A) は使わなくなったが、起動のコードが $FF を書くのはそのまま (害はない)
__mmr_win:
         ldd  ,x             ; b0 b1
         std  MADDR
         ldd  2,x
         std  MADDR+2        ; b2 b3 -> MMR[13] = block, MMR[14] = block + 1
         ldx  MLOG           ; X = $D000 | addr[11:0]
         rts

__ld16:                      ; X=ptr  -> D = *(u16*)ptr
         jsr  __mmr_win
         ldd  ,x
         rts

__ld8:                       ; X=ptr  -> B = *(u8*)ptr
         jsr  __mmr_win
         ldb  ,x
         rts

__st16:                      ; X=ptr, D=value -> *(u16*)ptr = value
         pshs d              ; save value (need D for paging math)
         jsr  __mmr_win      ; X = window addr (X still = ptr on entry)
         puls d              ; restore value
         std  ,x
         rts

__st8:                       ; X=ptr, B=value -> *(u8*)ptr = value
         pshs b
         jsr  __mmr_win
         puls b
         stb  ,x
         rts

; __ld32 : X=ptr -> X = high word, D = low word. The 4 target bytes are assumed
; to lie in one 4 KB page (as the 16-bit helpers assume for their 2 bytes).
__ld32:                      ; X=ptr  -> X:D = *(u32*)ptr  (X=hi word, D=lo word)
         jsr  __mmr_win      ; X = window effective address
         ldd  2,x            ; D = low word  (big-endian: window+2)
         ldx  ,x             ; X = high word (window+0)
         rts

; __st32 : X=ptr ; the 32-bit value is on the hw stack, high word pushed first
; then low word, so on entry: 2,s = low word  4,s = high word  (0,s = retaddr).
__st32:                      ; X=ptr, [4,s]=hi, [2,s]=lo -> *(u32*)ptr = value
         jsr  __mmr_win      ; X = window addr (preserves the hw stack)
         ldd  4,s            ; D = high word
         std  ,x             ; *(window+0) = high word
         ldd  2,s            ; D = low word
         std  2,x            ; *(window+2) = low word
         rts
