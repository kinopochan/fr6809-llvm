; rt_mulhi.s -- 16x16 -> low 16 multiply (selective-linking cluster).
;
; libgcc name; the backend emits 'jsr __mulhi3' for an i16 multiply that did not
; strength-reduce. VM ABI: a = R0 (<0:<1, big-endian ah:al), b = R1 (<2:<3);
; result -> R0. Clobbers D, CC and the hw stack only.
;   (ah:al)*(bh:bl) low 16 = al*bl + ((al*bh + ah*bl) & 0xFF) << 8
; built from three 8x8 MULs (the 6809's only multiply: A*B -> D).
; Also pulled in transitively by __mulsi3 (rt_mulsi.s).

         section .text
         export  __mulhi3

__mulhi3:
         lda  <1            ; al
         ldb  <2            ; bh
         mul                ; D = al*bh
         pshs b             ; save (al*bh) low byte
         lda  <0            ; ah  (read before <0 is overwritten)
         ldb  <3            ; bl
         mul                ; D = ah*bl
         addb ,s+           ; B = (ah*bl).lo + (al*bh).lo  = cross
         pshs b
         lda  <1            ; al
         ldb  <3            ; bl
         mul                ; D = al*bl  (the 16-bit base product)
         adda ,s+           ; high byte += cross
         std  <0            ; result
         rts
