; softdf.py > softdf.s -- double の足し算・引き算・掛け算 (__adddf3 / __subdf3 / __muldf3) を 6809 で (2026-12-21)。
;
; 答えは compiler-rt の C 版とビット単位で同じ: 最近接偶数への丸め、非正規数、無限大、NaN (a が先、quiet ビットを立てて
; 返す)、0 の符号。引き算は compiler-rt と同じく b の符号を変えて足す。
;
; 遠い関数 3 つ (llc の出力と同じ書式なので farlink がそのまま扱う。常駐に置くには 2 KB を超える)。それぞれが下請けの写しを持つ。
;
; VM の約束: a = <0..<7 (上位から)、b = <8..<15、答え = <0..<7。使うのは呼ぶ側が壊れてよい <0..<31 と D, X, CC。
;
; 丸めの共通部 (rpack) の入力: M = <0..<7 (先頭の 1 は bit 60 = <0 の bit 4、その下 8 bit が丸め用、最下位 bit は
; はみ出したビットの印)、E = <24:<25 (値 = M / 2^60 * 2^(E - 1023))、符号 = <26 ($80 か 0)。

	.section	.text.__adddf3,"ax",@progbits
	.globl	__adddf3
	.p2align	1
	.type	__adddf3,@function
__adddf3:
	ldd	<0
	anda	#$7F
	cmpd	#$7FF0
	lbhs	.Ladddf3_asp
	cmpd	#$0010
	bhs	.Lsd1
	cmpd	#0
	bne	.Lsd1
	ldd	<2
	bne	.Lsd1
	ldd	<4
	bne	.Lsd1
	ldd	<6
	lbeq	.Ladddf3_asp
.Lsd1:
	ldd	<8
	anda	#$7F
	cmpd	#$7FF0
	lbhs	.Ladddf3_asp
	cmpd	#$0010
	bhs	.Lsd2
	cmpd	#0
	bne	.Lsd2
	ldd	<10
	bne	.Lsd2
	ldd	<12
	bne	.Lsd2
	ldd	<14
	lbeq	.Ladddf3_asp
.Lsd2:
	ldd	<8
	anda	#$7F
	std	<16
	ldd	<0
	anda	#$7F
	cmpd	<16
	bhi	.Lsd3
	blo	.Lsd4
	ldd	<2
	cmpd	<10
	bhi	.Lsd3
	blo	.Lsd4
	ldd	<4
	cmpd	<12
	bhi	.Lsd3
	blo	.Lsd4
	ldd	<6
	cmpd	<14
	bhs	.Lsd3
.Lsd4:
	ldd	<0
	ldx	<8
	std	<8
	stx	<0
	ldd	<2
	ldx	<10
	std	<10
	stx	<2
	ldd	<4
	ldx	<12
	std	<12
	stx	<4
	ldd	<6
	ldx	<14
	std	<14
	stx	<6
.Lsd3:
	lda	<0
	anda	#$80
	sta	<26
	eora	<8
	anda	#$80
	sta	<27
	ldd	<0
	anda	#$7F
	lsra
	rorb
	lsra
	rorb
	lsra
	rorb
	lsra
	rorb
	cmpd	#0
	bne	.Lsd5
	ldd	#1
	std	<24
	ldd	<1
	anda	#$0F
	bra	.Lsd6
.Lsd5:
	std	<24
	ldd	<1
	anda	#$0F
	ora	#$10
.Lsd6:
	std	<0
	ldd	<3
	std	<2
	ldd	<5
	std	<4
	lda	<7
	clrb
	std	<6
	ldd	<8
	anda	#$7F
	lsra
	rorb
	lsra
	rorb
	lsra
	rorb
	lsra
	rorb
	cmpd	#0
	bne	.Lsd7
	ldd	#1
	std	<16
	ldd	<9
	anda	#$0F
	bra	.Lsd8
.Lsd7:
	std	<16
	ldd	<9
	anda	#$0F
	ora	#$10
.Lsd8:
	std	<8
	ldd	<11
	std	<10
	ldd	<13
	std	<12
	lda	<15
	clrb
	std	<14
	ldd	<24
	subd	<16
	beq	.Lsd9
	cmpd	#64
	blo	.Lsd10
	ldb	#64
.Lsd10:
	stb	<28
	jsr	.Ladddf3_shr8
.Lsd9:
	tst	<27
	bmi	.Lsd11
	ldd	<6
	addd	<14
	std	<6
	ldd	<4
	adcb	<13
	adca	<12
	std	<4
	ldd	<2
	adcb	<11
	adca	<10
	std	<2
	ldd	<0
	adcb	<9
	adca	<8
	std	<0
	bita	#$20
	beq	.Lsd12
	lsr	<0
	ror	<1
	ror	<2
	ror	<3
	ror	<4
	ror	<5
	ror	<6
	ror	<7
	bcc	.Lsd16
	lda	<7
	ora	#1
	sta	<7
.Lsd16:
	ldd	<24
	addd	#1
	std	<24
.Lsd12:
	jmp	.Ladddf3_rpack
.Lsd11:
	ldd	<6
	subd	<14
	std	<6
	ldd	<4
	sbcb	<13
	sbca	<12
	std	<4
	ldd	<2
	sbcb	<11
	sbca	<10
	std	<2
	ldd	<0
	sbcb	<9
	sbca	<8
	std	<0
	bne	.Lsd13
	ldd	<2
	bne	.Lsd13
	ldd	<4
	bne	.Lsd13
	ldd	<6
	bne	.Lsd13
	rts
