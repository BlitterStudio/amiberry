; 68040/68060 MMU hardware bus error test, booted as a 512K Kickstart at
; $F80000 by tests/mmu_hardware_bus_error_test.py, which pads
; bus_error_040.bin and fixes the Kickstart checksum.
;
; Rebuild bus_error_040.bin after editing (vasm, e.g. from the
; amigadev/crosstools:m68k-amigaos image):
;   vasmm68k_mot -Fbin -m68040 -no-opt -o bus_error_040.bin bus_error_040.s
;
; Fat Gary bus errors on non-existing memory ($DE0001 bit 7). The page tables
; map the logical page $600000 to physical $D01000, which is not backed by
; anything, so every access to it ends in a hardware bus error whose access
; error frame must name the logical address, not $D01xxx.
;
; Cases (slot n of the results has the frame words listed below):
;   0 supervisor read.b $600013     6 user read.l $600078
;   1 supervisor read.w $600022     7 MOVES write.l $600084 (DFC 5)
;   2 supervisor read.l $600034     8 MOVES read.l $600090 (SFC 1)
;   3 supervisor write.b $600043    9 MOVE16 read $6000a0
;   4 supervisor write.w $600052   10 MOVE16 write $6000b0
;   5 supervisor write.l $600064   11 jsr $6000c0 (instruction fetch)
;  12 supervisor read.l $2000010: the pointer table descriptor, in unclaimed
;     memory, ends the table walk with a bus error
;  13 PTEST of $2000010 (68040 only): MMUSR.B; the exceptions the 68060 takes
;     for PTEST are skipped
;  14 read.l $20000, which must not fault
; Results, one long each from $2000: magic ('DONE', or 'FAIL' after an
; unexpected exception), unexpected vector ($FFFF if none), MMUSR after
; case 13 ($FFFFFFFF if PTEST did not run), then from $2010 four longs per
; case: format/vector word, 8(sp), $c(sp), $14(sp) of the access error
; frame.

TREE	equ	$100000
FAULTPG	equ	$600000
PHYSPG	equ	$d01000
WALKPG	equ	$02000000
WALKTAB	equ	$d03000

RES	equ	$2000
RES_UNEXP	equ	RES+$04
RES_MMUSR	equ	RES+$08
SLOTS	equ	RES+$10
NCASES	equ	15

CASE	macro				; \1 = slot, \2 = label after the access
	lea	\2(pc),a5
	move.l	sp,a6
	lea	SLOTS+\1*16,a4
	endm

	org	$f80000
	dc.l	$11144ef9
	dc.l	start

start:
	move.w	#$2700,sr
	move.b	#3,$bfe201
	move.b	#2,$bfe001		; overlay off: chip RAM at 0
	move.w	#$7fff,$dff09a
	move.w	#$7fff,$dff096
	move.w	#$7fff,$dff09c
	lea	$80000,sp

	moveq	#0,d0
	movec	d0,cacr
	movec	d0,tc
	movec	d0,itt0
	movec	d0,itt1
	movec	d0,dtt0
	movec	d0,dtt1
	cinva	bc
	pflusha

	lea	RES,a0
	move.w	#(SLOTS+NCASES*16-RES)/4-1,d0
.clr:	clr.l	(a0)+
	dbf	d0,.clr
	move.l	#$ffff,RES_UNEXP

	; vectors at 0
	moveq	#0,d0
	movec	d0,vbr
	sub.l	a0,a0
	move.w	#255,d0
	lea	unexp(pc),a1
.vec:	move.l	a1,(a0)+
	dbf	d0,.vec
	lea	accfault(pc),a1
	move.l	a1,2*4
	lea	skipinst(pc),a1
	move.l	a1,4*4			; illegal instruction
	move.l	a1,11*4			; line F
	move.l	a1,61*4			; unimplemented integer instruction

	move.b	#$80,$de0001		; Fat Gary: bus error on non-existing memory

	lea	TREE,a0
	bsr	build4k
	move.l	#PHYSPG+1,TREE+$400+(FAULTPG>>12)*4
	move.l	#WALKTAB+2,TREE+WALKPG/$2000000*4	; pointer table in unclaimed memory
	move.l	#TREE,d0
	movec	d0,urp
	movec	d0,srp
	move.l	#$8000,d0		; MMU on, 4K pages
	movec	d0,tc
	pflusha
	moveq	#1,d0
	movec	d0,sfc			; MOVES reads user data
	moveq	#5,d0
	movec	d0,dfc			; MOVES writes supervisor data

	CASE	0,c0
	move.l	#FAULTPG+$013,a0
	move.b	(a0),d0
