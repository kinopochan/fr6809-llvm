; rt_farcall.s -- far-call trampoline (selective-linking cluster of fr6809_rt).
;
; The 6809 fetches through the same MMR table as data, so resident code is
; bounded by the identity-mapped part of the 64 KB logical map. A far function
; lives in a physical block above that map; to run it we page its block(s) into
; a reserved logical code window ($3000-$CFFF) and jsr into the window.
; __farcall is the resident trampoline that does this and restores the window on
; return, so the call is transparent to the VM ABI. The MMR table is readable
; (page15=I/O resident), so the trampoline saves the window's current blocks on
; the hw stack, installs the callee's, calls, and restores -- which makes
; far->far nesting reentrant for free. __farwin_core is private to this cluster.
;
;   __farcall          : X = start physical block (direct far call, link const).
;   __farcall_indirect : X = DP addr of a 4-byte big-endian 32-bit phys code ptr
;                        (function pointer; residency resolved at runtime).
; Both preserve everything but D, X, CC and the code-window pages (Y is saved).
; U is used as scratch internally but saved/restored, so it is preserved too.

CWIN_PG0  equ  3                     ; first code-window logical page
CWIN_BASE equ  CWIN_PG0*$1000        ; = $3000 (far functions are linked here)
         ifndef MAXPG
MAXPG     equ  10                    ; code-window size in 4 KB pages (max far fn); farlink.py passes it
         endc
MMRTBL    equ  $FF20                 ; memory-mapped MMR table, entry p at +2*p
CWIN_E0   equ  MMRTBL+CWIN_PG0*2     ; table entry for the first window page

; 2026-07-12: grew from CWIN_PG0=9/MAXPG=4 (pages 9-12, $9000-$CFFF) to
; CWIN_PG0=3/MAXPG=10 (pages 3-12, $3000-$CFFF) once the resident footprint
; (crt0 + per-far-fn thunks + the mul/div/fp16 runtime library) was measured
; at ~1.2 KB -- pages 1-2 are ample headroom for that, freeing pages 3-8 to
; grow the far-function code window instead of sitting unused.

         section .text
         export  __farcall
         export  __farcall_indirect
         export  __farcall_1
         export  __farcall_2
         export  __farcall_3
         export  __farcall_4
         export  __farcall_5
         export  __farcall_6
         export  __farcall_7
         export  __farcall_8
         export  __farcall_9
         export  __farcall_10

;; 2026-11-23: install only the callee's own N pages (B = N, from the thunk: the link driver knows
;; each function's block count), not all MAXPG, and drop the MODBASE save/compute/restore (nothing reads
;; MODBASE any more: SETptr no longer adds it, far symbols resolve to __phys at link time). A 1-block
;; callee now costs one MMR save/install/restore instead of ten. Function pointers (size unknown) still
;; install MAXPG. FCNT is a DP scratch byte used only inside the install / restore loops, never live
;; across the jsr, so far->far nesting is still reentrant.
FCNT     equ  $4B                    ; DP scratch: page counter (crt0/farcrt0 reserve $40-$4B)

; --- shared core: X = start block, Y = window entry address, B = pages (1..MAXPG). Pages the N window
;     pages to blocks X.., jsr's Y, restores those N pages, rts. Reentrant.
__farwin_core:
         pshs u
         stb  <FCNT
         ldu  #CWIN_E0
winstall_loop:
         ldd  ,u                   ; old block# for this window page
         pshs d
         stx  ,u                   ; install the callee's block
         leax 1,x
         leau 2,u
         dec  <FCNT
         bne  winstall_loop
         tfr  u,d                  ; N = (U - CWIN_E0) / 2, kept on the stack for the restore
         subd #CWIN_E0
         lsrb
         pshs d                    ; (2 bytes: S stays even, as the ABI promises. With `pshs b` the callee ran
                                   ;  on an odd S and va_arg rounded its pointer up by one, 2026-12-19)
         jsr  ,y                   ; enter the far function in the window
         ; --- restore the N pages in reverse order (hw stack is LIFO) ---
         puls d
         stb  <FCNT
         clra
         lslb
         addd #CWIN_E0-2
         tfr  d,u                  ; U = entry of the last installed page
