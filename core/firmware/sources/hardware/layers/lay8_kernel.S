@ lay8_kernel.S -- mode 8: objects drawn over a finished line of TMDS symbols, and a line of
@ one colour. Original code; the idea of masking symbols in the line and the colour words are
@ those of hires-lab/rrb. Thumb-1, Cortex-M0+ (RP2040 core 1).
@ Clocks in the comments are the bench's: ALU 1, load/store 2, ldm/stm 1+N, branch taken 2 / not 1.
@
@ The line: 3 lanes of 320 words (blue +0, green +1280, red +2560 bytes); a word is two pixels,
@ the left one's symbol in bits 0-9, the right one's in bits 10-19. Every symbol is DC balanced
@ by itself (text_zsym), so a pixel is replaced by putting another symbol in its 10 bits.
@
@     void m8_objects(const m8_ctx *c, const uint8_t *idx, const uint8_t *end);
@ draws the objects idx[0], idx[1] .. (numbers into c->obj, all on line c->y) in that order, so
@ the last one is in front. An object is a row of cells of 8 pixels, each a glyph number (lay8.h,
@ m8_obj, as LAY8Frame made it). For each object, two steps:
@
@ 1. The row is gathered into a stream of groups, a group being the 8 pixels of the screen from
@    a multiple of 8: the cells' glyph lines, mirrored if the object is, shifted right by the
@    object's place in its first group (s = 0..7). n cells give n + 1 groups (the last is empty
@    if s = 0). 1bpp: a byte a group, bit 7 the left pixel. 4bpp: a word, the left pixel in the
@    top 4 bits. Groups begin at pixels 0, 8, ..: a group is on the screen or not, and no pixel
@    has to be clipped.
@ 2. The groups on the screen are drawn, 4 words of each lane a group:
@    1bpp transparent  the ink's 6 half words wait in registers; a pair of pixels is nothing,
@                      one word stored (both), or a word read, masked and stored (one).
@    1bpp opaque       a record of 16 words on the stack has the 4 pairs of ink and paper for
@                      each lane: a pair is 3 words loaded and stored. The first and the last
@                      group, which the object covers in part, go pair by pair (k2_part).
@    4bpp              a pixel's symbols are its colour's entry of the colour table; a pair is
@                      nothing, one entry masked into the line, or two entries joined.
@
@ Glyph sets are as the program has them: 1bpp 8 bytes a glyph, bit 7 the left pixel; 4bpp 32
@ bytes a glyph, the high nibble of a byte the left pixel, at an address that is a multiple of 4.
@ What the cells and glyph numbers lead to is read wherever it is: a hard fault on the way ends
@ the call (lbStack, see lay_kernel.S), the line stays as far as it was drawn.

#include "lay8.h"

        .syntax unified
        .cpu cortex-m0plus
        .thumb

        .equ F_IDX, 0               @ the next object's number
        .equ F_END, 4
        .equ F_LINE, 8              @ a copy of the m8_ctx
        .equ F_Y, 12
        .equ F_OBJ, 16
        .equ F_COL, 20
        .equ F_BUF, 24
        .equ F_REV, 28
        .equ F_O, 32                @ the object being drawn
        .equ F_REC, 36              @ opaque: 4 pairs of {blue, green, red, -}
        .equ F_SIZE, 100

