@ text/kernel.S -- 80 column text line kernels for 640x480 DVI lines (Neo6502 hires-lab)
@ Original code (nothing from PicoDVI). Cortex-M0+ (RP2040 core 1), Thumb-1.
@ Clocks as the bench counts them: ALU 1, load/store 2 (SIO 1), ldm/stm 1+N, branch taken 2.
@ Prototypes, tables and their cost: text.h, setup.c, NOTES.md.
@
@ One pass over the cells writes all three lanes. Per cell the colour byte picks a 64 byte block
@ of the colour table CT (16 KB, built in the vertical blank by text_build_table() in setup.c):
@     CT + 64*col + 16*b = { blue word, green word, red word, 0 }
@ b = 2 pixel bits (bit 0 = left pixel, 1 = ink). So a word of the line is one 3-word ldm from
@ CT + 64*col + 16*b, and four such entries make the 12 words of a cell.
@
@ interp0 makes the 4 entry addresses of a cell:
@     BASE1  = CT + 64*col          (written once a cell)
@     ACCUM0 = f << 4               (f = font row byte, bit 0 = leftmost pixel)
@     lane1  = (ACCUM0 & 0x30) + BASE1        (cross input: reads ACCUM0)
@     lane0  = ACCUM0 >> 2                    (written back on each POP)
@   so four POP_LANE1 reads give the entries of pixel pairs 0,1,2,3.
@ interp1 is two byte pointers walking together (ADD_RAW, base 1): lane0 = &chars[i],
@   lane1 = &colours[i]; PEEK_LANE1 then POP_LANE0 gives both and steps both (or one record
@   pointer, base 8, for text_line_rec).
@ Stores: 6 stm of 2 words, the lanes zig-zagging B,G,R (words 0,1) then R,G,B (words 2,3), so
@   one cell needs four pointer hops (+1272, +1272, -1288, -1288) and ends at the next cell.
@
@ Functions (sizes with TEXT_UNROLL 4 / 2):
@   text_line            80 cells, chars + colours + font row          56 a cell   344 / 228 B
@   text_line_bits       80 cells, 1bpp bitmap bytes + colours         53 a cell   324 / 216 B
@   text_row_prep        records {CT+64*col, char} for a row           11 a cell    36 B
@   text_line_rec        80 cells from records                         52 a cell   300 / 200 B
@   text_line_scroll     81 cells, offset 0..7 (text_edge, 36 B)                   876 B
@   text_line_rec_scroll 81 records, offset 0..7 (text_edge)                       752 B
@ Registers in the loops: r0 out (blue lane), r7 = SIO interp0, r8 font row, r9 end,
@ r10 = 1272, r11 = -1288, r12 = CT; r1-r6 scratch. Both interpolators of the calling core are
@ left configured this kernel's way (nothing else on core 1 may rely on them).

        .syntax unified
        .cpu cortex-m0plus
        .thumb

        .equ SIO_I0, 0xd0000080
        .equ I_ACC0, 0x00
        .equ I_ACC1, 0x04
        .equ I_BASE0, 0x08
        .equ I_BASE1, 0x0c
        .equ I_BASE2, 0x10
        .equ I_POP0, 0x14
        .equ I_POP1, 0x18
        .equ I_PEEK0, 0x20
        .equ I_PEEK1, 0x24
        .equ I_CTRL0, 0x2c
        .equ I_CTRL1, 0x30
        .equ I1, 0x40                           @ interp1 = interp0 + 0x40

        .equ CTRL_STEP2, (2 | (0<<5) | (31<<10))                @ lane0: accum0 >> 2
        .equ CTRL_PAIR,  (0 | (4<<5) | (5<<10) | (1<<16))       @ lane1: accum0 & 0x30, cross
        .equ CTRL_RAW,   (1<<18)                                @ accum + base