.Lsd13:
.Lsd14:
	lda	<0
	bne	.Lsd15
	lda	<1
	cmpa	#$10
	bhs	.Lsd15
	ldd	<1
	std	<0
	ldd	<3
	std	<2
	ldd	<5
	std	<4
	lda	<7
	clrb
	std	<6
	ldd	<24
	subd	#8
	std	<24
	bra	.Lsd14
.Lsd15:
	lda	<0
	bita	#$10
	lbne	.Ladddf3_rpack
	asl	<7
	rol	<6
	rol	<5
	rol	<4
	rol	<3
	rol	<2
	rol	<1
	rol	<0
	ldd	<24
	subd	#1
	std	<24
	bra	.Lsd15
.Ladddf3_asp:
	jsr	.Ladddf3_cls8
	stb	<17
	jsr	.Ladddf3_cls0
	stb	<16
	cmpb	#3
	bne	.Lsd17
	lda	<1
	ora	#8
	sta	<1
	rts
.Lsd17:
	lda	<17
	cmpa	#3
	bne	.Lsd18
	ldd	<8
	std	<0
	ldd	<10
	std	<2
	ldd	<12
	std	<4
	ldd	<14
	std	<6
	lda	<1
	ora	#8
	sta	<1
	rts
.Lsd18:
	lda	<16
	cmpa	#2
	bne	.Lsd19
	lda	<17
	cmpa	#2
	bne	.Ladddf3_rts
	lda	<0
	eora	<8
	bpl	.Ladddf3_rts
	jmp	.Ladddf3_qnan
.Lsd19:
	lda	<17
	cmpa	#2
	beq	.Lsd21
	lda	<16
	bne	.Lsd20
	lda	<17
	bne	.Lsd21
	lda	<0
	anda	<8
	sta	<0
	rts
.Lsd20:
	rts
.Lsd21:
	ldd	<8
	std	<0
	ldd	<10
	std	<2
	ldd	<12
	std	<4
	ldd	<14
	std	<6
.Ladddf3_rts:
	rts
.Ladddf3_rpack:
	ldd	<24
	cmpd	#$7FF
	lbge	.Ladddf3_inf
	cmpd	#0
	bgt	.Ladddf3_nrm
	coma
	comb
	addd	#2
	cmpd	#64
	blo	.Ladddf3_cnt
	ldb	#64
.Ladddf3_cnt:
	stb	<28
	jsr	.Ladddf3_shr0
	clra
	clrb
	bra	.Ladddf3_pk
.Ladddf3_nrm:
	subd	#1
.Ladddf3_pk:
	aslb
	rola
	aslb
	rola
	aslb
	rola
	aslb
	rola
	addb	<0
	adca	#0
	std	<30
	ldb	<7
	stb	<27
	ldd	<5
	std	<6
	ldd	<3
	std	<4
	ldd	<1
	std	<2
	ldd	<30
	ora	<26
	std	<0
	ldb	<27
	cmpb	#$80
	bhi	.Ladddf3_up
	bne	.Ladddf3_done
	ldb	<7
	lsrb
	bcc	.Ladddf3_done
.Ladddf3_up:
	ldd	<6
	addd	#1
	std	<6
	bcc	.Ladddf3_done
	ldd	<4
	addd	#1
	std	<4
	bcc	.Ladddf3_done
	ldd	<2
	addd	#1
	std	<2
	bcc	.Ladddf3_done
	ldd	<0
	addd	#1
	std	<0
.Ladddf3_done:
	rts
.Ladddf3_inf:
	lda	<26
	ora	#$7F
	ldb	#$F0
	std	<0
	ldd	#0
	std	<2
	std	<4
	std	<6
	rts
.Ladddf3_qnan:
	ldd	#$7FF8
	std	<0
	ldd	#0
	std	<2
	std	<4
	std	<6
	rts
.Ladddf3_shr0:
	clr	<29
	ldb	<28
	cmpb	#64
	blo	.Lsd23
	lda	<0
	ora	<1
	ora	<2
	ora	<3
	ora	<4
	ora	<5
	ora	<6
	ora	<7
	sta	<29
	ldd	#0
	std	<0
	std	<2
	std	<4
	std	<6
	bra	.Lsd27
.Lsd23:
	cmpb	#8
	blo	.Lsd24
	lda	<29
	ora	<7
	sta	<29
	ldd	<5
	std	<6
	ldd	<3
	std	<4
	ldd	<1
	std	<2
	lda	<0
	sta	<1
	clr	<0
	ldb	<28
	subb	#8
	stb	<28
	bra	.Lsd23
.Lsd24:
	tstb
	beq	.Lsd27
.Lsd25:
	lsr	<0
	ror	<1
	ror	<2
	ror	<3
	ror	<4
	ror	<5
	ror	<6
	ror	<7
	bcc	.Lsd26
	lda	#1
	sta	<29
.Lsd26:
	decb
	bne	.Lsd25
.Lsd27:
	lda	<29
	beq	.Lsd28
	lda	<7
	ora	#1
	sta	<7
.Lsd28:
	rts
.Ladddf3_shr8:
	clr	<29
	ldb	<28
	cmpb	#64
	blo	.Lsd30
	lda	<8
	ora	<9
	ora	<10
	ora	<11
	ora	<12
	ora	<13
	ora	<14
	ora	<15
	sta	<29
	ldd	#0
	std	<8
	std	<10
	std	<12
	std	<14
	bra	.Lsd34
.Lsd30:
	cmpb	#8
	blo	.Lsd31
	lda	<29
	ora	<15
	sta	<29
	ldd	<13
	std	<14
	ldd	<11
	std	<12
	ldd	<9
	std	<10
	lda	<8
	sta	<9
	clr	<8
	ldb	<28
	subb	#8
	stb	<28
	bra	.Lsd30
