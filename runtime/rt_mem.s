; rt_mem.s -- memcpy (doremi-kintex、2026-12-18)
;
; void *memcpy(void *dst, const void *src, size_t n)   dst = <0..3、src = <4..7、n = <8..11 (どれも 32bit、物理アドレス)
;   写し元をページ 13、写し先をページ 14 に別々に張り (MMR のアドレスの口、rt_derefk.s と同じ)、どちらかが 4KB の
;   境目に来るまでを 1 かたまりとして ldd ,x++ / std ,y++ で写す (端数の 1 バイトは最後に)。かたまりごとに張り直す。
;   重なりは考えない (C の memcpy と同じ)。返す値 (<0..3 = dst) はそのまま。D / X / CC を壊す。Y / U は保つ。
;   ページ 13 / 14 は書き換わる。
;   sw/donut: テキスト VRAM へ 1 行ずつ写すため (1 マスごとの deref だと 1 枚 20ms)
         section .text
         export  memcpy
MADDR    equ  $FF80
MLOG     equ  $FF84
PSEL     equ  $FF87
; スタックの作業場所 (pshs の後、S から): 0 src(4) 4 dst(4) 8 n(4) 12 chunk(2) 14 end(2)
mc_src   equ  0
mc_dst   equ  4
mc_n     equ  8
mc_ch    equ  12
mc_end   equ  14
memcpy:
         pshs y,u
         leas -16,s
         ldd  <4
         std  mc_src,s
         ldd  <6
         std  mc_src+2,s
         ldd  <0
         std  mc_dst,s
         ldd  <2
         std  mc_dst+2,s
         ldd  <8
         std  mc_n,s
         ldd  <10
         std  mc_n+2,s
mc_loop: ldd  mc_n,s
         bne  mc_go
         ldd  mc_n+2,s
         lbeq mc_done
mc_go:   ; chunk = min(n, 4096 - (src & $FFF), 4096 - (dst & $FFF))
         ldd  mc_src+2,s
         anda #$0F
         coma
         comb
         addd #4097          ; = 4096 - (src & $FFF)
         std  mc_ch,s
         ldd  mc_dst+2,s
         anda #$0F
         coma
         comb
         addd #4097
         cmpd mc_ch,s
         bhs  mc_c1
         std  mc_ch,s
mc_c1:   ldd  mc_n,s          ; n の上が 0 で下が chunk より小さければ n
         bne  mc_c2
         ldd  mc_n+2,s
         cmpd mc_ch,s
         bhs  mc_c2
         std  mc_ch,s
mc_c2:   ; 写し元 -> ページ 13
         ldd  mc_src,s
         std  MADDR
         ldb  #13
         stb  PSEL
         ldd  mc_src+2,s
         std  MADDR+2
         ldx  MLOG
         ; 写し先 -> ページ 14
         ldd  mc_dst,s
         std  MADDR
         ldb  #14
         stb  PSEL
         ldd  mc_dst+2,s
         std  MADDR+2
         ldy  MLOG
         ; end = Y + (chunk & ~1)
         ldd  mc_ch,s
         andb #$FE
         cmpd #0             ; (andb の Z は下の 8bit だけ)
         beq  mc_odd
         leau d,y
         stu  mc_end,s
mc_w:    ldd  ,x++
         std  ,y++
         cmpy mc_end,s
         bne  mc_w
mc_odd:  ldb  mc_ch+1,s
         lsrb
         bcc  mc_adv
         lda  ,x+
         sta  ,y+
mc_adv:  ; src += chunk、dst += chunk、n -= chunk
         ldd  mc_src+2,s
         addd mc_ch,s
         std  mc_src+2,s
         bcc  mc_a1
         ldd  mc_src,s
         addd #1
         std  mc_src,s
mc_a1:   ldd  mc_dst+2,s
         addd mc_ch,s
         std  mc_dst+2,s
         bcc  mc_a2
         ldd  mc_dst,s
         addd #1
         std  mc_dst,s
mc_a2:   ldd  mc_n+2,s
         subd mc_ch,s
         std  mc_n+2,s
         bcc  mc_a3
         ldd  mc_n,s
         subd #1
         std  mc_n,s
mc_a3:   lbra mc_loop
mc_done: ldb  #$1D            ; ページ 13 と 14 の組に戻す (rt_derefk.s の約束)
         stb  PSEL
         leas 16,s
         puls y,u,pc
