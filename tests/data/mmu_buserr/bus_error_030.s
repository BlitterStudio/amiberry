; 68030 MMU hardware bus error test, booted as a 512K Kickstart at $F80000 by
; tests/mmu_hardware_bus_error_test.py, which pads bus_error_030.bin and
; fixes the Kickstart checksum.
;
; Rebuild bus_error_030.bin after editing (vasm, e.g. from the
; amigadev/crosstools:m68k-amigaos image):
;   vasmm68k_mot -Fbin -m68030 -no-opt -o bus_error_030.bin bus_error_030.s
;
; Fat Gary bus errors on non-existing memory ($DE0001 bit 7). The page tables
; map the logical page $600000 to physical $D01000, which is not backed by
; anything, so every access to it ends in a hardware bus error whose access
; error frame must name the logical address, not $D01xxx.
;
; Cases (slot n of the results has the frame words listed below):
;   0 supervisor read.b $600013     5 supervisor write.l $600064
;   1 supervisor read.w $600022     6 user read.l $600078
;   2 supervisor read.l $600034     7 MOVES write.l $600084 (DFC 5)
;   3 supervisor write.b $600043    8 MOVES read.l $600090 (SFC 1)
;   4 supervisor write.w $600052    9 jsr $6000c0 (instruction fetch)
;  10 supervisor read.l $2000010: the level B descriptor, in unclaimed
;     memory, ends the table search with a bus error
;     PTEST of $2000010 follows: MMUSR.B
;  11 read.l $20000, which must not fault
; Results, one long each from $2000: magic ('DONE', or 'FAIL' after an
; unexpected exception), unexpected vector ($FFFF if none), MMUSR after
; case 10 ($FFFFFFFF if PTEST did not run), then from $2010 four longs per
; case: format/vector word, SSW (word at $a(sp)), data cycle fault address
; ($10(sp)), data output buffer ($18(sp)) of the access error frame.

TABLEA	equ	$10000
TABLEB	equ	$10400
TABLEC	equ	$10800
TABLED	equ	$10c00
FAULTPG	equ	$600000
PHYSPG	equ	$d01000
WALKPG	equ	$02000000
WALKTAB	equ	$d04000

RES	equ	$2000
RES_UNEXP	equ	RES+$04
RES_MMUSR	equ	RES+$08
SLOTS	equ	RES+$10
NCASES	equ	12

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

	move.b	#$80,$de0001		; Fat Gary: bus error on non-existing memory

	; TC $80c08480: 4K pages, TIA 8, TIB 4, TIC 8, identity mapping
	; level A: 256 x 16M, entry 0 -> table B
	lea	TABLEA,a0
	move.l	#TABLEB+2,(a0)+
	move.l	#$01000001,d1
	move.w	#254,d0
.ta:	move.l	d1,(a0)+
	add.l	#$01000000,d1
	dbf	d0,.ta
	; level B: 16 x 1M, entry 0 -> table C, entry 6 -> table D
	lea	TABLEB,a0
	move.l	#TABLEC+2,(a0)+
	move.l	#$00100001,d1
	moveq	#14,d0
.tb:	move.l	d1,(a0)+
	add.l	#$00100000,d1
	dbf	d0,.tb
	move.l	#TABLED+2,TABLEB+6*4
	; level C: 256 x 4K, identity
	lea	TABLEC,a0
	moveq	#1,d1
	move.w	#255,d0
.tc:	move.l	d1,(a0)+
	add.l	#$1000,d1
	dbf	d0,.tc
	; level D: 256 x 4K from $600000, the first page remapped
	lea	TABLED,a0
	move.l	#FAULTPG+1,d1
	move.w	#255,d0
.td:	move.l	d1,(a0)+
	add.l	#$1000,d1
	dbf	d0,.td
	move.l	#PHYSPG+1,TABLED
	move.l	#WALKTAB+2,TABLEA+(WALKPG>>24)*4	; level B table in unclaimed memory

	lea	crp_val(pc),a0
	pmove	(a0),crp
	lea	tc_val(pc),a0
	pmove	(a0),tc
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
	jsr	FAULTPG+$0c0
c9:
	CASE	10,c10			; the table B descriptor is unreadable
	move.l	#WALKPG+$010,a0
	move.l	(a0),d0
c10:
	move.l	#-1,RES_MMUSR		; PTEST sees the same bus error
	move.l	#WALKPG+$010,a0
	ptestr	#5,(a0),#7
	lea	RES_MMUSR+2,a1
	pmove	mmusr,(a1)
	CASE	11,c11			; and nothing is left pending for the next access
	move.l	$20000,d0
c11:

	move.l	#'DONE',RES
idle:	stop	#$2700
	bra.s	idle

; record the frame, drop it and continue at a5 in supervisor mode
accfault:
	move.w	6(sp),d0
	and.l	#$ffff,d0
	move.l	d0,(a4)+
	move.w	$a(sp),d0
	and.l	#$ffff,d0
	move.l	d0,(a4)+
	move.l	$10(sp),(a4)+
	move.l	$18(sp),(a4)+
	move.l	a6,sp
	jmp	(a5)

unexp:
	move.w	6(sp),d0
	and.l	#$fff,d0
	lsr.l	#2,d0
	move.l	d0,RES_UNEXP
	move.l	#'FAIL',RES
	bra.s	idle

	cnop	0,4
crp_val:	dc.l	$7fff0002,TABLEA
tc_val:	dc.l	$80c08480