.Lsd31:
	tstb
	beq	.Lsd34
.Lsd32:
	lsr	<8
	ror	<9
	ror	<10
	ror	<11
	ror	<12
	ror	<13
	ror	<14
	ror	<15
	bcc	.Lsd33
	lda	#1
	sta	<29
.Lsd33:
	decb
	bne	.Lsd32
.Lsd34:
	lda	<29
	beq	.Lsd35
	lda	<15
	ora	#1
	sta	<15
.Lsd35:
	rts
.Ladddf3_cls0:
	ldd	<0
	anda	#$7F
	cmpd	#$7FF0
	blo	.Lsd36
	bhi	.Lsd37
	ldd	<2
	bne	.Lsd37
	ldd	<4
	bne	.Lsd37
	ldd	<6
	bne	.Lsd37
	ldb	#2
	rts
.Lsd37:
	ldb	#3
	rts
.Lsd36:
	cmpd	#0
	bne	.Lsd38
	ldd	<2
	bne	.Lsd38
	ldd	<4
	bne	.Lsd38
	ldd	<6
	bne	.Lsd38
	clrb
	rts
.Lsd38:
	ldb	#1
	rts
.Ladddf3_cls8:
	ldd	<8
	anda	#$7F
	cmpd	#$7FF0
	blo	.Lsd39
	bhi	.Lsd40
	ldd	<10
	bne	.Lsd40
	ldd	<12
	bne	.Lsd40
	ldd	<14
	bne	.Lsd40
	ldb	#2
	rts
.Lsd40:
	ldb	#3
	rts
.Lsd39:
	cmpd	#0
	bne	.Lsd41
	ldd	<10
	bne	.Lsd41
	ldd	<12
	bne	.Lsd41
	ldd	<14
	bne	.Lsd41
	clrb
	rts
.Lsd41:
	ldb	#1
	rts
.Lfunc_end0:
	.size	__adddf3, .Lfunc_end0-__adddf3

	.section	.text.__subdf3,"ax",@progbits
	.globl	__subdf3
	.p2align	1
	.type	__subdf3,@function
__subdf3:
	lda	<8
	eora	#$80
	sta	<8
	ldd	<0
	anda	#$7F
	cmpd	#$7FF0
	lbhs	.Lsubdf3_asp
	cmpd	#$0010
	bhs	.Lsd42
	cmpd	#0
	bne	.Lsd42
	ldd	<2
	bne	.Lsd42
	ldd	<4
	bne	.Lsd42
	ldd	<6
	lbeq	.Lsubdf3_asp
.Lsd42:
	ldd	<8
	anda	#$7F
	cmpd	#$7FF0
	lbhs	.Lsubdf3_asp
	cmpd	#$0010
	bhs	.Lsd43
	cmpd	#0
	bne	.Lsd43
	ldd	<10
	bne	.Lsd43
	ldd	<12
	bne	.Lsd43
	ldd	<14
	lbeq	.Lsubdf3_asp
.Lsd43:
	ldd	<8
	anda	#$7F
	std	<16
	ldd	<0
	anda	#$7F
	cmpd	<16
	bhi	.Lsd44
	blo	.Lsd45
	ldd	<2
	cmpd	<10
	bhi	.Lsd44
	blo	.Lsd45
	ldd	<4
	cmpd	<12
	bhi	.Lsd44
	blo	.Lsd45
	ldd	<6
	cmpd	<14
	bhs	.Lsd44
.Lsd45:
	ldd	<0
	ldx	<8
	std	<8
	stx	<0
	ldd	<2
	ldx	<10
	std	<10
	stx	<2
	ldd	<4
	ldx	<12
	std	<12
	stx	<4
	ldd	<6
	ldx	<14
	std	<14
	stx	<6
.Lsd44:
	lda	<0
	anda	#$80
	sta	<26
	eora	<8
	anda	#$80
	sta	<27
	ldd	<0
	anda	#$7F
	lsra
	rorb
	lsra
	rorb
	lsra
	rorb
	lsra
	rorb
	cmpd	#0
	bne	.Lsd46
	ldd	#1
	std	<24
	ldd	<1
	anda	#$0F
	bra	.Lsd47
.Lsd46:
	std	<24
	ldd	<1
	anda	#$0F
	ora	#$10
.Lsd47:
	std	<0
	ldd	<3
	std	<2
	ldd	<5
	std	<4
	lda	<7
	clrb
	std	<6
	ldd	<8
	anda	#$7F
	lsra
	rorb
	lsra
	rorb
	lsra
	rorb
	lsra
	rorb
	cmpd	#0
	bne	.Lsd48
	ldd	#1
	std	<16
	ldd	<9
	anda	#$0F
	bra	.Lsd49
.Lsd48:
	std	<16
	ldd	<9
	anda	#$0F
	ora	#$10
.Lsd49:
	std	<8
	ldd	<11
	std	<10
	ldd	<13
	std	<12
	lda	<15
	clrb
	std	<14
	ldd	<24
	subd	<16
	beq	.Lsd50
	cmpd	#64
	blo	.Lsd51
	ldb	#64
.Lsd51:
	stb	<28
	jsr	.Lsubdf3_shr8
.Lsd50:
	tst	<27
	bmi	.Lsd52
	ldd	<6
	addd	<14
	std	<6
	ldd	<4
	adcb	<13
	adca	<12
	std	<4
	ldd	<2
	adcb	<11
	adca	<10
	std	<2
	ldd	<0
	adcb	<9
	adca	<8
	std	<0
	bita	#$20
	beq	.Lsd53
	lsr	<0
	ror	<1
	ror	<2
	ror	<3
	ror	<4
	ror	<5
	ror	<6
	ror	<7
	bcc	.Lsd57
	lda	<7
	ora	#1
	sta	<7
