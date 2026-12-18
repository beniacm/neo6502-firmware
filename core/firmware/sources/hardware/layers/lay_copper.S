// lay_copper.S: the copper of the layer modes (from hires-lab/effects). Original code.
// Clock counts in the comments are M0+ (bench model).
#include "layers.h"

.syntax unified
.cpu cortex-m0plus
.thumb

// ============================================================================ copper
// void fx_copper_line(fx_copper *c, uint32_t y): before line y is made. Steps the running GRAD/TABLE
// runs (they write the entry's RGB and its 3 words), then runs up to CU_CMDS commands if one is due.
// All in assembler but the start of a GRAD or TABLE (fx_copper_cmd, C). See setup.c for the format.
// Nothing running and nothing due: 13 clocks with the call.
// In the command loop: r4 c, r6 6502 memory, r7 pc, r8 commands left, r9 y.
.macro RD16 dst, tmp                   // dst = 16 bit word at pc+1 (wraps); tmp: index
	adds \tmp, r7, #1
	uxth \tmp, \tmp
	ldrb \dst, [r6, \tmp]
	adds \tmp, #1
	uxth \tmp, \tmp
	ldrb r3, [r6, \tmp]
	lsls r3, #8
	orrs \dst, r3
.endm
.macro REGWRITE                        // live[r2] = r3 if r2 is a line register; uses r0, r6
	cmp  r2, #96                       // 1
	bhs  9f                            // 1
	ldr  r0, [r4, #CU_REGMASK]         // 2
	lsrs r6, r2, #5                    // 1
	lsls r6, #2                        // 1
	ldr  r0, [r0, r6]                  // 2
	movs r6, #31                       // 1
	ands r6, r2                        // 1
	lsrs r0, r6                        // 1
	lsrs r0, #1                        // 1  carry: allowed
	bcc  9f                            // 1
	ldr  r0, [r4, #CU_LIVE]            // 2
	strb r3, [r0, r2]                  // 2
	lsrs r6, r2, #4                    // 1  its 16 bytes changed
	movs r0, #1                        // 1
	lsls r0, r6                        // 1
	ldr  r6, [r4, #CU_DIRTY]           // 2
	orrs r6, r0                        // 1
	str  r6, [r4, #CU_DIRTY]           // 2
9:
.endm

.section .time_critical.fx_copper, "ax"
.global fx_copper_full
.type fx_copper_full,%function
.thumb_func
fx_copper_full:
	push {r4-r7, lr}
	mov  r2, r8
	mov  r3, r9
	push {r2, r3}
	mov  r4, r0
	mov  r9, r1
	ldr  r6, [r4, #CU_ACTIVE]
	cmp  r6, #0
	beq  .Lcu_cmds
	movs r7, #CU_SLOT              // r6 slots left to look at, r7 slot
	adds r7, r4
	b    2f
1:	adds r7, #32
2:	lsrs r6, #1                    // 1  carry: this slot runs
	bcc  1b
	ldrb r0, [r7, #SL_ENTRY]       // 2
	ldr  r2, [r4, #CU_PAL]         // 2  r2 = the entry's words
	lsls r3, r0, #4                // 1
	adds r2, r3                    // 1
	ldr  r5, [r4, #CU_RGB]         // 2  r5 = the entry's RGB
	lsls r3, r0, #1                // 1
	adds r3, r0                    // 1
	adds r5, r3                    // 1
	ldr  r1, [r4, #CU_LUT]         // 2
	ldrb r0, [r7, #SL_TYPE]        // 2
	cmp  r0, #0                    // 1
	bne  .Lcu_table                // 1
	.irp ch,0,1,2                  // GRAD: 14 a channel (blue, green, red)
	ldr  r0, [r7, #8*\ch]          // 2  acc (8.24)
	ldr  r3, [r7, #8*\ch+4]        // 2  step
	adds r0, r3                    // 1
	str  r0, [r7, #8*\ch]          // 2
	lsrs r0, #24                   // 1  level
	strb r0, [r5, #2-\ch]          // 2
	lsls r0, #4                    // 1
	ldr  r0, [r1, r0]              // 2  pair word
	str  r0, [r2, #4*\ch]          // 2
	.endr
	ldrh r0, [r7, #SL_COUNT]       // 2
	subs r0, #1                    // 1
	strh r0, [r7, #SL_COUNT]       // 2
	bne  .Lcu_next                 // 1
	.irp k,0,1,2                   // the last line: the target exactly
	ldrb r0, [r7, #SL_TGT+\k]
	strb r0, [r5, #\k]
	lsls r0, #4
	ldr  r0, [r1, r0]
	str  r0, [r2, #8-4*\k]
	.endr
.Lcu_free:                         // the slot is free
	subs r0, r7, r4
	subs r0, #CU_SLOT
	lsrs r0, #5
	movs r3, #1
	lsls r3, r0
	ldr  r0, [r4, #CU_ACTIVE]
	bics r0, r3
	str  r0, [r4, #CU_ACTIVE]
.Lcu_next:
	cmp  r6, #0                    // 1
	beq  .Lcu_cmds                 // 1
	b    1b                        // 2
.Lcu_table:                        // TABLE: R,G,B bytes from 6502 memory, a triple a line
	push {r6}
	ldr  r3, [r4, #CU_MEM]         // 2
	ldr  r0, [r7, #SL_ACCB]        // 2  6502 address
	.irp k,0,1,2                   // 11 a channel
	ldrb r6, [r3, r0]
	strb r6, [r5, #\k]
	lsls r6, #4
	ldr  r6, [r1, r6]
	str  r6, [r2, #8-4*\k]
	adds r0, #1
	uxth r0, r0
	.endr
	str  r0, [r7, #SL_ACCB]
	pop  {r6}
	ldrh r0, [r7, #SL_COUNT]
	subs r0, #1
	strh r0, [r7, #SL_COUNT]
	bne  .Lcu_next
	b    .Lcu_free

.Lcu_cmds:
	ldr  r3, [r4, #CU_WAIT]
	mov  r0, r9
	cmp  r0, r3
	bhs  8f
	b    .Lcu_done
8:	movs r0, #CU_CMDS
	mov  r8, r0
	ldr  r6, [r4, #CU_MEM]
	ldr  r7, [r4, #CU_PC]
.Lcu_cmd:
	ldrb r0, [r6, r7]              // 2
	lsrs r1, r0, #4                // 1
	beq  .Lcu_ctl                  // 1
	cmp  r1, #1                    // 1
	bne  8f                        // 1
	b    .Lcu_set                  // 2
8:	cmp  r1, #4                    // 1
	bne  8f                        // 1
	b    .Lcu_reg
8:
	cmp  r1, #3
	bhi  .Lcu_end
	str  r7, [r4, #CU_PC]          // GRAD, TABLE: in C
	mov  r0, r4
	mov  r1, r9
	ldr  r2, =fx_copper_cmd
	blx  r2
	ldr  r7, [r4, #CU_PC]
	b    .Lcu_count
.Lcu_ctl:
	cmp  r0, #1
	beq  .Lcu_wait
	cmp  r0, #2
	beq  .Lcu_skip
	cmp  r0, #3
	beq  .Lcu_jump
	cmp  r0, #4
	beq  .Lcu_bank
.Lcu_end:                          // END (and unknown commands)
	movs r0, #1
	lsls r0, #16
	subs r0, #1
	str  r0, [r4, #CU_WAIT]
	b    .Lcu_store
.Lcu_wait:
	RD16 r2, r1
	adds r7, #3
	uxth r7, r7
	mov  r0, r9
	cmp  r2, r0
	bhi  8f
	b    .Lcu_count                // passed: on with the next
8:	str  r2, [r4, #CU_WAIT]
	b    .Lcu_store
.Lcu_skip:
	adds r1, r7, #1
	uxth r1, r1
	ldrb r2, [r6, r1]
	cmp  r2, #0
	bne  3f
	movs r2, #1
	lsls r2, #8
3:	add  r2, r9
	str  r2, [r4, #CU_WAIT]
	adds r7, #2
	uxth r7, r7
	b    .Lcu_store
.Lcu_jump:
	RD16 r7, r1
	b    .Lcu_count
.Lcu_bank:
	adds r1, r7, #1
	uxth r1, r1
	ldrb r2, [r6, r1]
	str  r2, [r4, #CU_BANK]
	adds r7, #2
	uxth r7, r7
	b    .Lcu_count

.Lcu_set:                          // SET e r g b: ~70
	lsls r0, #28                   // 1
	lsrs r0, #28                   // 1
	ldr  r1, [r4, #CU_BANK]        // 2
	adds r0, r1                    // 1
	uxtb r0, r0                    // 1  entry
	ldr  r1, [r4, #CU_ACTIVE]      // 2
	cmp  r1, #0                    // 1
	beq  4f                        // 2
	movs r3, #CU_SLOT+SL_ENTRY     // a run on this entry stops
	adds r3, r4
	.irp s,0,1,2,3
	ldrb r2, [r3]
	cmp  r2, r0
	bne  5f
	movs r2, #1<<\s
	bics r1, r2
5:	adds r3, #32
	.endr
	str  r1, [r4, #CU_ACTIVE]
4:	ldr  r1, [r4, #CU_RGB]         // 2
	lsls r2, r0, #1                // 1
	adds r2, r0                    // 1
	adds r1, r2                    // 1  r1 = RGB
	ldr  r2, [r4, #CU_PAL]         // 2
	lsls r0, #4                    // 1
	adds r0, r2                    // 1  r0 = words
	ldr  r2, [r4, #CU_LUT]         // 2
	adds r5, r7, #1                // 1
	.irp k,0,1,2                   // 11 a channel
	uxth r5, r5
	ldrb r3, [r6, r5]
	strb r3, [r1, #\k]
	lsls r3, #4
	ldr  r3, [r2, r3]
	str  r3, [r0, #8-4*\k]
	adds r5, #1
	.endr
	adds r7, #4                    // 1
	uxth r7, r7                    // 1
	b    .Lcu_count                // 2

.Lcu_reg:                          // REG o v / REGW o lo hi: ~40 / ~60
	mov  r1, r0                    // 1
	subs r1, #0x40                 // 1  0 REG, 1 REGW
	cmp  r1, #1
	bhi  .Lcu_end
	adds r5, r7, #1
	uxth r5, r5
	ldrb r2, [r6, r5]              // offset
	adds r5, #1
	uxth r5, r5
	ldrb r3, [r6, r5]              // value / low byte
	REGWRITE
	cmp  r1, #0
	beq  6f
	ldr  r6, [r4, #CU_MEM]
	adds r5, #1
	uxth r5, r5
	ldrb r3, [r6, r5]              // high byte
	adds r2, #1
	REGWRITE
6:	ldr  r6, [r4, #CU_MEM]
	adds r7, #3
	add  r7, r1
	uxth r7, r7

.Lcu_count:
	mov  r0, r8                    // 1
	subs r0, #1                    // 1
	mov  r8, r0                    // 1
	beq  7f                        // 1
	b    .Lcu_cmd                  // 2
7:	mov  r0, r9                    // 8 run: the rest from the next line
	adds r0, #1
	str  r0, [r4, #CU_WAIT]
.Lcu_store:
	str  r7, [r4, #CU_PC]
	movs r0, #CU_CMDS                  // commands run, for the cost rule
	mov  r1, r8
	subs r0, r1
	str  r0, [r4, #CU_RAN]
.Lcu_done:
	pop  {r2, r3}
	mov  r8, r2
	mov  r9, r3
	pop  {r4-r7, pc}
.ltorg
