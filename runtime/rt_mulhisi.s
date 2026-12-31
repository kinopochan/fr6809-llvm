; rt_mulhisi.s -- 16x16 -> 32 multiply, signed and unsigned (selective-linking cluster, 2026-12-31).
;
; VM ABI: a = R0 (<0:<1), b = R1 (<2:<3) -> result P0 (<0:<3, big-endian). Clobbers D, CC, <12:<15.
;   unsigned: aL*bL + (aH*bL + aL*bH) << 8 + aH*bH << 16. Signed: minus b << 16 if a < 0, minus a << 16 if b < 0.

         section .text
         export  __mulhisi3
         export  __umulhisi3

__mulhisi3:
         bsr   mh0
         ldd   <12
         tst   <0
         bpl   mh1
         subd  <2
mh1:     tst   <2
         bpl   mh2
         subd  <0
mh2:     std   <0
         ldd   <14
         std   <2
         rts

__umulhisi3:
         bsr   mh0
         ldd   <12
         std   <0
         ldd   <14
         std   <2
         rts

mh0:     lda   <1             ; -> <12:<15
         ldb   <3
         mul
         std   <14
         lda   <0
         ldb   <2
         mul
         std   <12
         lda   <1
         ldb   <2
         mul
         addd  <13
         std   <13
         bcc   mh3
         inc   <12
mh3:     lda   <0
         ldb   <3
         mul
         addd  <13
         std   <13
         bcc   mh4
         inc   <12
mh4:     rts