winrestore_loop:
         puls d
         std  ,u
         leau -2,u
         dec  <FCNT
         bne  winrestore_loop
         puls u                     ; restore caller's U
         rts

; __farcall_<N>: what the thunks jump to, X = start block (2026-12-19: with the page count here instead
; of in the thunk, a thunk is 6 bytes instead of 8 -- DOOM has ~800 of them in the 8 KB of resident space).
__farcall_10: ldb #10
         bra  __farcall
__farcall_9: ldb  #9
         bra  __farcall
__farcall_8: ldb  #8
         bra  __farcall
__farcall_7: ldb  #7
         bra  __farcall
__farcall_6: ldb  #6
         bra  __farcall
__farcall_5: ldb  #5
         bra  __farcall
__farcall_4: ldb  #4
         bra  __farcall
__farcall_3: ldb  #3
         bra  __farcall
__farcall_2: ldb  #2
         bra  __farcall
__farcall_1: ldb  #1                  ; (by far the most common: falls through)
__farcall:                           ; X = far function start block, B = its pages (thunk)
         pshs y                      ; keep Y (callee-saved) transparent
         ldy  #CWIN_BASE             ; entry = window base
         jsr  __farwin_core
         puls y
         rts

__farcall_indirect:                  ; X = DP addr of 4-byte big-endian phys ptr
         ldd  ,x                     ; A=b0=addr[31:24], B=b1=addr[23:16]
         bne  fci_far                ; phys >= $10000 -> far
         ldx  2,x                    ; resident: X = addr[15:0] (= logical addr)
         jmp  ,x                     ; call directly (tail); args pass through
fci_far:
         pshs y                      ; keep Y transparent
         ldb  ,x                     ; addr[31:28] = the function's size in pages, put there by farlink.py
         lsrb                        ;  (0 = unknown). 2026-12-19: every indirect call used to page the whole window
         lsrb
         lsrb
         lsrb
         stb  <FCNT
         ; --- entry = CWIN_BASE | addr[11:0] (callee's first byte is in block0) ---
         ldd  2,x                    ; D = b2:b3 = addr[15:0]
         anda #$0F                   ; A = addr[11:8]
         ora  #CWIN_BASE/256         ; D = CWIN_BASE | addr[11:0]
         tfr  d,y                    ; Y = window entry address
         ; --- start block = phys[27:12] from b0,b1,b2 (X still = ptr DP addr) ---
         ldb  2,x                    ; B = b2
         lsrb
         lsrb
         lsrb
         lsrb                        ; B = b2>>4
         lda  1,x                    ; A = b1
         asla
         asla
         asla
         asla                        ; A = b1<<4
         pshs a
         orb  ,s+                    ; B = (b1<<4)|(b2>>4) = block[7:0]
         lda  1,x
         lsra
         lsra
         lsra
         lsra                        ; A = b1>>4
         pshs b                      ; save block[7:0]
         ldb  ,x                     ; B = b0
         andb #$0F                   ; b0[3:0] = addr[27:24] (28-bit PA)
         aslb
         aslb
         aslb
         aslb                        ; B = (b0&$F)<<4
         pshs b
         ora  ,s+                    ; A = (b1>>4)|((b0&$F)<<4) = block[15:8]
         puls b                      ; D = start block (16-bit)
         tfr  d,x                    ; X = start block
         ldb  <FCNT
         bne  fci_go
         ldb  #MAXPG                 ; size unknown: page the whole window
fci_go:
         jsr  __farwin_core          ; page in, jsr ,y, restore
         puls y
         rts
