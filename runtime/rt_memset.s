; rt_memset.s -- __rt_memset / __rt_memmove (doremi-kintex、2026-12-21)
;
; コンパイラだけが呼ぶ (FR6809SelectionDAGInfo.cpp)。C の名前にしないのは、C で書いた memset の中のループが memset の
; 呼び出しに直されて自分を呼び続けるのを防ぐためと、int の幅 (16 / 32) で引数の場所が変わるため。
; MMR のアドレスの口を使う (rt_mem.s と同じ)。壊すのは D / X / CC / <0-<15 / ページ 13・14。Y / U / PSEL (= $1D) は保つ。
         section .text
         export  __rt_memset
         export  __rt_memmove
         import  memcpy
MADDR    equ  $FF80
MLOG     equ  $FF84
PSEL     equ  $FF87

; __rt_memset(dst = <0..3, n = <4..7, 値 = <8:<9 の下のバイト)
;   窓は 2 ページ続きなので、どこから始めても 4096 バイトまでは 1 回で張れる
__rt_memset:
         ldb  <9
         stb  <8              ; <8:<9 = 値を 2 つ
ms_lp:   ldd  <4
         bne  ms_full
         ldd  <6
         beq  ms_ret
         cmpd #4096
         blo  ms_have
ms_full: ldd  #4096
ms_have: std  <10             ; このかたまり
         ldd  <0
         std  MADDR
         ldd  <2
         std  MADDR+2
         ldx  MLOG
         ldd  <10
         addd MLOG
         std  <12             ; 終わり
         ldb  <11
         lsrb
         bcc  ms_even
         lda  <9
         sta  ,x+
ms_even: andb #7              ; 16 バイトに足りない分の語の数
         beq  ms_16
         stb  <14
         ldd  <8
ms_w:    std  ,x++
         dec  <14
         bne  ms_w
ms_16:   cmpx <12
         beq  ms_adv
         ldd  <8
ms_w8:   std  ,x++
         std  ,x++
         std  ,x++
         std  ,x++
         std  ,x++
         std  ,x++
         std  ,x++
         std  ,x++
         cmpx <12
         bne  ms_w8
ms_adv:  ldd  <2
         addd <10
         std  <2
         bcc  ms_n
         ldd  <0
         addd #1
         std  <0
ms_n:    ldd  <6
         subd <10
         std  <6
         bcc  ms_lp
         ldd  <4
         subd #1
         std  <4
         bra  ms_lp
ms_ret:  rts

; __rt_memmove(dst = <0..3, src = <4..7, n = <8..11): 重なっていて dst が後ろの時だけ、後ろから写す
__rt_memmove:
         ldd  <2
         subd <6
         std  <14
         ldd  <0
         sbcb <5
         sbca <4
         std  <12             ; dst - src (符号なし)
         ldd  <14
         cmpd <10
         ldd  <12
         sbcb <9
         sbca <8
         lbhs memcpy          ; n 以上離れている (dst が前なら大きな数になる): 前からでよい
         pshs y
         ; <0..3 = dst の最後のバイト、<4..7 = src の最後のバイト (n > 0)
         ldd  <2
         addd <10
         std  <2
         ldd  <0
         adcb <9
         adca <8
         std  <0
         ldd  <6
         addd <10
         std  <6
         ldd  <4
         adcb <9
         adca <8
         std  <4
         ldd  <2
         bne  mv_d1
         ldx  <0
         leax -1,x
         stx  <0
mv_d1:   subd #1
         std  <2
         ldd  <6
         bne  mv_s1
         ldx  <4
         leax -1,x
         stx  <4
mv_s1:   subd #1
         std  <6
mv_lp:   ; かたまり = min(n、どちらもそのページの頭まで)
         ldd  <6
         anda #$0F
         addd #1
         std  <12
         ldd  <2
         anda #$0F
         addd #1
         cmpd <12
         bhs  mv_c1
         std  <12
mv_c1:   ldd  <8
         bne  mv_go
         ldd  <10
         cmpd <12
         bhs  mv_go
         std  <12
mv_go:   ldd  <4
         std  MADDR
         ldb  #13
         stb  PSEL
         ldd  <6
         std  MADDR+2
         ldx  MLOG
         leax 1,x
         ldd  <0
         std  MADDR
         ldb  #14
         stb  PSEL
         ldd  <2
         std  MADDR+2
         ldy  MLOG
         leay 1,y
         tfr  x,d
         subd <12
         std  <14             ; X の終わり
         ldb  <13
         lsrb
         bcc  mv_ev
         lda  ,-x
         sta  ,-y
mv_ev:   cmpx <14
         beq  mv_adv
mv_w:    ldd  ,--x
         std  ,--y
         cmpx <14
         bne  mv_w
mv_adv:  ldd  <2
         subd <12
         std  <2
         bcc  mv_a1
         ldd  <0
         subd #1
         std  <0
mv_a1:   ldd  <6
         subd <12
         std  <6
         bcc  mv_a2
         ldd  <4
         subd #1
         std  <4
mv_a2:   ldd  <10
         subd <12
         std  <10
         bcc  mv_a3
         ldd  <8
         subd #1
         std  <8
mv_a3:   ldd  <8
         bne  mv_lp1
         ldd  <10
         beq  mv_done
mv_lp1:  lbra mv_lp
mv_done: ldb  #$1D
         stb  PSEL
         puls y,pc
