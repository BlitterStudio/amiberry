; 68030 MMU regression test for CPU-thread handoffs.
;
; Rebuild cpu_thread_handoff.bin after editing:
;   vasmm68k_mot -Fbin -m68030 -no-opt -o cpu_thread_handoff.bin cpu_thread_handoff.s
;
; Logical $80030000 is mapped to physical chip RAM at $30000. The copied
; loop repeatedly accesses the CIA and increments D1, so the host can verify
; that emulation continues across forced CPU-thread mode changes.

TABLEA	equ	$10000
TABLEB	equ	$10400
TABLEC	equ	$10800

	org	$f80000
	dc.l	$11144ef9
	dc.l	start

start:
	move.w	#$2700,sr
	move.b	#3,$bfe201
	move.b	#2,$bfe001
	move.w	#$7fff,$dff09a
	move.w	#$7fff,$dff096
	move.w	#$7fff,$dff09c
	lea	$80000,sp

	; TC $80c08480: 4K pages, TIA 8, TIB 4, TIC 8.
	; Build identity mapping through table C except for logical 80000000,
	; whose 16 MiB range maps to physical 00000000-00FFFFFF.
	lea	TABLEA,a0
	move.l	#TABLEB+2,(a0)+
	move.l	#$01000001,d1
	move.w	#254,d0
.ta:	move.l	d1,(a0)+
	add.l	#$01000000,d1
	dbf	d0,.ta
	move.l	#1,TABLEA+$80*4

	lea	TABLEB,a0
	move.l	#TABLEC+2,(a0)+
	move.l	#$00100001,d1
	moveq	#14,d0
.tb:	move.l	d1,(a0)+
	add.l	#$00100000,d1
	dbf	d0,.tb

	lea	TABLEC,a0
	moveq	#1,d1
	move.w	#255,d0
.tc:	move.l	d1,(a0)+
	add.l	#$1000,d1
	dbf	d0,.tc

	lea	crp_val(pc),a0
	pmove	(a0),crp
	lea	tc_val(pc),a0
	pmove	(a0),tc

	; Put the hot loop at physical $30000, reached through logical $80030000.
	lea	loop(pc),a0
	lea	$30000,a1
	move.l	#((loop_end-loop+3)/4)-1,d0
.copy:	move.l	(a0)+,(a1)+
	dbf	d0,.copy
	moveq	#0,d1
	jmp	$80030000

loop:
	move.b	$bfe001,d0
	addq.l	#1,d1
	bra.s	loop
loop_end:

	cnop	0,4
crp_val:	dc.l	$7fff0002,TABLEA
tc_val:	dc.l	$80c08480