.Lsd57:
	ldd	<24
	addd	#1
	std	<24
.Lsd53:
	jmp	.Lsubdf3_rpack
.Lsd52:
	ldd	<6
	subd	<14
	std	<6
	ldd	<4
	sbcb	<13
	sbca	<12
	std	<4
	ldd	<2
	sbcb	<11
	sbca	<10
	std	<2
	ldd	<0
	sbcb	<9
	sbca	<8
	std	<0
	bne	.Lsd54
	ldd	<2
	bne	.Lsd54
	ldd	<4
	bne	.Lsd54
	ldd	<6
	bne	.Lsd54
	rts
.Lsd54:
.Lsd55:
	lda	<0
	bne	.Lsd56
	lda	<1
	cmpa	#$10
	bhs	.Lsd56
	ldd	<1
	std	<0
	ldd	<3
	std	<2
	ldd	<5
	std	<4
	lda	<7
	clrb
	std	<6
	ldd	<24
	subd	#8
	std	<24
	bra	.Lsd55
.Lsd56:
	lda	<0
	bita	#$10
	lbne	.Lsubdf3_rpack
	asl	<7
	rol	<6
	rol	<5
	rol	<4
	rol	<3
	rol	<2
	rol	<1
	rol	<0
	ldd	<24
	subd	#1
	std	<24
	bra	.Lsd56
.Lsubdf3_asp:
	jsr	.Lsubdf3_cls8
	stb	<17
	jsr	.Lsubdf3_cls0
	stb	<16
	cmpb	#3
	bne	.Lsd58
	lda	<1
	ora	#8
	sta	<1
	rts
.Lsd58:
	lda	<17
	cmpa	#3
	bne	.Lsd59
	ldd	<8
	std	<0
	ldd	<10
	std	<2
	ldd	<12
	std	<4
	ldd	<14
	std	<6
	lda	<1
	ora	#8
	sta	<1
	rts
.Lsd59:
	lda	<16
	cmpa	#2
	bne	.Lsd60
	lda	<17
	cmpa	#2
	bne	.Lsubdf3_rts
	lda	<0
	eora	<8
	bpl	.Lsubdf3_rts
	jmp	.Lsubdf3_qnan
.Lsd60:
	lda	<17
	cmpa	#2
	beq	.Lsd62
	lda	<16
	bne	.Lsd61
	lda	<17
	bne	.Lsd62
	lda	<0
	anda	<8
	sta	<0
	rts
.Lsd61:
	rts
.Lsd62:
	ldd	<8
	std	<0
	ldd	<10
	std	<2
	ldd	<12
	std	<4
	ldd	<14
	std	<6
.Lsubdf3_rts:
	rts
.Lsubdf3_rpack:
	ldd	<24
	cmpd	#$7FF
	lbge	.Lsubdf3_inf
	cmpd	#0
	bgt	.Lsubdf3_nrm
	coma
	comb
	addd	#2
	cmpd	#64
	blo	.Lsubdf3_cnt
	ldb	#64
.Lsubdf3_cnt:
	stb	<28
	jsr	.Lsubdf3_shr0
	clra
	clrb
	bra	.Lsubdf3_pk
.Lsubdf3_nrm:
	subd	#1
.Lsubdf3_pk:
	aslb
	rola
	aslb
	rola
	aslb
	rola
	aslb
	rola
	addb	<0
	adca	#0
	std	<30
	ldb	<7
	stb	<27
	ldd	<5
	std	<6
	ldd	<3
	std	<4
	ldd	<1
	std	<2
	ldd	<30
	ora	<26
	std	<0
	ldb	<27
	cmpb	#$80
	bhi	.Lsubdf3_up
	bne	.Lsubdf3_done
	ldb	<7
	lsrb
	bcc	.Lsubdf3_done
.Lsubdf3_up:
	ldd	<6
	addd	#1
	std	<6
	bcc	.Lsubdf3_done
	ldd	<4
	addd	#1
	std	<4
	bcc	.Lsubdf3_done
	ldd	<2
	addd	#1
	std	<2
	bcc	.Lsubdf3_done
	ldd	<0
	addd	#1
	std	<0
.Lsubdf3_done:
	rts
.Lsubdf3_inf:
	lda	<26
	ora	#$7F
	ldb	#$F0
	std	<0
	ldd	#0
	std	<2
	std	<4
	std	<6
	rts
.Lsubdf3_qnan:
	ldd	#$7FF8
	std	<0
	ldd	#0
	std	<2
	std	<4
	std	<6
	rts
.Lsubdf3_shr0:
	clr	<29
	ldb	<28
	cmpb	#64
	blo	.Lsd64
	lda	<0
	ora	<1
	ora	<2
	ora	<3
	ora	<4
	ora	<5
	ora	<6
	ora	<7
	sta	<29
	ldd	#0
	std	<0
	std	<2
	std	<4
	std	<6
	bra	.Lsd68
.Lsd64:
	cmpb	#8
	blo	.Lsd65
	lda	<29
	ora	<7
	sta	<29
	ldd	<5
	std	<6
	ldd	<3
	std	<4
	ldd	<1
	std	<2
	lda	<0
	sta	<1
	clr	<0
	ldb	<28
	subb	#8
	stb	<28
	bra	.Lsd64
.Lsd65:
	tstb
	beq	.Lsd68