#ifndef TEXT_UNROLL
#define TEXT_UNROLL 4       /* cells a loop pass in text_line(_bits): 4 (or 2: -116 bytes, +60 clocks) */
#endif
#ifndef TEXT_ODD_SCROLL
#define TEXT_ODD_SCROLL 1   /* text_line_scroll takes odd offsets (approximate colours, see below) */
#endif

        .equ HOP_UP, 1280-8
        .equ HOP_DN, -1280-8

@ ------------------------------------------------------------------ the cell
@ Entries of the 4 pixel pairs are popped from interp0 and stored; 42 clocks, 18 instructions.
.macro PAIRS
        ldr  r4, [r7, #I_POP1]          @ 1  entry of pair 0
        ldm  r4!, {r1, r2, r3}          @ 4  B0 G0 R0
        ldr  r4, [r7, #I_POP1]          @ 1  entry of pair 1
        ldm  r4, {r4, r5, r6}           @ 4  B1 G1 R1
        stm  r0!, {r1, r4}              @ 3  blue words 0,1
        add  r0, r10                    @ 1
        stm  r0!, {r2, r5}              @ 3  green
        add  r0, r10                    @ 1
        stm  r0!, {r3, r6}              @ 3  red: r0 = red + 8
        ldr  r4, [r7, #I_POP1]          @ 1  pair 2
        ldm  r4!, {r1, r2, r3}          @ 4
        ldr  r4, [r7, #I_POP1]          @ 1  pair 3
        ldm  r4, {r4, r5, r6}           @ 4
        stm  r0!, {r3, r6}              @ 3  red words 2,3
        add  r0, r11                    @ 1
        stm  r0!, {r2, r5}              @ 3  green
        add  r0, r11                    @ 1
        stm  r0!, {r1, r4}              @ 3  blue: r0 = next cell
.endm

@ colour byte at [r1] -> BASE1 = CT + 64*col. 5 clocks
.macro COLOUR
        ldrb r1, [r1]                   @ 2  colour byte
        lsls r1, r1, #6                 @ 1
        add  r1, r12                    @ 1
        str  r1, [r7, #I_BASE1]         @ 1
.endm

@ char + font cell: 56 clocks, 29 instructions (58 bytes)
.macro CELL_CHAR
        ldr  r1, [r7, #I1+I_PEEK1]      @ 1  &colours[i]
        ldr  r2, [r7, #I1+I_POP0]       @ 1  &chars[i], both pointers step
        ldrb r2, [r2]                   @ 2  char
        add  r2, r8                     @ 1
        ldrb r2, [r2]                   @ 2  f = font row[char]
        lsls r2, r2, #4                 @ 1
        str  r2, [r7, #I_ACC0]          @ 1
        COLOUR                          @ 5
        PAIRS                           @ 42
.endm

@ bitmap cell (byte straight from a 1bpp line, bit 0 = leftmost): 53 clocks, 27 instructions
.macro CELL_BITS
        ldr  r1, [r7, #I1+I_PEEK1]      @ 1  &colours[i]
        ldr  r2, [r7, #I1+I_POP0]       @ 1  &bits[i]
        ldrb r2, [r2]                   @ 2  f
        lsls r2, r2, #4                 @ 1
        str  r2, [r7, #I_ACC0]          @ 1
        COLOUR                          @ 5
        PAIRS                           @ 42
.endm

@ ------------------------------------------------------------------ entry / exit
.macro ENTRY
        push {r4-r7, lr}
        mov  r4, r8
        mov  r5, r9
        mov  r6, r10
        mov  r7, r11
        push {r4-r7}
.endm
.macro EXIT
        pop  {r4-r7}
        mov  r8, r4
        mov  r9, r5
        mov  r10, r6
        mov  r11, r7
        pop  {r4-r7, pc}
.endm

@ r0 out, r1 chars/bits, r2 colours, CT in r4: sets up both interpolators and r7, r9-r12.
.macro SETUP
        mov  r12, r4
        ldr  r7, =SIO_I0
        subs r1, #1
        str  r1, [r7, #I1+I_ACC0]       @ interp1: pointers - 1 (lane = accum + 1)
        subs r2, #1
        str  r2, [r7, #I1+I_ACC1]
        movs r4, #1
        str  r4, [r7, #I1+I_BASE0]
        str  r4, [r7, #I1+I_BASE1]
        ldr  r4, =CTRL_RAW
        str  r4, [r7, #I1+I_CTRL0]
        str  r4, [r7, #I1+I_CTRL1]
        ldr  r4, =CTRL_STEP2
        str  r4, [r7, #I_CTRL0]
        ldr  r4, =CTRL_PAIR
        str  r4, [r7, #I_CTRL1]
        movs r4, #0
        str  r4, [r7, #I_BASE0]
        ldr  r4, =HOP_UP
        mov  r10, r4
        ldr  r4, =HOP_DN
        mov  r11, r4
        ldr  r4, =1280
        add  r4, r0
        mov  r9, r4                     @ end of the blue lane
.endm

@ void text_line(uint32_t *out, const uint8_t *chars, const uint8_t *colours,
@                const uint8_t *fontrow, const uint32_t *ct)
@   80 cells. fontrow: 256 bytes, this line's row of the font, bit 0 = leftmost pixel.
.section .scratch_x.text_line, "ax"
.global text_line
.type text_line, %function
.thumb_func
text_line:
        ENTRY
        mov  r8, r3
        ldr  r4, [sp, #36]              @ ct (5th argument, 9 words pushed)
        SETUP
1:      .rept TEXT_UNROLL               @ 4 cells a pass: 227 clocks
        CELL_CHAR
        .endr
        cmp  r0, r9                     @ 1
        bne  1b                         @ 2
        EXIT
.ltorg

@ void text_line_bits(uint32_t *out, const uint8_t *bits, const uint8_t *colours,
@                     const uint32_t *ct)
@   bitmap form: 80 bytes of a 1bpp line (bit 0 = leftmost), a colour byte per 8x1.
.section .scratch_x.text_line_bits, "ax"
.global text_line_bits
.type text_line_bits, %function
.thumb_func
text_line_bits:
        ENTRY
        mov  r4, r3
        SETUP
1:      .rept TEXT_UNROLL
        CELL_BITS
        .endr
        cmp  r0, r9
        bne  1b
        EXIT
.ltorg

@ ------------------------------------------------------------------ fine scroll
@ void text_line_scroll(uint32_t *out, const uint8_t *chars, const uint8_t *colours,
@                       const uint8_t *fontrow, const uint32_t *ct, unsigned s)
@ void text_line_rec_scroll(uint32_t *out, const uint32_t *rec, const uint8_t *fontrow, unsigned s)
@   81 cells (81 records), pixel offset s = 0..7: screen pixel x shows source pixel x + s.
@   Even s: exact; the cells are stored 2*s bytes to the left, cell 0 (pairs s/2..3) and cell 80
@   (pairs 0..s/2-1) go through text_edge, which stores word by word. Nothing is written outside
@   the line.
@   Odd s: the pairs are pixels (1,2) (3,4) (5,6) of a cell and (7, pixel 0 of the next cell);
@   that last pair takes the colour byte of its left cell: exact where neighbours share a colour
@   byte, else the next cell's leftmost pixel shows its left neighbour's ink/paper.
@   (Exact odd offsets would need both cells' entries for that word and a 10 bit merge per lane:
@   about +20 clocks a cell, so not done.)

@ ---- fronts: set BASE1 and ACCUM0 for a cell (direct: walkers on chars/colours; rec: records)
.macro FRONT_EVEN_D
        ldr  r1, [r7, #I1+I_PEEK1]      @ 1  &colours[i]
        ldr  r2, [r7, #I1+I_POP0]       @ 1  &chars[i]
        ldrb r2, [r2]                   @ 2
        add  r2, r8                     @ 1
        ldrb r2, [r2]                   @ 2
        lsls r2, r2, #4                 @ 1
        str  r2, [r7, #I_ACC0]          @ 1
        COLOUR                          @ 5
.endm
@ odd: the f of the next cell joins this cell's f (kept in lr): ACCUM0 = (f | fnext << 8) << 3
.macro FRONT_ODD_D
        ldr  r1, [r7, #I1+I_PEEK1]      @ 1  &colours[i]
        ldr  r2, [r7, #I1+I_POP0]       @ 1  &chars[i+1] (that walker runs one cell ahead)
        ldrb r2, [r2]                   @ 2
        add  r2, r8                     @ 1
        ldrb r2, [r2]                   @ 2  f of cell i+1
        lsls r3, r2, #8                 @ 1
        mov  r4, lr                     @ 1  f of cell i
        orrs r3, r4                     @ 1
        mov  lr, r2                     @ 1
        lsls r3, r3, #3                 @ 1
        str  r3, [r7, #I_ACC0]          @ 1
        COLOUR                          @ 5
.endm
@ last odd cell (80): no next cell
.macro TAIL_ODD_D
        ldr  r1, [r7, #I1+I_PEEK1]
        mov  r2, lr
        lsls r2, r2, #3
        str  r2, [r7, #I_ACC0]
        COLOUR
.endm
@ f of cell 0 -> lr, before SETUP (r1 = chars)
.macro F0_D
        ldrb r5, [r1]
        add  r5, r8
        ldrb r5, [r5]
        mov  lr, r5
        adds r1, #1                     @ the chars walker runs one cell ahead
.endm

.macro FRONT_EVEN_R
        ldr  r1, [r7, #I1+I_POP0]       @ 1  &rec[i]
        ldm  r1, {r1, r2}               @ 3
        str  r1, [r7, #I_BASE1]         @ 1
        add  r2, r8                     @ 1
        ldrb r2, [r2]                   @ 2
        lsls r2, r2, #4                 @ 1
        str  r2, [r7, #I_ACC0]          @ 1
.endm
.macro FRONT_ODD_R
        ldr  r1, [r7, #I1+I_POP0]       @ 1  &rec[i]
        ldr  r2, [r1, #12]              @ 2  char of cell i+1
        ldr  r1, [r1]                   @ 2  CT + 64*col of cell i
        str  r1, [r7, #I_BASE1]         @ 1
        add  r2, r8                     @ 1
        ldrb r2, [r2]                   @ 2
        lsls r3, r2, #8                 @ 1
        mov  r4, lr                     @ 1
        orrs r3, r4                     @ 1
        mov  lr, r2                     @ 1
        lsls r3, r3, #3                 @ 1
        str  r3, [r7, #I_ACC0]          @ 1
.endm
.macro TAIL_ODD_R
        ldr  r1, [r7, #I1+I_POP0]
        ldr  r1, [r1]
        str  r1, [r7, #I_BASE1]
        mov  r2, lr
        lsls r2, r2, #3
        str  r2, [r7, #I_ACC0]
.endm
.macro F0_R
        ldr  r5, [r1, #4]
        add  r5, r8
        ldrb r5, [r5]
        mov  lr, r5
.endm

@ records: interp1 lane0 walks rec (+8 a POP); same register use as SETUP.
.macro SETUP_R
        ldr  r7, =SIO_I0
        subs r1, #8
        str  r1, [r7, #I1+I_ACC0]
        movs r4, #8
        str  r4, [r7, #I1+I_BASE0]
        ldr  r4, =CTRL_RAW
        str  r4, [r7, #I1+I_CTRL0]
        ldr  r4, =CTRL_STEP2
        str  r4, [r7, #I_CTRL0]
        ldr  r4, =CTRL_PAIR
        str  r4, [r7, #I_CTRL1]
        movs r4, #0
        str  r4, [r7, #I_BASE0]
        ldr  r4, =HOP_UP
        mov  r10, r4
        ldr  r4, =HOP_DN
        mov  r11, r4
.endm

@ the scroll body; r3 = s on entry, r0 = out, r1/r2 = sources (SETUP takes CT in r4)
.macro SCROLL_BODY setup, feven, fodd, todd, f0, obne
        lsrs r3, r3, #1                 @ h = s/2, carry = odd
#if TEXT_ODD_SCROLL
        bcc  10f
        b    20f
#endif
10:     push {r0, r3}                   @ out, h
        \setup
        \feven                          @ cell 0: pairs h..3
        pop  {r0, r2}
        push {r0, r2}
        movs r3, #4
        subs r3, r3, r2
        bl   text_edge                  @ r0 = out + 16 - 4h
        pop  {r1, r2}
        lsls r2, r2, #2
        subs r4, r1, r2
        ldr  r1, =1280
        add  r4, r1
        mov  r9, r4                     @ end = out + 1280 - 4h
        push {r2}
        b    12f                        @ first pass 3 cells: cells 1..79
11:     \feven
        PAIRS
12:     \feven
        PAIRS
        \feven
        PAIRS
        \feven
        PAIRS
        cmp  r0, r9
        bne  11b
13:     \feven                          @ cell 80: pairs 0..h-1
        pop  {r3}
        movs r2, #0
        lsrs r3, r3, #2
        beq  14f
        bl   text_edge
14:     EXIT
#if TEXT_ODD_SCROLL
20:     push {r0, r3}
        \f0                             @ lr = f of cell 0
        \setup
        \fodd                           @ cell 0 (lr = f of cell 1 after)
        mov  r4, lr
        mov  r9, r4                     @ kept over the call
        pop  {r0, r2}
        push {r0, r2}
        movs r3, #4
        subs r3, r3, r2
        bl   text_edge
        mov  r4, r9
        mov  lr, r4
        pop  {r1, r2}
        lsls r2, r2, #2
        subs r4, r1, r2
        ldr  r1, =1280
        add  r4, r1
        mov  r9, r4
        push {r2}
        b    22f
21:     \fodd
        PAIRS
22:     \fodd
        PAIRS
        \fodd
        PAIRS
        \fodd
        PAIRS
        cmp  r0, r9
        .if \obne
        bne  21b
        .else
        beq  23f                        @ (bne is out of range for the direct form)
        b    21b
        .endif
23:     \todd
        pop  {r3}
        movs r2, #0
        lsrs r3, r3, #2
        beq  24f
        bl   text_edge
24:     EXIT
#endif
.endm

.section .scratch_x.text_line_scroll, "ax"
.global text_line_scroll
.type text_line_scroll, %function
.thumb_func
text_line_scroll:
        ENTRY
        mov  r8, r3
        ldr  r4, [sp, #36]              @ ct
        ldr  r3, [sp, #40]              @ s
        SCROLL_BODY SETUP, FRONT_EVEN_D, FRONT_ODD_D, TAIL_ODD_D, F0_D, 0
.ltorg

.section .scratch_x.text_line_rec_scroll, "ax"
.global text_line_rec_scroll
.type text_line_rec_scroll, %function
.thumb_func
text_line_rec_scroll:
        ENTRY
        mov  r8, r2
        SCROLL_BODY SETUP_R, FRONT_EVEN_R, FRONT_ODD_R, TAIL_ODD_R, F0_R, 1
.ltorg

.section .scratch_x.text_edge, "ax"
@ edge cell: interp0 set for a cell; skip r2 pairs, store r3 (>= 1) pairs word by word at r0
@ (+1280, +2560 for green, red); r0 advances. Uses r1-r6.
.thumb_func
text_edge:
        movs r5, #5
        lsls r5, r5, #8                 @ 1280
        lsls r6, r5, #1                 @ 2560
        cmp  r2, #0
        beq  2f
1:      ldr  r4, [r7, #I_POP1]          @ skip a pair
        subs r2, #1
        bne  1b
2:      ldr  r4, [r7, #I_POP1]
        ldm  r4, {r1, r2, r4}
        str  r1, [r0]
        str  r2, [r0, r5]
        str  r4, [r0, r6]
        adds r0, #4
        subs r3, #1
        bne  2b
        bx   lr

@ ------------------------------------------------------------------ row records (main mode)
@ The colour byte of a cell is the same on the 8 lines of its row: text_row_prep() makes, once
@ a row, a record per cell { CT + 64*col, char } (8 bytes; 640/648 bytes a row, main RAM), and
@ text_line_rec() reads it on each of the 8 lines: 10 clocks of front end instead of 14.
@ interp1 lane0 walks the records (ADD_RAW, base 8).

@ record cell: 52 clocks, 25 instructions
.macro CELL_REC
        ldr  r1, [r7, #I1+I_POP0]       @ 1  &rec[i]
        ldm  r1, {r1, r2}               @ 3  CT + 64*col, char
        str  r1, [r7, #I_BASE1]         @ 1
        add  r2, r8                     @ 1
        ldrb r2, [r2]                   @ 2  f
        lsls r2, r2, #4                 @ 1
        str  r2, [r7, #I_ACC0]          @ 1
        PAIRS                           @ 42
.endm

@ void text_line_rec(uint32_t *out, const uint32_t *rec, const uint8_t *fontrow)   (80 cells)
.section .scratch_x.text_line_rec, "ax"
.global text_line_rec
.type text_line_rec, %function
.thumb_func
text_line_rec:
        ENTRY
        mov  r8, r2
        ldr  r7, =SIO_I0
        subs r1, #8
        str  r1, [r7, #I1+I_ACC0]       @ interp1 lane0: record pointer, += 8 a POP
        movs r4, #8
        str  r4, [r7, #I1+I_BASE0]
        ldr  r4, =CTRL_RAW
        str  r4, [r7, #I1+I_CTRL0]
        ldr  r4, =CTRL_STEP2
        str  r4, [r7, #I_CTRL0]
        ldr  r4, =CTRL_PAIR
        str  r4, [r7, #I_CTRL1]
        movs r4, #0
        str  r4, [r7, #I_BASE0]
        ldr  r4, =HOP_UP
        mov  r10, r4
        ldr  r4, =HOP_DN
        mov  r11, r4
        ldr  r4, =1280
        add  r4, r0
        mov  r9, r4
1:      .rept TEXT_UNROLL
        CELL_REC
        .endr
        cmp  r0, r9
        bne  1b
        EXIT
.ltorg

@ void text_row_prep(uint32_t *rec, const uint8_t *chars, const uint8_t *colours,
@                    const uint32_t *ct, unsigned n)   n cells: 80, or 81 for text_line_rec_scroll
@   (an odd n is rounded up: 82 records, reading chars[81] and colours[81], whose values do not matter)
@ 9 clocks a cell + 3 a pair.
.section .scratch_x.text_row_prep, "ax"
.global text_row_prep
.type text_row_prep, %function
.thumb_func
text_row_prep:
        push {r4-r7, lr}
        ldr  r4, [sp, #20]              @ n
        adds r4, r1, r4                 @ end of chars
        mov  r12, r4
1:      ldrb r4, [r2]                   @ 2  colour byte
        ldrb r5, [r1]                   @ 2  char
        ldrb r6, [r2, #1]               @ 2
        ldrb r7, [r1, #1]               @ 2
        lsls r4, r4, #6                 @ 1
        add  r4, r3                     @ 1
        lsls r6, r6, #6                 @ 1
        add  r6, r3                     @ 1
        stm  r0!, {r4-r7}               @ 5  two records
        adds r1, #2                     @ 1
        adds r2, #2                     @ 1
        cmp  r1, r12                    @ 1
        bcc  1b                         @ 2  (odd n: one more record, from one byte past)
        pop  {r4-r7, pc}