c0:
	CASE	1,c1
	move.l	#FAULTPG+$022,a0
	move.w	(a0),d0
c1:
	CASE	2,c2
	move.l	#FAULTPG+$034,a0
	move.l	(a0),d0
c2:
	CASE	3,c3
	move.l	#FAULTPG+$043,a0
	move.b	d0,(a0)
c3:
	CASE	4,c4
	move.l	#FAULTPG+$052,a0
	move.w	d0,(a0)
c4:
	CASE	5,c5
	move.l	#FAULTPG+$064,a0
	move.l	d0,(a0)
c5:
	CASE	6,c6
	lea	$70000,a0
	move.l	a0,usp
	move.l	#FAULTPG+$078,a0
	andi.w	#$dfff,sr
	move.l	(a0),d0
c6:
	CASE	7,c7
	move.l	#FAULTPG+$084,a0
	moves.l	d1,(a0)
c7:
	CASE	8,c8
	move.l	#FAULTPG+$090,a0
	moves.l	(a0),d1
c8:
	CASE	9,c9
	lea	$20000,a1
	move16	FAULTPG+$0a0,(a1)+
c9:
	CASE	10,c10
	lea	$20000,a1
	move16	(a1)+,FAULTPG+$0b0
c10:
	CASE	11,c11
	jsr	FAULTPG+$0c0
c11:
	CASE	12,c12			; the pointer table descriptor is unreadable
	move.l	#WALKPG+$010,a0
	move.l	(a0),d0
c12:
	move.l	#-1,RES_MMUSR		; 68040: PTEST sees the same bus error
	lea	c13(pc),a5
	move.l	sp,a6
	lea	SLOTS+13*16,a4
	move.l	#WALKPG+$010,a0
	ptestr	(a0)
	movec	mmusr,d0
	move.l	d0,RES_MMUSR
c13:
	CASE	14,c14			; and nothing is left pending for the next access
	move.l	$20000,d0
c14:

	move.l	#'DONE',RES
idle:	stop	#$2700
	bra.s	idle

; a0 = tree base: root table at +0, pointer table at +$200, page tables
; from +$400, 4K pages, first 32M identity mapped.
build4k:
	move.l	#256,d5
	move.l	#$1000,d3
	move.w	#128*64-1,d4
	move.l	a0,a1
	lea	$200(a0),a2
	move.l	a2,d0
	or.w	#2,d0
	move.l	d0,(a1)+
	moveq	#126,d1
.r:	clr.l	(a1)+
	dbf	d1,.r
	lea	$400(a0),a2
	move.l	a2,d0
	or.w	#2,d0
	moveq	#127,d1
.p:	move.l	d0,(a1)+
	add.l	d5,d0
	dbf	d1,.p
	moveq	#1,d0
.pg:	move.l	d0,(a2)+
	add.l	d3,d0
	dbf	d4,.pg
	rts

; record the frame, drop it and continue at a5 in supervisor mode
accfault:
	move.w	6(sp),d0
	and.l	#$ffff,d0
	move.l	d0,(a4)+
	move.l	8(sp),(a4)+
	move.l	$c(sp),(a4)+
	move.l	$14(sp),(a4)+
	move.l	a6,sp
	jmp	(a5)

unexp:
	move.w	6(sp),d0
	and.l	#$fff,d0
	lsr.l	#2,d0
	move.l	d0,RES_UNEXP
	move.l	#'FAIL',RES
	bra.w	idle

; PTEST is not a 68060 instruction: carry on after its exception
skipinst:
	move.l	a6,sp
	jmp	(a5)
