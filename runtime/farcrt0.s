; farcrt0.s -- startup + generic auto-stager for far-using images (P4).
;
; Two-window staging: reads through page 12 ($C000), writes through page 13
; ($D000).  Table format: {dest_block, src_block, src_off, count} quads (8
; bytes each), terminated by dest_block = $FFFF.  src_block and src_off are
; computed by the driver (farlink.py) from the blob's absolute image address
; -- no 16-bit logical address references, so the image can exceed 64 KB.
;
; When a copy crosses a source-block boundary (X reaches $D000), page 12 is
; remapped to the next block and X resets to $C000.

RDPG    equ  12
WRPG    equ  13
RDBASE  equ  RDPG*$1000              ; = $C000
WRBASE  equ  WRPG*$1000              ; = $D000

SRC_BLK equ  $0064                   ; 2-byte scratch: current page-12 block
STG_END equ  $0066                   ; 2-byte scratch: Y end value

        section .start
        export  _start
        import  cmain
        import  __farstage_table

_start:
        clra
        tfr   a,dp                ; DP = 0 -> page0 holds the imaginary regs
        lds   #$0FFE           ; stack in page0, even (the ABI promises 2-byte alignment, 2026-12-19)
        clrb                      ; D = 0
        std   <$40                ; MODBASE = 0 for resident code
        std   <$42
        ; SBASE ($44-$47) = physical offset of the stack (&local = SBASE + S+offset). 2026-11-20
        include "rt_sbase.inc"

        ; --- stage every far blob into its block (table walk) ---
        ldu   #__farstage_table
stg_loop:
        ldd   ,u                  ; D = dest_block
        cmpd  #$FFFF
        beq   stg_done
        fcb   $14,WRPG            ; MMRW page13 <- dest_block (write window)

        ldd   2,u                 ; D = src_block
        std   SRC_BLK
        fcb   $14,RDPG            ; MMRW page12 <- src_block (read window)

        ldd   4,u                 ; D = src_off (12-bit offset within src block)
        ora   #RDBASE/256         ; D = $C000 | src_off
        tfr   d,x                 ; X = read pointer

        ldy   #WRBASE             ; Y = $D000 (write pointer)

        ldd   6,u                 ; D = count
        addd  #WRBASE             ; Y_end = $D000 + count
        std   STG_END

stg_copy:
        cmpx  #WRBASE             ; X crossed into page 13 range?
        blo   stg_rd
        ldd   SRC_BLK
        addd  #1
        std   SRC_BLK
        fcb   $14,RDPG            ; MMRW page12 <- next source block
        ldx   #RDBASE             ; X back to $C000
stg_rd:
        lda   ,x+
        sta   ,y+
        cmpy  STG_END
        bne   stg_copy

        leau  8,u                 ; next quad (8 bytes)
        bra   stg_loop

stg_done:
        ldd   #RDPG              ; restore page12 -> identity, hygiene
        fcb   $14,RDPG
        ldd   #WRPG              ; restore page13 -> identity
        fcb   $14,WRPG

        ifdef STACKPGS
        ; farlink.py --stack-pages N: the stack moves from page 0 to the N pages below page 13, backed by N
        ; consecutive blocks of ordinary RAM (one physical offset for all of them, so SBASE still works).
        import __farstack_blk
        ldx   #$FF20+2*(13-STACKPGS)
        ldd   #__farstack_blk
stk_map: std  ,x++
        addd  #1
        cmpx  #$FF20+2*13
        bne   stk_map
        lds   #$CFFE
        include "rt_sbase.inc"
        endc

        lda   #$FF
        sta   <$48               ; no deref window mapped yet (rt_deref.s __mmr_win, 2026-11-22)
        jsr   cmain
halt:   bra   halt