.Lsd66:
	lsr	<0
	ror	<1
	ror	<2
	ror	<3
	ror	<4
	ror	<5
	ror	<6
	ror	<7
	bcc	.Lsd67
	lda	#1
	sta	<29
.Lsd67:
	decb
	bne	.Lsd66
.Lsd68:
	lda	<29
	beq	.Lsd69
	lda	<7
	ora	#1
	sta	<7
.Lsd69:
	rts
.Lsubdf3_shr8:
	clr	<29
	ldb	<28
	cmpb	#64
	blo	.Lsd71
	lda	<8
	ora	<9
	ora	<10
	ora	<11
	ora	<12
	ora	<13
	ora	<14
	ora	<15
	sta	<29
	ldd	#0
	std	<8
	std	<10
	std	<12
	std	<14
	bra	.Lsd75
.Lsd71:
	cmpb	#8
	blo	.Lsd72
	lda	<29
	ora	<15
	sta	<29
	ldd	<13
	std	<14
	ldd	<11
	std	<12
	ldd	<9
	std	<10
	lda	<8
	sta	<9
	clr	<8
	ldb	<28
	subb	#8
	stb	<28
	bra	.Lsd71
.Lsd72:
	tstb
	beq	.Lsd75
.Lsd73:
	lsr	<8
	ror	<9
	ror	<10
	ror	<11
	ror	<12
	ror	<13
	ror	<14
	ror	<15
	bcc	.Lsd74
	lda	#1
	sta	<29
.Lsd74:
	decb
	bne	.Lsd73
.Lsd75:
	lda	<29
	beq	.Lsd76
	lda	<15
	ora	#1
	sta	<15
.Lsd76:
	rts
.Lsubdf3_cls0:
	ldd	<0
	anda	#$7F
	cmpd	#$7FF0
	blo	.Lsd77
	bhi	.Lsd78
	ldd	<2
	bne	.Lsd78
	ldd	<4
	bne	.Lsd78
	ldd	<6
	bne	.Lsd78
	ldb	#2
	rts
.Lsd78:
	ldb	#3
	rts
.Lsd77:
	cmpd	#0
	bne	.Lsd79
	ldd	<2
	bne	.Lsd79
	ldd	<4
	bne	.Lsd79
	ldd	<6
	bne	.Lsd79
	clrb
	rts
.Lsd79:
	ldb	#1
	rts
.Lsubdf3_cls8:
	ldd	<8
	anda	#$7F
	cmpd	#$7FF0
	blo	.Lsd80
	bhi	.Lsd81
	ldd	<10
	bne	.Lsd81
	ldd	<12
	bne	.Lsd81
	ldd	<14
	bne	.Lsd81
	ldb	#2
	rts
.Lsd81:
	ldb	#3
	rts
.Lsd80:
	cmpd	#0
	bne	.Lsd82
	ldd	<10
	bne	.Lsd82
	ldd	<12
	bne	.Lsd82
	ldd	<14
	bne	.Lsd82
	clrb
	rts
.Lsd82:
	ldb	#1
	rts
.Lfunc_end1:
	.size	__subdf3, .Lfunc_end1-__subdf3

	.section	.text.__muldf3,"ax",@progbits
	.globl	__muldf3
	.p2align	1
	.type	__muldf3,@function
__muldf3:
	ldd	<0
	anda	#$7F
	cmpd	#$7FF0
	lbhs	.Lmuldf3_msp
	cmpd	#$0010
	bhs	.Lsd83
	cmpd	#0
	bne	.Lsd83
	ldd	<2
	bne	.Lsd83
	ldd	<4
	bne	.Lsd83
	ldd	<6
	lbeq	.Lmuldf3_msp
.Lsd83:
	ldd	<8
	anda	#$7F
	cmpd	#$7FF0
	lbhs	.Lmuldf3_msp
	cmpd	#$0010
	bhs	.Lsd84
	cmpd	#0
	bne	.Lsd84
	ldd	<10
	bne	.Lsd84
	ldd	<12
	bne	.Lsd84
	ldd	<14
	lbeq	.Lmuldf3_msp
.Lsd84:
	lda	<0
	eora	<8
	anda	#$80
	pshs	a
	ldd	<0
	anda	#$7F
	lsra
	rorb
	lsra
	rorb
	lsra
	rorb
	lsra
	rorb
	std	<30
	ldd	<1
	anda	#$0F
	std	<16
	ldd	<3
	std	<18
	ldd	<5
	std	<20
	lda	<7
	sta	<22
	ldd	<30
	beq	.Lsd86
	lda	<16
	ora	#$10
	sta	<16
	bra	.Lsd85
.Lsd86:
	ldd	#1
	std	<30
.Lsd87:
	lda	<16
	bita	#$10
	bne	.Lsd85
	asl	<22
	rol	<21
	rol	<20
	rol	<19
	rol	<18
	rol	<17
	rol	<16
	ldd	<30
	subd	#1
	std	<30
	bra	.Lsd87
.Lsd85:
	asl	<22
	rol	<21
	rol	<20
	rol	<19
	rol	<18
	rol	<17
	rol	<16
	asl	<22
	rol	<21
	rol	<20
	rol	<19
	rol	<18
	rol	<17
	rol	<16
	ldd	<8
	anda	#$7F
	lsra
	rorb
	lsra
	rorb
	lsra
	rorb
	lsra
	rorb
	tfr	d,x
	ldd	<9
	anda	#$0F
	std	<23
	ldd	<11
	std	<25
	ldd	<13
	std	<27
	lda	<15
	sta	<29
	cmpx	#0
	beq	.Lsd89
	lda	<23
	ora	#$10
	sta	<23
	bra	.Lsd88
