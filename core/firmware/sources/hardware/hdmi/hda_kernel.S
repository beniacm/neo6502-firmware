@ HDMI audio for PicoDVI at 640x480: the line routine. See hda.h (the structure), hda.c (the same
@ in C, hda_line_c, and the tables) and NOTES.md. Original code. Clocks in the comments.
@
@ void hda_line(hda *s, unsigned vsync_level)
@
@ Writes the island of one line: 16 words of packet on each lane and lane 0's guard bands.
@ A cycle of 63 lines: line 0 and 32 an audio clock regeneration packet, line 16 an InfoFrame
@ (AVI and audio in turn), the others an audio sample packet with one sample, or two on the
@ lines after those and on line 49 (64 samples in all). Samples come from the queue.
@ Stack: 20 bytes of registers and at most 20 more.
@ Bench clocks, longest: 481 with one sample, 589 with two, 389 clock regeneration, 399 InfoFrame
@ (mean 479). 524 bytes.

#include "hda_offsets.h"

	.syntax unified
	.cpu cortex-m0plus
	.thumb

	.section .time_critical.hda_line, "ax"
	.global hda_line
	.type hda_line, %function
	.thumb_func
hda_line:
	push {r4-r7, lr}                    @ 6
	movs r2, #36
	muls r1, r2
	adds r1, #HDA_O_T0
	adds r1, r0
	mov r12, r1                         @ 5   lane 0's table for this vsync level
	ldrb r2, [r0, #HDA_O_CYCLE]         @ 2   c
	adds r3, r2, #1
	cmp r3, #63
	bne 1f
	movs r3, #0
1:	strb r3, [r0, #HDA_O_CYCLE]         @ 6
	lsls r3, r2, #28
	bne audio                           @ 3   c & 15 not 0
	cmp r2, #48
	beq audio
	@ ---- lines 0 and 32: clock regeneration; 16: an InfoFrame
	movs r4, #HDA_O_FIXED
	movs r3, #HDA_O_TACR >> 2
	lsls r3, #2
	adds r3, r0                         @     the table for four equal subpackets
	cmp r2, #16
	bne 2f
	ldrb r5, [r0, #HDA_O_INFO]
	movs r6, #1
	eors r5, r6
	strb r5, [r0, #HDA_O_INFO]
	movs r6, #12
	muls r5, r6
	adds r5, #12
	adds r4, r5                         @     fixed[1 + info]
	subs r3, #HDA_O_TACR - HDA_O_T12
2:	adds r4, r0
	ldr r1, [r4, #0]                    @     header
	ldr r6, [r4, #4]                    @     subpacket 0
	ldr r7, [r4, #8]
	ldr r2, =0x55555555
	b one

	@ ---- an audio sample packet
audio:
	ldrb r5, [r0, #HDA_O_FRAME]
	bl subpacket                        @     r6, r7
	movs r1, #HDA_O_HDR                 @     which header: one sample,
	cmp r5, #0
	bne 1f
	adds r1, #4                         @     the first of a block
1:	adds r5, #1
	cmp r5, #192
	bne 2f
	movs r5, #0
2:	ldrb r2, [r0, #HDA_O_CYCLE]         @     (the next line's already)
	lsls r2, #28
	lsrs r2, #28
	cmp r2, #2
	beq two
	strb r5, [r0, #HDA_O_FRAME]
	ldr r1, [r0, r1]
	ldr r2, =0x55555555
	movs r3, #HDA_O_T12
	adds r3, r0
one:                                    @ r1 header, r2 0x55555555, r3 table, r6 r7 subpacket 0
	lsrs r4, r6, #1                     @     odd bits: lane 2
	ands r4, r2
	lsrs r5, r7, #1
	ands r5, r2
	push {r4, r5}
	ands r6, r2                         @     even bits: lane 1
	ands r7, r2
	push {r3, r6, r7}                   @ 13
	b expand

two:                                    @ a second sample in subpacket 1
	push {r1, r6, r7}
	bl subpacket
	pop {r1, r3, r4}                    @     r3 r4 subpacket 0, r6 r7 subpacket 1
	adds r1, #8                         @     header: two samples,
	cmp r5, #0
	bne 1f
	adds r1, #8                         @     the second the first of a block
1:	adds r5, #1
	cmp r5, #192
	bne 2f
	movs r5, #0
2:	strb r5, [r0, #HDA_O_FRAME]
	ldr r1, [r0, r1]
	ldr r2, =0x55555555
	lsrs r5, r3, #1                     @     lane 2: odd bits, subpacket 0's in the even places
	eors r5, r6
	ands r5, r2
	eors r5, r6
	lsls r6, #1                         @     lane 1: even bits, subpacket 1's in the odd places
	eors r3, r6
	ands r3, r2
	eors r3, r6
	lsrs r6, r4, #1                     @     the same of the second words
	eors r6, r7
	ands r6, r2
	eors r6, r7
	lsls r7, #1
	eors r4, r7
	ands r4, r2
	eors r4, r7
	push {r5, r6}
	movs r2, #HDA_O_T12
	adds r2, r0
	push {r2, r3, r4}                   @ 25

	@ ---- header r1 and, on the stack, table and four words of bits -> 48 words
expand:
	mov r2, r1
	mov r1, r12
	ldr r3, =HDA_O_ISL0
	adds r0, r3
	ldr r3, [r1, #32]                   @     lane 0's guard bands
	str r3, [r0, #0]
	str r3, [r0, #68]
	adds r0, #4                         @ 12
	lsls r4, r2, #30                    @     the first word: D3 is low on the island's first pixel
	lsrs r4, #28
	adds r4, #16
	ldr r4, [r1, r4]
	mov r12, r4
	movs r4, r0
	adds r4, #64
	mov lr, r4
	movs r3, #0xc                       @ 10
3:	lsls r4, r2, #2                     @     lane 0: two header bits a word, 4 words a turn
	ands r4, r3
	ldr r4, [r1, r4]
	movs r5, r3
	ands r5, r2
	ldr r5, [r1, r5]
	lsrs r6, r2, #2
	ands r6, r3
	ldr r6, [r1, r6]
	lsrs r7, r2, #4
	ands r7, r3
	ldr r7, [r1, r7]
	stmia r0!, {r4-r7}
	lsrs r2, #8
	cmp r0, lr
	bne 3b                              @ 25 a turn, 99 in all
	mov r4, r12
	subs r0, #64
	str r4, [r0]                        @ 4
	adds r0, #HDA_O_ISL12 + 36 - HDA_O_ISL0 - 4
	pop {r1, r2}                        @     table, lane 1's first 16 pixels
	movs r3, #0x3c
	bl exp8                             @ 6 + 47
	pop {r2}
	bl exp8                             @ 3 + 47
	adds r0, #40                        @     lane 2
	pop {r2}
	bl exp8
	pop {r2}
	bl exp8                             @ 101
	pop {r4-r7, pc}                     @ 8

	@ 8 words at r0 from the table r1 by the nibbles of r2; r3 0x3c. 47 clocks with the call.
	.thumb_func
exp8:
	lsls r4, r2, #2
	ands r4, r3
	ldr r4, [r1, r4]
	lsrs r5, r2, #2
	ands r5, r3
	ldr r5, [r1, r5]
	lsrs r6, r2, #6
	ands r6, r3
	ldr r6, [r1, r6]
	lsrs r7, r2, #10
	ands r7, r3
	ldr r7, [r1, r7]
	stmia r0!, {r4-r7}
	lsrs r4, r2, #14
	ands r4, r3
	ldr r4, [r1, r4]
	lsrs r5, r2, #18
	ands r5, r3
	ldr r5, [r1, r5]
	lsrs r6, r2, #22
	ands r6, r3
	ldr r6, [r1, r6]
	lsrs r7, r2, #26
	ands r7, r3
	ldr r7, [r1, r7]
	stmia r0!, {r4-r7}
	bx lr

	@ The next sample as a subpacket in r6 (bytes 0-3: 0, left low, left high, 0) and r7 (right
	@ low, right high, flags, ECC). r0 s, r5 its frame number. Changes r1-r4.
	.thumb_func
subpacket:
	ldrb r1, [r0, #HDA_O_RD]
	ldrb r2, [r0, #HDA_O_WR]
	ldrb r3, [r0, #HDA_O_PRIME]
	subs r2, r1
	lsls r2, #28
	lsrs r2, #28                        @     samples in the queue
	cmp r2, r3
	bls 5f                              @ 11  none, or too few after it ran empty
#if HDA_STEREO
	lsls r2, r1, #2
	adds r2, r0
	ldr r2, [r2, #HDA_O_QUEUE]
#else
	lsls r2, r1, #1
	adds r2, r0
	ldrh r2, [r2, #HDA_O_QUEUE]
	lsls r4, r2, #16
	orrs r2, r4                         @     left | right << 16
#endif
	str r2, [r0, #HDA_O_LAST]
	adds r1, #1
	lsls r1, #28
	lsrs r1, #28
	strb r1, [r0, #HDA_O_RD]
	movs r3, #0
	strb r3, [r0, #HDA_O_PRIME]         @ 16 (14 stereo)
6:	lsrs r3, r2, #8                     @     the parities of both halves, in bits 0 and 16
	eors r3, r2
	lsrs r4, r3, #4
	eors r3, r4
	lsrs r4, r3, #2
	eors r3, r4
	lsrs r4, r3, #1
	eors r3, r4
	lsls r4, r3, #31                    @     to the flag byte's bits 3 and 7
	lsrs r4, #28
	lsrs r3, #16
	lsls r3, #31
	lsrs r3, #24
	orrs r3, r4                         @ 14
#if HDA_VALID
	movs r4, #0x99                      @     both validity bits, and the parities with them
	eors r3, r4
#endif
	cmp r5, #40                         @     channel status bits, in the first 40 frames of 192
	bhs 1f
	movs r4, #HDA_O_CSTAB
	adds r4, r5
	ldrb r4, [r0, r4]
	eors r3, r4                         @ 7 (3 after frame 39)
1:	movs r1, #HDA_O_ECC >> 2
	lsls r1, #2
	adds r1, r0                         @ 3
#if HDA_ECC256
	uxtb r4, r2                         @     ECC of 0, left low, left high, 0, right low, right
	ldrb r6, [r1, r4]                   @     high, flags: a byte a step (the first 0 changes nothing)
	lsrs r4, r2, #8
	uxtb r4, r4
	eors r4, r6
	ldrb r6, [r1, r4]
	ldrb r6, [r1, r6]
	lsrs r4, r2, #16
	uxtb r4, r4
	eors r4, r6
	ldrb r6, [r1, r4]
	lsrs r4, r2, #24
	eors r4, r6
	ldrb r6, [r1, r4]
	eors r6, r3
	ldrb r6, [r1, r6]                   @ 22
#else
	.macro ECC                          @     r4 = ECC so far ^ byte -> r6: two steps of 4 bits
	lsls r6, r4, #28
	lsrs r6, #28
	ldrb r6, [r1, r6]
	lsrs r4, #4
	eors r4, r6
	lsls r4, #28
	lsrs r4, #28
	ldrb r4, [r1, r4]
	lsrs r6, #4
	eors r6, r4                         @ 12
	.endm
	uxtb r4, r2
	ECC
	lsrs r4, r2, #8
	uxtb r4, r4
	eors r4, r6
	ECC
	movs r4, r6
	ECC
	lsrs r4, r2, #16
	uxtb r4, r4
	eors r4, r6
	ECC
	lsrs r4, r2, #24
	eors r4, r6
	ECC
	movs r4, r6
	eors r4, r3
	ECC                                 @ 84
#endif
	lsls r6, #8
	orrs r6, r3
	lsls r6, #16
	lsrs r7, r2, #16
	orrs r7, r6                         @     right, flags, ECC
	uxth r6, r2
	lsls r6, #8                         @     left
	bx lr                               @ 9
5:	cmp r3, #0
	bne 7f
	movs r3, #HDA_PRIME - 1             @     it ran empty now
	strb r3, [r0, #HDA_O_PRIME]
	ldrh r3, [r0, #HDA_O_UNDER]
	adds r3, #1
	strh r3, [r0, #HDA_O_UNDER]
7:	ldr r2, [r0, #HDA_O_LAST]           @     the last sample again
	b 6b
	.ltorg
	.size hda_line, . - hda_line
