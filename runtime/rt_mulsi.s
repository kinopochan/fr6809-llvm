; rt_mulsi.s -- 32x32 -> low 32 multiply (selective-linking cluster).
;
; VM ABI: a = P0 (<0:<3, big-endian), b = P1 (<4:<7) -> result P0. Clobbers D, CC, <12:<15.
;   low32 = aL*bL + (aL*bH + aH*bL).lo16 << 16
; 2026-12-20: in place, and a high word of 0 or -1 (a 16-bit value extended to int, the usual case) costs one
; subtraction at most instead of a cross product. Was 85 instructions, always.

         section .text
         export  __mulsi3

__mulsi3:
         lda   <3             ; aL * bL -> <12:<15
         ldb   <7
         mul
         std   <14
         lda   <2
         ldb   <6
         mul
         std   <12
         lda   <3
         ldb   <6
         mul
         addd  <13
         std   <13
         bcc   ms1
         inc   <12
ms1:     lda   <2
         ldb   <7
         mul
         addd  <13
         std   <13
         bcc   ms2
         inc   <12
ms2:     ldd   <0             ; + (aH * bL).lo16 << 16
         beq   ms4
         cmpd  #$FFFF
         beq   ms3
         lda   <1
         ldb   <7
         mul
         addd  <12
         std   <12
         lda   <0
         ldb   <7
         mul
         addb  <12
         stb   <12
         lda   <1
         ldb   <6
         mul
         addb  <12
         stb   <12
         bra   ms4
ms3:     ldd   <12
         subd  <6
         std   <12
ms4:     ldd   <4             ; + (aL * bH).lo16 << 16
         beq   ms6
         cmpd  #$FFFF
         beq   ms5
         lda   <3
         ldb   <5
         mul
         addd  <12
         std   <12
         lda   <2
         ldb   <5
         mul
         addb  <12
         stb   <12
         lda   <3
         ldb   <4
         mul
         addb  <12
         stb   <12
         bra   ms6
ms5:     ldd   <12
         subd  <2
         std   <12
ms6:     ldd   <12
         std   <0
         ldd   <14
         std   <2
         rts
