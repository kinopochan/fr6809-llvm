; rt_divsi.s -- 32-bit divide / modulo, signed + unsigned (selective cluster).
;
; libgcc names. VM ABI: a = P0 (<0:<3, big-endian), b = P1 (<4:<7) -> result P0.
; Same shift-subtract restoring division as the 16-bit cluster, widened to 32
; bits. __udivmodsi and the 32-bit negate helpers __neg32a/__neg32b are private
; to this cluster (shared by the four entries).

         section .text
         export  __udivsi3
         export  __umodsi3
         export  __divsi3
         export  __modsi3

; --- 32-bit unsigned divmod core: <0:<3 = quot(out, = N in), <4:<7 = divisor,
;     <8:<11 = rem(out), <12 = counter. <14:<15 = temp low word. (N / 0 is whatever comes out.)
__udivmodsi:
         ldd   #0
         std   <8
         std   <10            ; rem = 0
         ldb   #32
         stb   <12
; a zero top byte of N gives eight zero quotient bits and leaves rem = 0: skip it (2026-12-19)
udmsz:   lda   <0
         bne   udms1
         lda   <12
         cmpa  #8
         beq   udms1          ; the last byte (N = 0 or a byte): do it the normal way
         suba  #8
         sta   <12
         ldd   <1
         std   <0
         lda   <3
         clrb
         std   <2
         bra   udmsz
udms1:
; A divisor >= 2^k gives k zero quotient bits first: start with the top bytes of N already in rem (2026-12-19:
; DOOM's 0xffffffff / scale went through all 32 steps for every column).
         ldd   <4
         bne   udbig
         lda   <6
         beq   udsml          ; divisor < 256
         lda   <12
         cmpa  #8
         beq   udsml
         suba  #8
         sta   <12
         ldb   <0
         stb   <11
         ldd   <1
         std   <0
         lda   <3
         clrb
         std   <2
udsml:   ; --- divisor < 65536: rem stays in D (bit 16 in C)
         ldd   <10
udsl:    asl   <3
         rol   <2
         rol   <1
         rol   <0
         rolb
         rola
         bcs   udss
         cmpd  <6
         blo   udsn
udss:    subd  <6
         inc   <3
udsn:    dec   <12
         bne   udsl
         std   <10
         rts
udbig:   ; --- divisor >= 65536: the quotient has at most 16 bits, rem starts as the top word of N
         ldd   <0
         std   <10
         ldd   <2
         std   <0             ; the rest of N, the quotient comes in from the right
         lda   <12
         suba  #16
         bhi   udbg
         bsr   udswap         ; N has 8 or 16 bits: quotient 0, rem = N
         lda   <12
         cmpa  #8
         bne   udbx
         ldb   <10
         clra
         std   <10
udbx:    rts
udbg:    sta   <12
udbl:    asl   <1
         rol   <0
         rol   <11
         rol   <10
         rol   <9
         rol   <8
         ldd   <10
         subd  <6
         std   <14
         ldd   <8
         sbcb  <5
         sbca  <4
         bcs   udbn
         std   <8
         ldd   <14
         std   <10
         inc   <1
udbn:    dec   <12
         bne   udbl
udswap:  ldd   <0
         std   <2
         ldd   #0
         std   <0
         rts

__udivsi3:
         jsr   __udivmodsi
         rts                  ; quotient in <0:<3

__umodsi3:
         jsr   __udivmodsi
         ldd   <8             ; rem -> <0:<3
         std   <0
         ldd   <10
         std   <2
         rts

; negate the 32-bit value at <0:<3 / <4:<7
__neg32a:
         ldd   #0
         subd  <2
         std   <2
         ldd   #0
         sbcb  <1
         sbca  <0
         std   <0
         rts
__neg32b:
         ldd   #0
         subd  <6
         std   <6
         ldd   #0
         sbcb  <5
         sbca  <4
         std   <4
         rts

__divsi3:
         lda   <0
         eora  <4             ; bit7 = sa ^ sb
         pshs  a
         tst   <0
         bpl   dsi1
         jsr   __neg32a       ; a = -a
dsi1:
         tst   <4
         bpl   dsi2
         jsr   __neg32b       ; b = -b
dsi2:
         jsr   __udivmodsi
         puls  a
         tsta
         bpl   dsi3
         jsr   __neg32a       ; quot = -quot
dsi3:
         rts

__modsi3:
         lda   <0
         pshs  a              ; sa
         tst   <0
         bpl   msi1
         jsr   __neg32a
msi1:
         tst   <4
         bpl   msi2
         jsr   __neg32b
msi2:
         jsr   __udivmodsi
         ldd   <8             ; rem -> <0:<3
         std   <0
         ldd   <10
         std   <2
         puls  a
         tsta
         bpl   msi3
         jsr   __neg32a       ; rem = -rem
msi3:
         rts