.Lsd89:
	ldd	#1
	tfr	d,x
.Lsd90:
	lda	<23
	bita	#$10
	bne	.Lsd88
	asl	<29
	rol	<28
	rol	<27
	rol	<26
	rol	<25
	rol	<24
	rol	<23
	leax	-1,x
	bra	.Lsd90
.Lsd88:
	asl	<29
	rol	<28
	rol	<27
	rol	<26
	rol	<25
	rol	<24
	rol	<23
	asl	<29
	rol	<28
	rol	<27
	rol	<26
	rol	<25
	rol	<24
	rol	<23
	tfr	x,d
	addd	<30
	subd	#1023
	pshs	d
	lda	<22
	ldb	<29
	mul
	stb	<13
	tfr	a,b
	clra
	std	<14
	clr	<30
	lda	<22
	ldb	<28
	mul
	addd	<14
	std	<14
	bcc	.Lsd91
	inc	<30
.Lsd91:
	lda	<21
	ldb	<29
	mul
	addd	<14
	std	<14
	bcc	.Lsd92
	inc	<30
.Lsd92:
	ldb	<15
	stb	<12
	lda	<30
	ldb	<14
	std	<14
	clr	<30
	lda	<22
	ldb	<27
	mul
	addd	<14
	std	<14
	bcc	.Lsd93
	inc	<30
.Lsd93:
	lda	<21
	ldb	<28
	mul
	addd	<14
	std	<14
	bcc	.Lsd94
	inc	<30
.Lsd94:
	lda	<20
	ldb	<29
	mul
	addd	<14
	std	<14
	bcc	.Lsd95
	inc	<30
.Lsd95:
	ldb	<15
	stb	<11
	lda	<30
	ldb	<14
	std	<14
	clr	<30
	lda	<22
	ldb	<26
	mul
	addd	<14
	std	<14
	bcc	.Lsd96
	inc	<30
.Lsd96:
	lda	<21
	ldb	<27
	mul
	addd	<14
	std	<14
	bcc	.Lsd97
	inc	<30
.Lsd97:
	lda	<20
	ldb	<28
	mul
	addd	<14
	std	<14
	bcc	.Lsd98
	inc	<30
.Lsd98:
	lda	<19
	ldb	<29
	mul
	addd	<14
	std	<14
	bcc	.Lsd99
	inc	<30
.Lsd99:
	ldb	<15
	stb	<10
	lda	<30
	ldb	<14
	std	<14
	clr	<30
	lda	<22
	ldb	<25
	mul
	addd	<14
	std	<14
	bcc	.Lsd100
	inc	<30
.Lsd100:
	lda	<21
	ldb	<26
	mul
	addd	<14
	std	<14
	bcc	.Lsd101
	inc	<30
.Lsd101:
	lda	<20
	ldb	<27
	mul
	addd	<14
	std	<14
	bcc	.Lsd102
	inc	<30
.Lsd102:
	lda	<19
	ldb	<28
	mul
	addd	<14
	std	<14
	bcc	.Lsd103
	inc	<30
.Lsd103:
	lda	<18
	ldb	<29
	mul
	addd	<14
	std	<14
	bcc	.Lsd104
	inc	<30
.Lsd104:
	ldb	<15
	stb	<9
	lda	<30
	ldb	<14
	std	<14
	clr	<30
	lda	<22
	ldb	<24
	mul
	addd	<14
	std	<14
	bcc	.Lsd105
	inc	<30
.Lsd105:
	lda	<21
	ldb	<25
	mul
	addd	<14
	std	<14
	bcc	.Lsd106
	inc	<30
.Lsd106:
	lda	<20
	ldb	<26
	mul
	addd	<14
	std	<14
	bcc	.Lsd107
	inc	<30
.Lsd107:
	lda	<19
	ldb	<27
	mul
	addd	<14
	std	<14
	bcc	.Lsd108
	inc	<30
.Lsd108:
	lda	<18
	ldb	<28
	mul
	addd	<14
	std	<14
	bcc	.Lsd109
	inc	<30
.Lsd109:
	lda	<17
	ldb	<29
	mul
	addd	<14
	std	<14
	bcc	.Lsd110
	inc	<30
.Lsd110:
	ldb	<15
	stb	<8
	lda	<30
	ldb	<14
	std	<14
	clr	<30
	lda	<22
	ldb	<23
	mul
	addd	<14
	std	<14
	bcc	.Lsd111
	inc	<30
.Lsd111:
	lda	<21
	ldb	<24
	mul
	addd	<14
	std	<14
	bcc	.Lsd112
	inc	<30
.Lsd112:
	lda	<20
	ldb	<25
	mul
	addd	<14
	std	<14
	bcc	.Lsd113
	inc	<30
.Lsd113:
	lda	<19
	ldb	<26
	mul
	addd	<14
	std	<14
	bcc	.Lsd114
	inc	<30
.Lsd114:
	lda	<18
	ldb	<27
	mul
	addd	<14
	std	<14
	bcc	.Lsd115
	inc	<30
.Lsd115:
	lda	<17
	ldb	<28
	mul
	addd	<14
	std	<14
	bcc	.Lsd116
	inc	<30
.Lsd116:
	lda	<16
	ldb	<29
	mul
	addd	<14
	std	<14
	bcc	.Lsd117
	inc	<30
.Lsd117:
	ldb	<15
	stb	<7
	lda	<30
	ldb	<14
	std	<14
	clr	<30
	lda	<21
	ldb	<23
	mul
	addd	<14
	std	<14
	bcc	.Lsd118
	inc	<30
