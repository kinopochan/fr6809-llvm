; rt_segjmp.s -- __segjmp: a branch to another part of a function larger than the window (farlink.py split_far).
;       jsr __segjmp / fdb first block / fcb pages / fdb address
; Keeps D, X, Y, U and CC. __farwin_core's caller-side save covers the pages: the part a function is entered
; in has as many pages as any of its parts. (2026-12-20)

CWIN_E0  equ  $FF20+3*2                ; MMR entry of the first window page ($3000), as in rt_farcall.s
FCNT     equ  $4B                      ; its page counter

         section .text
         export  __segjmp
__segjmp:
         pshs cc,d,x,u             ; CC 0, D 1, X 3, U 5, return address (= the three values) 7
         ldu  7,s
         ldx  ,u                   ; read it all before the window changes
         ldb  2,u
         stb  <FCNT
         ldd  3,u
         std  7,s                  ; rts goes there
         ldu  #CWIN_E0
segj_loop:
         stx  ,u++
         leax 1,x
         dec  <FCNT
         bne  segj_loop
         puls cc,d,x,u,pc