@ ---------------------------------------------------------------------------- 1bpp transparent
@ In the loop: r0-r2 the lanes, r3 the group, r4 temp, r5 0x3ff, r6 stream, r7 its end,
@ r8/r9 blue ink as a left / right pixel, r10/r11 green, r12/lr red.
.macro LEFT1 o                      @ the left pixel of word o in ink          18
        ldr  r4, [r0, #\o]
        bics r4, r5
        add  r4, r8
        str  r4, [r0, #\o]
        ldr  r4, [r1, #\o]
        bics r4, r5
        add  r4, r10
        str  r4, [r1, #\o]
        ldr  r4, [r2, #\o]
        bics r4, r5
        add  r4, r12
        str  r4, [r2, #\o]
.endm

.macro RIGHT1 o                     @ the right pixel                          18
        ldr  r4, [r0, #\o]
        ands r4, r5
        add  r4, r9
        str  r4, [r0, #\o]
        ldr  r4, [r1, #\o]
        ands r4, r5
        add  r4, r11
        str  r4, [r1, #\o]
        ldr  r4, [r2, #\o]
        ands r4, r5
        add  r4, lr
        str  r4, [r2, #\o]
.endm

@ pair k of the group (bits 7-2k, 6-2k of r3) -> word k: none 5, left 23, right 24, both 16
.macro PAIR1 k
        lsls r4, r3, #(25+2*\k)     @ 1  C = left pixel, N = right pixel
        bcc  5f                     @ 1 / 2
        bmi  7f                     @ 1 / 2
        LEFT1 4*\k
        b    9f
5:      bpl  9f
        RIGHT1 4*\k
        b    9f
7:      mov  r4, r8                 @ both: nothing read
        add  r4, r9
        str  r4, [r0, #4*\k]
        mov  r4, r10
        add  r4, r11
        str  r4, [r1, #4*\k]
        mov  r4, r12
        add  r4, lr
        str  r4, [r2, #4*\k]
9:
.endm

@ ---------------------------------------------------------------------------- 1bpp opaque
@ In the loop: r0-r2 the lanes, r3 the group, r4-r6 a pair's words, r7 temp, r8 the record,
@ r9 stream, r10 its end, r12 what the last group is covered with (255: all of it).
.macro OPAIR k                      @ pair k of the group -> word k            14
        lsls r7, r3, #(24+2*\k)
        lsrs r7, #30                @ left pixel * 2 + right pixel
        lsls r7, #4
        add  r7, r8
        ldm  r7!, {r4, r5, r6}
        str  r4, [r0, #4*\k]
        str  r5, [r1, #4*\k]
        str  r6, [r2, #4*\k]
.endm

.macro RECLANE l                    @ lane l of the record: r0 ink, r1 paper entry, r7 record  18
        ldr  r2, [r0, #4*\l]
        ldr  r3, [r1, #4*\l]
        lsls r4, r2, #10
        lsls r5, r3, #10
        adds r6, r3, r5             @ paper, paper
        str  r6, [r7, #4*\l]
        adds r6, r3, r4             @ paper, ink
        str  r6, [r7, #16+4*\l]
        adds r6, r2, r5             @ ink, paper
        str  r6, [r7, #32+4*\l]
        adds r6, r2, r4             @ ink, ink
        str  r6, [r7, #48+4*\l]
.endm

.macro HALFL w, p                   @ the left pixel of the word at p from w
        ldr  r7, [\p]
        lsrs r7, #10
        lsls r7, #10
        lsls \w, #22
        lsrs \w, #22
        orrs r7, \w
        str  r7, [\p]
.endm

.macro HALFR w, p                   @ the right pixel
        ldr  r7, [\p]
        lsls r7, #22
        lsrs r7, #22
        lsrs \w, #10
        lsls \w, #10
        orrs r7, \w
        str  r7, [\p]
.endm

@ ---------------------------------------------------------------------------- 4bpp
@ In the loop: r0-r2 the lanes, r3 temp, r4-r6 the left pixel's symbols, r7 temp, r8 the colour
@ table at the object's COLOUR, r9 stream, r10 its end, r11 the group.
@ pair k of the group (byte 3-k of r11) -> word k: none 5, left 38, right 37, both 36
.macro PAIR4 k
        mov  r7, r11                @ 1
 .if \k == 0
        lsrs r7, #24                @ 1  left pixel * 16 + right pixel
 .else
        lsls r7, #(8*\k)
        lsrs r7, #24
 .endif
        beq  9f                     @ 1 / 2
        lsrs r4, r7, #4             @ 1
        beq  6f                     @ 1 / 2
        lsls r4, #4                 @ 1
        add  r4, r8                 @ 1
        ldm  r4, {r4, r5, r6}       @ 4  the left pixel's blue, green, red
        lsls r7, #28                @ 1
        beq  5f                     @ 1 / 2
        lsrs r7, #24                @ 1
        add  r7, r8                 @ 1  the right pixel's
        ldr  r3, [r7]               @ 6 a lane
        lsls r3, #10
        orrs r4, r3
        str  r4, [r0, #4*\k]
        ldr  r3, [r7, #4]
        lsls r3, #10
        orrs r5, r3
        str  r5, [r1, #4*\k]
        ldr  r3, [r7, #8]
        lsls r3, #10
        orrs r6, r3
        str  r6, [r2, #4*\k]
        b    9f
5:      ldr  r3, [r0, #4*\k]        @ the left pixel only: 7 a lane
        lsrs r3, #10
        lsls r3, #10
        orrs r3, r4
        str  r3, [r0, #4*\k]
        ldr  r3, [r1, #4*\k]
        lsrs r3, #10
        lsls r3, #10
        orrs r3, r5
        str  r3, [r1, #4*\k]
        ldr  r3, [r2, #4*\k]
        lsrs r3, #10
        lsls r3, #10
        orrs r3, r6
        str  r3, [r2, #4*\k]
        b    9f
6:      lsls r7, #4                 @ the right pixel only: 8 a lane
        add  r7, r8
        ldm  r7!, {r4, r5, r6}
        ldr  r3, [r0, #4*\k]
        lsls r3, #22
        lsrs r3, #22
        lsls r4, #10
        orrs r3, r4
        str  r3, [r0, #4*\k]
        ldr  r3, [r1, #4*\k]
        lsls r3, #22
        lsrs r3, #22
        lsls r5, #10
        orrs r3, r5
        str  r3, [r1, #4*\k]
        ldr  r3, [r2, #4*\k]
        lsls r3, #22
        lsrs r3, #22
        lsls r6, #10
        orrs r3, r6
        str  r3, [r2, #4*\k]
9:
.endm

@ The object's part of the stream and of the line: r4 the object, r6 the first group shown,
@ r7 the end (\shift: log2 of the bytes a group), r0-r2 the lanes there.          22
.macro WHERE shift
        ldr  r4, [sp, #F_O]
        ldr  r6, [sp, #F_BUF]
        ldrb r3, [r4, #O8_SKIP]
        ldrb r7, [r4, #O8_G]
 .if \shift
        lsls r3, #\shift
        lsls r7, #\shift
 .endif
        adds r6, r3
        adds r7, r6
        ldrh r3, [r4, #O8_LANE]
        ldr  r0, [sp, #F_LINE]
        adds r0, r3
        movs r3, #5
        lsls r3, #8
        adds r1, r0, r3
        adds r2, r1, r3
.endm

@ ---------------------------------------------------------------------------- the objects
        .section .scratch_x.m8_objects, "ax"
        .global m8_objects
        .type m8_objects, %function
        .thumb_func
m8_objects:
        push {r4-r7, lr}
        mov  r4, r8
        mov  r5, r9
        mov  r6, r10
        mov  r7, r11
        push {r4-r7}
        ldr  r3, =lbStack           @ where a hard fault may return to (lay_kernel.S)
        mov  r4, sp
        str  r4, [r3]
        sub  sp, #F_SIZE
        str  r1, [sp, #F_IDX]
        str  r2, [sp, #F_END]
        ldm  r0!, {r2-r7}           @ the line, y, objects, colours, buffer, reverse
        add  r0, sp, #F_LINE
        stm  r0!, {r2-r7}

m8_next:                            @ an object: 46 (flip Y 49) to the stream
        ldr  r7, [sp, #F_IDX]       @ 2
        ldr  r6, [sp, #F_END]       @ 2
        cmp  r7, r6                 @ 1
        bne  1f                     @ 2
        b    m8_done
1:      ldrb r4, [r7]               @ 2
        adds r7, #1                 @ 1
        str  r7, [sp, #F_IDX]       @ 2
        lsls r5, r4, #1             @ 1
        adds r4, r5                 @ 1
        lsls r4, #3                 @ 1  * 24
        ldr  r5, [sp, #F_OBJ]       @ 2
        adds r4, r5                 @ 1
        str  r4, [sp, #F_O]         @ 2
        ldr  r7, [sp, #F_Y]         @ 2
        movs r6, #O8_Y              @ 1
        ldrsh r6, [r4, r6]          @ 2
        subs r7, r6                 @ 1  line of the object
        ldrb r5, [r4, #O8_KIND]     @ 2
        lsrs r6, r5, #4             @ 1  C = flip Y
        bcc  2f                     @ 2 / 1
        ldrh r6, [r4, #O8_H8]       @ 2
        subs r7, r6, r7             @ 1
        subs r7, #1                 @ 1
2:      lsrs r1, r7, #3             @ 1  its row
        ldrb r6, [r4, #O8_STRIDE]   @ 2
        muls r1, r6                 @ 1
        ldr  r6, [r4, #O8_CELLS]    @ 2
        adds r1, r6                 @ 1  r1 = the row's cell drawn first
        lsls r7, #29                @ 1
        lsrs r7, #29                @ 1  r7 = line in the glyph
        ldr  r2, [r4, #O8_SET]      @ 2
        ldrb r3, [r4, #O8_N]        @ 2  r3 = cells
        ldrb r6, [r4, #O8_S]        @ 2  r6 = s
        ldr  r0, [sp, #F_BUF]       @ 2
        lsrs r4, r5, #2             @ 1  C = 4bpp, bit 0 = flip X
        bcc  3f                     @ 2
        b    m8_four

@ 1bpp: the stream, a byte a group. 16 a cell (mirrored 18), and 4.
3:      adds r2, r7                 @ this line of glyph 0
        movs r5, #0                 @ the cells so far, the last in bits 7-0
        lsrs r4, #1                 @ C = flip X
        bcs  p1_flip
        adds r3, r1                 @ the cell after the last
p1:     ldrb r4, [r1]               @ 2  glyph
        adds r1, #1                 @ 1
        lsls r4, #3                 @ 1
        ldrb r4, [r2, r4]           @ 2  its line
        lsls r5, #8                 @ 1
        orrs r5, r4                 @ 1
        movs r4, r5                 @ 1
        lsrs r4, r6                 @ 1  the group: s pixels of the cell before, 8 - s of this
        strb r4, [r0]               @ 2
        adds r0, #1                 @ 1
        cmp  r1, r3                 @ 1
        bne  p1                     @ 2
        b    p1_end
p1_flip:
        ldr  r7, [sp, #F_REV]
        subs r3, r1, r3             @ the cells go down
p1f:    ldrb r4, [r1]
        subs r1, #1
        lsls r4, #3
        ldrb r4, [r2, r4]
        ldrb r4, [r7, r4]           @ 2  mirrored
        lsls r5, #8
        orrs r5, r4
        movs r4, r5
        lsrs r4, r6
        strb r4, [r0]
        adds r0, #1
        cmp  r1, r3
        bne  p1f
p1_end: lsls r5, #8                 @ the group the last cell ends in (s = 0: empty)
        lsrs r5, r6
        strb r5, [r0]
        WHERE 0
        ldrb r5, [r4, #O8_KIND]
        lsrs r3, r5, #1             @ C = opaque
        bcc  4f
        b    m8_opaque

@ 1bpp transparent: the ink
4:      ldrb r3, [r4, #O8_COLOUR]
        lsls r3, #4
        ldr  r4, [sp, #F_COL]
        adds r3, r4
        ldm  r3, {r3, r4, r5}       @ its blue, green, red symbols
        mov  r8, r3
        lsls r3, #10
        mov  r9, r3
        mov  r10, r4
        lsls r4, #10
        mov  r11, r4
        mov  r12, r5
        lsls r5, #10
        mov  lr, r5
        ldr  r5, =0x3ff
        b    k1
k1_done:
        b    m8_next
k1_next:                            @ a group: 12, an empty one 11
        adds r0, #16                @ 3
        adds r1, #16
        adds r2, #16
        cmp  r6, r7                 @ 1
        beq  k1_done                @ 1
k1:     ldrb r3, [r6]               @ 2
        adds r6, #1                 @ 1
        cmp  r3, #0                 @ 1
        beq  k1_next                @ 1 / 2
        PAIR1 0
        PAIR1 1
        PAIR1 2
        PAIR1 3
        b    k1_next                @ 2
        .ltorg

@ 1bpp opaque: the record, then the groups
m8_opaque:
        ldr  r7, [sp, #F_COL]
        ldrb r0, [r4, #O8_COLOUR]
        lsls r0, #4
        adds r0, r7                 @ the ink's symbols
        ldrb r1, [r4, #O8_PAPER]
        lsls r1, #4
        adds r1, r7                 @ the paper's
        add  r7, sp, #F_REC
        mov  r8, r7
        RECLANE 0
        RECLANE 1
        RECLANE 2
        WHERE 0
        mov  r9, r6
        mov  r10, r7
        ldrb r5, [r4, #O8_KIND]
        ldrb r3, [r4, #O8_S]
        movs r4, #255
        lsrs r4, r3                 @ r4: what the object covers of the group it begins in,
        mvns r3, r4
        uxtb r3, r3                 @ r3: of the group it ends in
        lsls r6, r5, #27            @ C = that one is shown, N = the first is
        bmi  1f
        movs r4, #255               @ (movs leaves C)
1:      bcs  2f
        movs r3, #255
2:      mov  r6, r9
        adds r6, #1
        cmp  r6, r10                @ one group only: both
        bne  3f
        ands r4, r3
        movs r3, #255
3:      mov  r12, r3
        cmp  r4, #255
        beq  4f
        bl   k2_part                @ the first group in part
4:      mov  r3, r12
        cmp  r3, #255
        beq  5f
        mov  r7, r10                @ the last group apart
        subs r7, #1
        mov  r10, r7
5:      mov  r7, r9
        cmp  r7, r10
        beq  7f
6:      ldrb r3, [r7]               @ a group: 67
        adds r7, #1
        mov  r9, r7
        OPAIR 0
        OPAIR 1
        OPAIR 2
        OPAIR 3
        adds r0, #16
        adds r1, #16
        adds r2, #16
        mov  r7, r9
        cmp  r7, r10
        bne  6b
7:      mov  r4, r12
        cmp  r4, #255
        beq  8f
        bl   k2_part
8:      b    m8_next

@ The group at r9, the pixels in r4 only (bit 7 the left one); on to the next group.
k2_part:
        mov  r7, r9
        ldrb r3, [r7]
        adds r7, #1
        mov  r9, r7
        mov  r11, r0
        lsls r3, #8
        lsls r4, #24
        orrs r3, r4                 @ which pixels in bits 31-24, the group in 15-8
1:      lsls r7, r3, #16
        lsrs r7, #30
        lsls r7, #4
        add  r7, r8
        ldm  r7!, {r4, r5, r6}      @ the pair's words
        lsls r7, r3, #1             @ C = the left pixel, N = the right
        bcc  3f
        bpl  4f
        str  r4, [r0]
        str  r5, [r1]
        str  r6, [r2]
        b    5f
3:      bpl  5f
        HALFR r4, r0
        HALFR r5, r1
        HALFR r6, r2
        b    5f
4:      HALFL r4, r0
        HALFL r5, r1
        HALFL r6, r2
5:      adds r0, #4
        adds r1, #4
        adds r2, #4
        lsls r3, #2
        lsrs r7, r3, #24            @ pixels left?
        bne  1b
        mov  r0, r11                @ the lanes of the next group
        adds r0, #16
        movs r7, #5
        lsls r7, #8
        adds r1, r0, r7
        adds r2, r1, r7
        bx   lr

@ 4bpp: the stream, a word a group. 18 a cell (mirrored 24), and 3.
m8_four:
        lsls r7, #2
        adds r2, r7                 @ this line of glyph 0
        lsls r6, #2                 @ 4 s
        movs r7, #32
        subs r7, r6                 @ 32 - 4 s
        movs r5, #0                 @ the cell before
        lsrs r4, #1                 @ C = flip X
        bcs  p4_flip
        adds r3, r1
p4:     ldrb r4, [r1]               @ 2
        adds r1, #1                 @ 1
        lsls r4, #5                 @ 1
        ldr  r4, [r2, r4]           @ 2  8 pixels, the first in bits 7-4
        rev  r4, r4                 @ 1  in bits 31-28
        lsls r5, r7                 @ 1  the last s pixels of the cell before (s = 0: none)
        mov  r12, r4                @ 1
        lsrs r4, r6                 @ 1
        orrs r4, r5                 @ 1
        mov  r5, r12                @ 1
        stm  r0!, {r4}              @ 2
        cmp  r1, r3                 @ 1
        bne  p4                     @ 2
        b    p4_end
p4_flip:
        subs r4, r1, r3
        mov  r8, r4                 @ the cells go down
        ldr  r3, =0x0f0f0f0f
p4f:    ldrb r4, [r1]
        subs r1, #1
        lsls r4, #5
        ldr  r4, [r2, r4]
        lsls r5, r7
        mov  r12, r5
        lsrs r5, r4, #4             @ 6  the two pixels of each byte change places: the
        ands r5, r3                 @    last pixel is in bits 31-28
        ands r4, r3
        lsls r4, #4
        orrs r4, r5
        mov  r5, r12
        mov  r12, r4
        lsrs r4, r6
        orrs r4, r5
        mov  r5, r12
        stm  r0!, {r4}
        cmp  r1, r8
        bne  p4f
p4_end: lsls r5, r7
        stm  r0!, {r5}
        WHERE 2
        mov  r9, r6
        mov  r10, r7
        ldrb r3, [r4, #O8_COLOUR]
        lsls r3, #4
        ldr  r5, [sp, #F_COL]
        adds r3, r5
        mov  r8, r3                 @ colour 0 of the object
        b    k3
k3_done:
        b    m8_next
k3_next:                            @ a group: 15, an empty one 12
        adds r0, #16
        adds r1, #16
        adds r2, #16
k3:     mov  r7, r9
        cmp  r7, r10
        beq  k3_done
        ldm  r7!, {r3}
        mov  r9, r7
        cmp  r3, #0
        beq  k3_next
        mov  r11, r3
        PAIR4 0
        PAIR4 1
        PAIR4 2
        PAIR4 3
        b    k3_next

m8_done:
        add  sp, #F_SIZE
        ldr  r0, =lbStack
        movs r1, #0
        str  r1, [r0]
        pop  {r4-r7}
        mov  r8, r4
        mov  r9, r5
        mov  r10, r6
        mov  r11, r7
        pop  {r4-r7, pc}
        .ltorg

@ ---------------------------------------------------------------------------- a line of one colour
@ void m8_fill(uint32_t *line, const uint32_t *bgr): 320 words of bgr[0], of bgr[1], of bgr[2].
@ 1400 clocks.
        .section .scratch_x.m8_fill, "ax"
        .global m8_fill
        .type m8_fill, %function
        .thumb_func
m8_fill:
        push {r4-r7, lr}
        movs r7, #3
1:      ldm  r1!, {r2}
        movs r3, r2
        movs r4, r2
        movs r5, r2
        movs r6, #20
2:      stm  r0!, {r2-r5}           @ 16 words: 23
        stm  r0!, {r2-r5}
        stm  r0!, {r2-r5}
        stm  r0!, {r2-r5}
        subs r6, #1
        bne  2b
        subs r7, #1
        bne  1b
        pop  {r4-r7, pc}