.Lsd118:
	lda	<20
	ldb	<24
	mul
	addd	<14
	std	<14
	bcc	.Lsd119
	inc	<30
.Lsd119:
	lda	<19
	ldb	<25
	mul
	addd	<14
	std	<14
	bcc	.Lsd120
	inc	<30
.Lsd120:
	lda	<18
	ldb	<26
	mul
	addd	<14
	std	<14
	bcc	.Lsd121
	inc	<30
.Lsd121:
	lda	<17
	ldb	<27
	mul
	addd	<14
	std	<14
	bcc	.Lsd122
	inc	<30
.Lsd122:
	lda	<16
	ldb	<28
	mul
	addd	<14
	std	<14
	bcc	.Lsd123
	inc	<30
.Lsd123:
	ldb	<15
	stb	<6
	lda	<30
	ldb	<14
	std	<14
	clr	<30
	lda	<20
	ldb	<23
	mul
	addd	<14
	std	<14
	bcc	.Lsd124
	inc	<30
.Lsd124:
	lda	<19
	ldb	<24
	mul
	addd	<14
	std	<14
	bcc	.Lsd125
	inc	<30
.Lsd125:
	lda	<18
	ldb	<25
	mul
	addd	<14
	std	<14
	bcc	.Lsd126
	inc	<30
.Lsd126:
	lda	<17
	ldb	<26
	mul
	addd	<14
	std	<14
	bcc	.Lsd127
	inc	<30
.Lsd127:
	lda	<16
	ldb	<27
	mul
	addd	<14
	std	<14
	bcc	.Lsd128
	inc	<30
.Lsd128:
	ldb	<15
	stb	<5
	lda	<30
	ldb	<14
	std	<14
	clr	<30
	lda	<19
	ldb	<23
	mul
	addd	<14
	std	<14
	bcc	.Lsd129
	inc	<30
.Lsd129:
	lda	<18
	ldb	<24
	mul
	addd	<14
	std	<14
	bcc	.Lsd130
	inc	<30
.Lsd130:
	lda	<17
	ldb	<25
	mul
	addd	<14
	std	<14
	bcc	.Lsd131
	inc	<30
.Lsd131:
	lda	<16
	ldb	<26
	mul
	addd	<14
	std	<14
	bcc	.Lsd132
	inc	<30
.Lsd132:
	ldb	<15
	stb	<4
	lda	<30
	ldb	<14
	std	<14
	clr	<30
	lda	<18
	ldb	<23
	mul
	addd	<14
	std	<14
	bcc	.Lsd133
	inc	<30
.Lsd133:
	lda	<17
	ldb	<24
	mul
	addd	<14
	std	<14
	bcc	.Lsd134
	inc	<30
.Lsd134:
	lda	<16
	ldb	<25
	mul
	addd	<14
	std	<14
	bcc	.Lsd135
	inc	<30
.Lsd135:
	ldb	<15
	stb	<3
	lda	<30
	ldb	<14
	std	<14
	clr	<30
	lda	<17
	ldb	<23
	mul
	addd	<14
	std	<14
	bcc	.Lsd136
	inc	<30
.Lsd136:
	lda	<16
	ldb	<24
	mul
	addd	<14
	std	<14
	bcc	.Lsd137
	inc	<30
.Lsd137:
	ldb	<15
	stb	<2
	lda	<30
	ldb	<14
	std	<14
	clr	<30
	lda	<16
	ldb	<23
	mul
	addd	<14
	std	<14
	bcc	.Lsd138
	inc	<30
.Lsd138:
	std	<0
	lda	<8
	ora	<9
	ora	<10
	ora	<11
	ora	<12
	ora	<13
	sta	<28
	puls	d
	std	<24
	puls	a
	sta	<26
	lda	<0
	bita	#$20
	beq	.Lsd139
	lsr	<0
	ror	<1
	ror	<2
	ror	<3
	ror	<4
	ror	<5
	ror	<6
	ror	<7
	bcc	.Lsd140
	lda	#1
	sta	<28
.Lsd140:
	ldd	<24
	addd	#1
	std	<24
.Lsd139:
	lda	<28
	lbeq	.Lmuldf3_rpack
	lda	<7
	ora	#1
	sta	<7
	jmp	.Lmuldf3_rpack
.Lmuldf3_msp:
	lda	<0
	eora	<8
	anda	#$80
	sta	<26
	jsr	.Lmuldf3_cls8
	stb	<17
	jsr	.Lmuldf3_cls0
	stb	<16
	cmpb	#3
	bne	.Lsd141
	lda	<1
	ora	#8
	sta	<1
	rts
.Lsd141:
	lda	<17
	cmpa	#3
	bne	.Lsd142
	ldd	<8
	std	<0
	ldd	<10
	std	<2
	ldd	<12
	std	<4
	ldd	<14
	std	<6
	lda	<1
	ora	#8
	sta	<1
	rts
.Lsd142:
	lda	<16
	cmpa	#2
	bne	.Lsd143
	lda	<17
	lbeq	.Lmuldf3_qnan
	jmp	.Lmuldf3_inf
.Lsd143:
	lda	<17
	cmpa	#2
	bne	.Lsd144
	lda	<16
	lbeq	.Lmuldf3_qnan
	jmp	.Lmuldf3_inf
.Lsd144:
	lda	<26
	clrb
	std	<0
	ldd	#0
	std	<2
	std	<4
	std	<6
	rts
.Lmuldf3_rpack:
	ldd	<24
	cmpd	#$7FF
	lbge	.Lmuldf3_inf
	cmpd	#0
	bgt	.Lmuldf3_nrm
	coma
	comb
	addd	#2
	cmpd	#64
	blo	.Lmuldf3_cnt
	ldb	#64
