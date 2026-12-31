; rt_muldi.s -- 64x64 -> low 64 multiply (selective-linking cluster).
;
; libgcc name; the backend emits 'jsr __muldi3' for an i64 multiply that did
; not strength-reduce. VM ABI: a = Q0 (<0:<7, big-endian a3:a2:a1:a0, each a
; 16-bit limb, a3 most significant), b = Q1 (<8:<15) -> result Q0 (<0:<7).
;
; Schoolbook over four 16-bit limbs, keeping only the low 64 bits:
;   low64 = sum over i+j<4 of (a_i * b_j) << 16*(i+j).
; Each 16x16->32 partial is __umul16 (private, = rt_mulsi's __umul1632). The
; weight-3 column only needs the low 16 bits of its products (they land in
; bits 48..63), so those reuse the low half of the 32-bit product.
;
; Scratch is confined to R0..R15 (<0:<31>), all caller-saved in the VM ABI;
; R16..R31 are callee-saved so we must not touch them. Layout:
;   acc   <0:<7>   (also the Q0 result; <0 is most significant)
;   umul  A=<8:<9> B=<10:<11> -> P=<12:<15>
;   acopy <16:<23>  bcopy <24:<31>     -- wait, R8..R15 only; see below.
;
; R0..R15 = <0:<31>. We need acc(8) + umul work(8) + a copy(8) + b copy(8) =
; 32 bytes = exactly <0:<31>. acc reuses the incoming a slot after a is copied
; out; the umul work slot reuses incoming b after b is copied out.
;   a copy -> <16:<23>, b copy -> <24:<31>, then zero acc <0:<7>, then products.

         section .text
         export  __muldi3

; --- 16x16 -> 32 unsigned: A=<8:<9> * B=<10:<11> -> <12:<13:<14:<15> (big-end,
;     <12 MSB .. <15 LSB). Clobbers D, CC. Private helper.
__umul16:
         lda   <9
         ldb   <11
         mul                  ; D = Al*Bl
         std   <14            ; low product
         lda   <8
         ldb   <10
         mul                  ; D = Ah*Bh
         std   <12            ; high product
         lda   <9
         ldb   <10
         mul                  ; D = Al*Bh (weight 2^8)
         addd  <13
         std   <13
         bcc   um1
         inc   <12
um1:
         lda   <8
         ldb   <11
         mul                  ; D = Ah*Bl (weight 2^8)
         addd  <13
         std   <13
         bcc   um2
         inc   <12
um2:
         rts

; --- add P(<12:<15>) into acc at weight 0 (acc<4:<7>), carry up to <0>.
addw0:
         lda   <7
         adda  <15
         sta   <7
         lda   <6
         adca  <14
         sta   <6
         lda   <5
         adca  <13
         sta   <5
         lda   <4
         adca  <12
         sta   <4
         lda   <3
         adca  #0
         sta   <3
         lda   <2
         adca  #0
         sta   <2
         lda   <1
         adca  #0
         sta   <1
         lda   <0
         adca  #0
         sta   <0
         rts

; --- add P(<12:<15>) into acc at weight 1 (acc<2:<5>), carry up to <0>.
addw1:
         lda   <5
         adda  <15
         sta   <5
         lda   <4
         adca  <14
         sta   <4
         lda   <3
         adca  <13
         sta   <3
         lda   <2
         adca  <12
         sta   <2
         lda   <1
         adca  #0
         sta   <1
         lda   <0
         adca  #0
         sta   <0
         rts

; --- add P(<12:<15>) into acc at weight 2 (acc<0:<3>); carry out discarded.
addw2:
         lda   <3
         adda  <15
         sta   <3
         lda   <2
         adca  <14
         sta   <2
         lda   <1
         adca  <13
         sta   <1
         lda   <0
         adca  <12
         sta   <0
         rts

; --- add low16 of P (<14:<15>) into acc at weight 3 (acc<0:<1>); discard carry.
addw3:
         lda   <1
         adda  <15
         sta   <1
         lda   <0
         adca  <14
         sta   <0
         rts

; --- __muldi3 : a=Q0 (<0:<7), b=Q1 (<8:<15) -> low64 in Q0 (<0:<7).
__muldi3:
         ; copy a -> <16:<23>, b -> <24:<31> (before we reuse <0:<15>).
         ldd   <0
         std   <16
         ldd   <2
         std   <18
         ldd   <4
         std   <20
         ldd   <6
         std   <22
         ldd   <8
         std   <24
         ldd   <10
         std   <26
         ldd   <12
         std   <28
         ldd   <14
         std   <30
         ; zero accumulator <0:<7>.
         ldd   #0
         std   <0
         std   <2
         std   <4
         std   <6
         ; limbs (high byte offsets): a0=<22 a1=<20 a2=<18 a3=<16
         ;                            b0=<30 b1=<28 b2=<26 b3=<24
         ; weight 0: a0*b0
         ldd   <22
         std   <8
         ldd   <30
         std   <10
         jsr   __umul16
         jsr   addw0
         ; weight 1: a0*b1 + a1*b0
         ldd   <22
         std   <8
         ldd   <28
         std   <10
         jsr   __umul16
         jsr   addw1
         ldd   <20
         std   <8
         ldd   <30
         std   <10
         jsr   __umul16
         jsr   addw1
         ; weight 2: a0*b2 + a1*b1 + a2*b0
         ldd   <22
         std   <8
         ldd   <26
         std   <10
         jsr   __umul16
         jsr   addw2
         ldd   <20
         std   <8
         ldd   <28
         std   <10
         jsr   __umul16
         jsr   addw2
         ldd   <18
         std   <8
         ldd   <30
         std   <10
         jsr   __umul16
         jsr   addw2
         ; weight 3 (low 16 only): a0*b3 + a1*b2 + a2*b1 + a3*b0
         ldd   <22
         std   <8
         ldd   <24
         std   <10
         jsr   __umul16
         jsr   addw3
         ldd   <20
         std   <8
         ldd   <26
         std   <10
         jsr   __umul16
         jsr   addw3
         ldd   <18
         std   <8
         ldd   <28
         std   <10
         jsr   __umul16
         jsr   addw3
         ldd   <16
         std   <8
         ldd   <30
         std   <10
         jsr   __umul16
         jsr   addw3
         ; result already in acc <0:<7> = Q0.
         rts
