; rt_divhi.s -- 16-bit divide / modulo, signed + unsigned (selective cluster).
;
; libgcc names. VM ABI: a = R0 (<0:<1, big-endian), b = R1 (<2:<3) -> result R0.
; Combined shift-subtract restoring division (host-verified against the C
; operators, exhaustive 16-bit sweep). Signed wrappers take the absolute value,
; divide, then fix the sign to match C truncation toward zero. __udivmodhi is
; private to this cluster (shared by the four entries).

         section .text
         export  __udivhi3
         export  __umodhi3
         export  __divhi3
         export  __modhi3

; --- 16-bit unsigned divmod core: <0:<1 = quot(out, = N in), <2:<3 = divisor,
;     <4:<5 = rem(out), <6 = loop counter. ----------------------------------
__udivmodhi:
         clra
         clrb
         std   <4             ; rem = 0
         ldb   #16
         stb   <6
udmh1:
         asl   <1             ; {rem:quot} <<= 1  (quot lo byte first)
         rol   <0
         rol   <5
         rol   <4
         ldd   <4             ; rem
         subd  <2             ; rem - divisor
         bcs   udmh2          ; rem < divisor -> no subtract
         std   <4             ; rem -= divisor
         inc   <1             ; quot bit0 = 1
udmh2:
         dec   <6
         bne   udmh1
         rts

__udivhi3:
         jsr   __udivmodhi
         rts                  ; quotient already in <0:<1

__umodhi3:
         jsr   __udivmodhi
         ldd   <4             ; remainder -> R0
         std   <0
         rts

__divhi3:
         lda   <0
         eora  <2             ; bit7 = sign(a) ^ sign(b)
         pshs  a
         tst   <0
         bpl   dhi1
         ldd   #0
         subd  <0
         std   <0             ; a = -a
dhi1:
         tst   <2
         bpl   dhi2
         ldd   #0
         subd  <2
         std   <2             ; b = -b
dhi2:
         jsr   __udivmodhi
         puls  a
         tsta
         bpl   dhi3
         ldd   #0
         subd  <0
         std   <0             ; quot = -quot
dhi3:
         rts

__modhi3:
         lda   <0
         pshs  a              ; sign(a)
         tst   <0
         bpl   mhi1
         ldd   #0
         subd  <0
         std   <0
mhi1:
         tst   <2
         bpl   mhi2
         ldd   #0
         subd  <2
         std   <2
mhi2:
         jsr   __udivmodhi
         ldd   <4             ; rem -> R0
         std   <0
         puls  a
         tsta
         bpl   mhi3
         ldd   #0
         subd  <0
         std   <0             ; rem = -rem
mhi3:
         rts