.Lmuldf3_cnt:
	stb	<28
	jsr	.Lmuldf3_shr0
	clra
	clrb
	bra	.Lmuldf3_pk
.Lmuldf3_nrm:
	subd	#1
.Lmuldf3_pk:
	aslb
	rola
	aslb
	rola
	aslb
	rola
	aslb
	rola
	addb	<0
	adca	#0
	std	<30
	ldb	<7
	stb	<27
	ldd	<5
	std	<6
	ldd	<3
	std	<4
	ldd	<1
	std	<2
	ldd	<30
	ora	<26
	std	<0
	ldb	<27
	cmpb	#$80
	bhi	.Lmuldf3_up
	bne	.Lmuldf3_done
	ldb	<7
	lsrb
	bcc	.Lmuldf3_done
.Lmuldf3_up:
	ldd	<6
	addd	#1
	std	<6
	bcc	.Lmuldf3_done
	ldd	<4
	addd	#1
	std	<4
	bcc	.Lmuldf3_done
	ldd	<2
	addd	#1
	std	<2
	bcc	.Lmuldf3_done
	ldd	<0
	addd	#1
	std	<0
.Lmuldf3_done:
	rts
.Lmuldf3_inf:
	lda	<26
	ora	#$7F
	ldb	#$F0
	std	<0
	ldd	#0
	std	<2
	std	<4
	std	<6
	rts
.Lmuldf3_qnan:
	ldd	#$7FF8
	std	<0
	ldd	#0
	std	<2
	std	<4
	std	<6
	rts
.Lmuldf3_shr0:
	clr	<29
	ldb	<28
	cmpb	#64
	blo	.Lsd147
	lda	<0
	ora	<1
	ora	<2
	ora	<3
	ora	<4
	ora	<5
	ora	<6
	ora	<7
	sta	<29
	ldd	#0
	std	<0
	std	<2
	std	<4
	std	<6
	bra	.Lsd151
.Lsd147:
	cmpb	#8
	blo	.Lsd148
	lda	<29
	ora	<7
	sta	<29
	ldd	<5
	std	<6
	ldd	<3
	std	<4
	ldd	<1
	std	<2
	lda	<0
	sta	<1
	clr	<0
	ldb	<28
	subb	#8
	stb	<28
	bra	.Lsd147
.Lsd148:
	tstb
	beq	.Lsd151
.Lsd149:
	lsr	<0
	ror	<1
	ror	<2
	ror	<3
	ror	<4
	ror	<5
	ror	<6
	ror	<7
	bcc	.Lsd150
	lda	#1
	sta	<29
.Lsd150:
	decb
	bne	.Lsd149
.Lsd151:
	lda	<29
	beq	.Lsd152
	lda	<7
	ora	#1
	sta	<7
.Lsd152:
	rts
.Lmuldf3_shr8:
	clr	<29
	ldb	<28
	cmpb	#64
	blo	.Lsd154
	lda	<8
	ora	<9
	ora	<10
	ora	<11
	ora	<12
	ora	<13
	ora	<14
	ora	<15
	sta	<29
	ldd	#0
	std	<8
	std	<10
	std	<12
	std	<14
	bra	.Lsd158
.Lsd154:
	cmpb	#8
	blo	.Lsd155
	lda	<29
	ora	<15
	sta	<29
	ldd	<13
	std	<14
	ldd	<11
	std	<12
	ldd	<9
	std	<10
	lda	<8
	sta	<9
	clr	<8
	ldb	<28
	subb	#8
	stb	<28
	bra	.Lsd154
.Lsd155:
	tstb
	beq	.Lsd158
.Lsd156:
	lsr	<8
	ror	<9
	ror	<10
	ror	<11
	ror	<12
	ror	<13
	ror	<14
	ror	<15
	bcc	.Lsd157
	lda	#1
	sta	<29
.Lsd157:
	decb
	bne	.Lsd156
.Lsd158:
	lda	<29
	beq	.Lsd159
	lda	<15
	ora	#1
	sta	<15
.Lsd159:
	rts
.Lmuldf3_cls0:
	ldd	<0
	anda	#$7F
	cmpd	#$7FF0
	blo	.Lsd160
	bhi	.Lsd161
	ldd	<2
	bne	.Lsd161
	ldd	<4
	bne	.Lsd161
	ldd	<6
	bne	.Lsd161
	ldb	#2
	rts
.Lsd161:
	ldb	#3
	rts
.Lsd160:
	cmpd	#0
	bne	.Lsd162
	ldd	<2
	bne	.Lsd162
	ldd	<4
	bne	.Lsd162
	ldd	<6
	bne	.Lsd162
	clrb
	rts
.Lsd162:
	ldb	#1
	rts
.Lmuldf3_cls8:
	ldd	<8
	anda	#$7F
	cmpd	#$7FF0
	blo	.Lsd163
	bhi	.Lsd164
	ldd	<10
	bne	.Lsd164
	ldd	<12
	bne	.Lsd164
	ldd	<14
	bne	.Lsd164
	ldb	#2
	rts
.Lsd164:
	ldb	#3
	rts
.Lsd163:
	cmpd	#0
	bne	.Lsd165
	ldd	<10
	bne	.Lsd165
	ldd	<12
	bne	.Lsd165
	ldd	<14
	bne	.Lsd165
	clrb
	rts
.Lsd165:
	ldb	#1
	rts
.Lfunc_end2:
	.size	__muldf3, .Lfunc_end2-__muldf3

