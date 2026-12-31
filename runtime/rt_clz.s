; rt_clz.s -- __clzdi2 : count leading zero bits of a 64-bit value.
;
; libgcc name; the backend registers CTLZ_I64 -> __clzdi2 and soft-float
; normalisation (compiler-rt __muldf3 etc.) calls it. Returns an int (16-bit on
; fr6809) in R0 (<0:<1>); the result is 0..64 (64 iff the input is all zero).
;
; VM ABI: x = Q0 (<0:<7>, big-endian, <0 = most significant byte) -> count in
; R0. Clobbers D, CC only. Scratch confined to A/B (caller-saved).
;
;   Walk the 8 bytes MSB-first; +8 per fully-zero byte, then add the leading
;   zeros of the first non-zero byte (shift left until a 1 falls into carry).

         section .text
         export  __clzdi2

__clzdi2:
         clrb                 ; B = running count
         lda   <0
         bne   clzf
         addb  #8
         lda   <1
         bne   clzf
         addb  #8
         lda   <2
         bne   clzf
         addb  #8
         lda   <3
         bne   clzf
         addb  #8
         lda   <4
         bne   clzf
         addb  #8
         lda   <5
         bne   clzf
         addb  #8
         lda   <6
         bne   clzf
         addb  #8
         lda   <7
         bne   clzf
         addb  #8             ; all bytes zero -> count = 64
         clra
         std   <0
         rts
clzf:
         ; A != 0, B = 8 * (leading zero bytes); add clz of this byte.
clz8:
         lsla                 ; carry = old bit7
         bcs   clzd           ; a 1 reached the top -> stop
         incb
         bra   clz8
clzd:
         clra
         std   <0             ; R0 = (0:count)
         rts
