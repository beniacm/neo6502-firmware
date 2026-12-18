@ tiles/kernel.S -- base-layer line kernels for 640x480 DVI lines (Neo6502 hires-lab)
@ Original code (no PicoDVI code in here). Cortex-M0+ (RP2040 core 1), Thumb-1.
@ Clocks as the bench counts them: ALU 1, load/store 2 (SIO 1), ldm/stm 1+N, branch taken 2.
@
@ Every kernel turns a stream of bytes into 3 lanes x 320 words through ONE table of 256 entries
@ x 16 bytes: entry b = { blue word, green word, red word, unused }, a word being two ready pixel
@ symbols (left in bits 0-9, right in 10-19). For 4bpp the byte is a pixel pair (low nibble = left
@ pixel: pair table), for 8bpp-doubled it is one colour shown twice (colour table). 4 KB, word
@ aligned (4), main RAM (too big for the scratch budget; see NOTES.md).
@
@ The core, RENDER: 45 clocks for 4 bytes = 12 words out.
@   interp0: lane0 = accum0 >> 8 (written back: each POP shifts the word on by a byte),
@            lane1 = T + ((accum0 >> 4) & 0xff0), cross input
@   so three POP_LANE1 reads after writing a word to ACCUM0 give the entries of bytes 1, 2, 3.
@   Byte 0 needs a left shift (interp lanes only shift right): the ALU does it (3 clocks).
@   Two entries are loaded by two ldm (B,G,R -> r1-r3 and r4-r6) and stored by three 2-word stm;
@   the lanes are reached by adding r10 (+1272) / r11 (-1288) to the one out pointer, the second
@   pair going R,G,B so that the zigzag ends where the next group starts (type A pair: B,G,R
@   from blue lane to red lane + 8; type B pair: R,G,B from red lane back to blue lane + 8).
@
@ Registers in every loop: r0 out, r7 = SIO+0x80 (interp0; interp1 at +0x40), r12 = table,
@ r10 = 1272, r11 = -1288, r1-r6 scratch. Spare SIO registers serve as 1-clock scratch words.
@ All kernels leave the interpolators configured their way: a later kernel must set its own.

        .syntax unified
        .cpu cortex-m0plus
        .thumb

        .equ I_ACC0, 0x00
        .equ I_ACC1, 0x04
        .equ I_BASE0, 0x08
        .equ I_BASE1, 0x0c
        .equ I_BASE2, 0x10
        .equ I_POP0, 0x14
        .equ I_POP1, 0x18
        .equ I_PEEKF, 0x28
        .equ I_CTRL0, 0x2c
        .equ I_CTRL1, 0x30
        .equ I1, 0x40                   @ interp1 = interp0 + 0x40

        .equ CTRL_SHIFT8, (8 | (0<<5) | (31<<10))                @ accum0 >> 8, all bits
        .equ CTRL_PIX,    (4 | (4<<5) | (11<<10) | (1<<16))      @ (accum0>>4)&0xff0, cross input
        .equ CTRL_CODE32, (3 | (5<<5) | (12<<10) | (1<<16))      @ (accum0>>3)&0x1fe0 = code*32
        .equ CTRL_CODE64, (2 | (6<<5) | (13<<10) | (1<<16))      @ (accum0>>2)&0x3fc0 = code*64
        .equ CTRL_RAW,    (1<<18)                                @ accum0 + base0 (pointer)
        .equ CTRL_WHOLE,  (0 | (0<<5) | (31<<10))                @ accum, shift added at run time

#ifndef LUT_UNROLL4
#define LUT_UNROLL4 0                   /* 1: line_lut320 loops 4 words a pass (-60 clocks, +192 bytes) */
#endif

        .equ HOP_UP, 1280-8
        .equ HOP_DN, -1280-8

@ ---------------------------------------------------------------- building blocks
@ RENDER w: w = low register with 4 bytes. Clobbers r1-r6. 45 clocks, 21 instructions (42 bytes).
.macro RENDER w
        str  \w, [r7, #I_ACC0]          @ 1  interp0 accum0 = w
        lsls r3, \w, #24                @ 1  byte 0 ...
        lsrs r3, r3, #20                @ 1  ... * 16
        add  r3, r12                    @ 1  entry of byte 0
        ldr  r6, [r7, #I_POP1]          @ 1  entry of byte 1 (accum0 >>= 8)
        PAIR_A
        ldr  r3, [r7, #I_POP1]          @ 1  byte 2
        ldr  r6, [r7, #I_POP1]          @ 1  byte 3
        PAIR_B
.endm
@ entries at r3 (left) and r6 (right): B,G,R from blue lane; 19 clocks
.macro PAIR_A
        ldm  r3, {r1, r2, r3}           @ 4  B G R of the left byte
        ldm  r6, {r4, r5, r6}           @ 4  B G R of the right byte
        stm  r0!, {r1, r4}              @ 3  blue
        add  r0, r10                    @ 1
        stm  r0!, {r2, r5}              @ 3  green
        add  r0, r10                    @ 1
        stm  r0!, {r3, r6}              @ 3  red: r0 = red lane + 8
.endm
@ R,G,B from red lane back to blue lane + 8; 19 clocks
.macro PAIR_B
        ldm  r3, {r1, r2, r3}           @ 4
        ldm  r6, {r4, r5, r6}           @ 4
        stm  r0!, {r3, r6}              @ 3  red
        add  r0, r11                    @ 1
        stm  r0!, {r2, r5}              @ 3  green
        add  r0, r11                    @ 1
        stm  r0!, {r1, r4}              @ 3  blue
.endm
@ one pair from two bytes at [p], [p+1] (any address), type A. 27 clocks
.macro PAIR_BYTES p
        ldrb r3, [\p]                   @ 2
        ldrb r6, [\p, #1]               @ 2
        lsls r3, r3, #4                 @ 1
        lsls r6, r6, #4                 @ 1
        add  r3, r12                    @ 1
        add  r6, r12                    @ 1
        PAIR_A                          @ 19
.endm

@ odd offsets: pairs (1,2) and (3, next 0) of the word in interp0. 48 clocks, 25 instructions
@ even offsets: next word, all 4 bytes. 48 clocks, 23 instructions
.macro EVEN_BODY
        ldr  r1, [r7, #I1+I_POP0]       @ 1  word pointer
        ldr  r1, [r1]                   @ 2
        RENDER r1                       @ 45
.endm
.macro ODD_BODY
        ldr  r3, [r7, #I_POP1]          @ 1  byte 1
        ldr  r6, [r7, #I_POP1]          @ 1  byte 2
        PAIR_A                          @ 19
        ldr  r3, [r7, #I_POP1]          @ 1  byte 3
        ldr  r1, [r7, #I1+I_POP0]       @ 1  next word
        ldr  r1, [r1]                   @ 2
        str  r1, [r7, #I_ACC0]          @ 1
        lsls r6, r1, #24                @ 1  its byte 0
        lsrs r6, r6, #20                @ 1
        add  r6, r12                    @ 1
        PAIR_B                          @ 19
.endm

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

@ interp0 for RENDER, table pointer in t (not r4). Sets r7, r10, r11, r12. 19 clocks
.macro SETUP_I0 t
        ldr  r7, =0xd0000080
        ldr  r4, =CTRL_SHIFT8
        str  r4, [r7, #I_CTRL0]
        ldr  r4, =CTRL_PIX
        str  r4, [r7, #I_CTRL1]
        movs r4, #0
        str  r4, [r7, #I_BASE0]
        str  \t, [r7, #I_BASE1]
        mov  r12, \t
        ldr  r4, =HOP_UP
        mov  r10, r4
        ldr  r4, =HOP_DN
        mov  r11, r4
.endm

@ interp1 as tile-address generator: accum0 = 4 tile numbers, POP_LANE1 = tilerow + code*size
.macro SETUP_I1_CODES ctrl, tilerow
        ldr  r4, =CTRL_SHIFT8
        str  r4, [r7, #I1+I_CTRL0]
        ldr  r4, =\ctrl
        str  r4, [r7, #I1+I_CTRL1]
        movs r4, #0
        str  r4, [r7, #I1+I_BASE0]
        str  \tilerow, [r7, #I1+I_BASE1]
.endm

        .section .scratch_y.line_lut320, "ax"

@ ================================================================ c) linear line, any byte offset
@ void line_lut320(uint32_t *out, const uint8_t *src, const uint32_t *tab)
@   320 bytes at src (ANY alignment: the start address is the fine scroll) -> 640 pixels.
@   tab = pair table (4bpp, 640 pixels) or colour table (8bpp, 320 pixels doubled).
@   Reads the aligned words that hold the 320 bytes (up to 3 bytes either side, never written).
@   Uses both interpolators (interp1 lane0 as a word pointer).
@   Offset 0 / 1: one loop, 80 x 48 clocks. Offset 2 / 3: the first and the last pair come from
@   PAIR_BYTES and the loop runs 79 times.
        .global line_lut320
        .thumb_func
line_lut320:
        ENTRY
        SETUP_I0 r2
        movs r4, #3
        ands r4, r1                     @ k = src & 3
        mov  r9, r4
        mov  r8, r1                     @ src
        lsrs r1, r1, #2
        lsls r1, r1, #2                 @ W0 address
        ldr  r5, =CTRL_RAW
        str  r5, [r7, #I1+I_CTRL0]      @ interp1 lane0: pointer += 4 on each POP_LANE0
        movs r5, #4
        str  r5, [r7, #I1+I_BASE0]
        ldr  r5, =1280
        add  r5, r0
        mov  lr, r5                     @ end of the blue lane
        cmp  r4, #2
        blo  5f
        b    20f
5:      cmp  r4, #1
        bne  6f
        b    10f
6:      @ ---- k = 0
        subs r1, #4
        str  r1, [r7, #I1+I_ACC0]       @ first POP gives W0
1:      EVEN_BODY                       @ 48
2:      EVEN_BODY                       @ 48
        .if LUT_UNROLL4
        EVEN_BODY
        EVEN_BODY
        .endif
        cmp  r0, lr                     @ 1
        .if LUT_UNROLL4
        bne  3f                         @ 2
        b    90f
3:      b    1b                         @ 2
        .else
        bne  1b                         @ 2
        b    90f
        .endif
        @ ---- k = 1
10:     str  r1, [r7, #I1+I_ACC0]       @ next POP gives W1
        ldr  r1, [r1]
        str  r1, [r7, #I_ACC0]          @ interp0 = W0: first POP_LANE1 is byte 1
11:     ODD_BODY                        @ 48
12:     ODD_BODY                        @ 48
        .if LUT_UNROLL4
        ODD_BODY
        ODD_BODY
        .endif
        cmp  r0, lr
        .if LUT_UNROLL4
        bne  13f
        b    90f
13:     b    11b
        .else
        bne  11b
        b    90f
        .endif
        @ ---- k = 2, 3: first pair by bytes, then 79 bodies from W1
20:     mov  r1, r8
        PAIR_BYTES r1                   @ 27 bytes 0, 1 of the line
        b    21f
        .ltorg
21:     ldr  r1, =-2560
        add  r0, r1                     @ red + 8 -> blue + 8
        ldr  r1, =1264
        add  r1, r0
        mov  lr, r1                     @ the loop stops 8 bytes short
        mov  r1, r8
        lsrs r1, r1, #2
        lsls r1, r1, #2
        mov  r4, r9
        cmp  r4, #3
        beq  30f
        str  r1, [r7, #I1+I_ACC0]       @ k = 2: next POP gives W1
        b    2b                         @ 79 = 1 + 2*39 (3 + 4*19) bodies
30:     adds r1, #4                     @ k = 3: interp0 = W1, interp1 -> W2
        str  r1, [r7, #I1+I_ACC0]
        ldr  r1, [r1]
        str  r1, [r7, #I_ACC0]
        b    12b
90:     mov  r4, r9
        cmp  r4, #2
        blo  91f
        mov  r1, r8
        adds r1, #255
        adds r1, #63                    @ src + 318
        PAIR_BYTES r1                   @ last pair
91:     EXIT

        .ltorg

@ ================================================================ a) 4bpp, 80 cells of 8 pixels
@ void tiles_ncm8(uint32_t *out, const uint8_t *map, const uint8_t *tilerow, const uint32_t *tab)
@   map: 80 tile numbers (bytes), word aligned. tiles: 32 bytes each (8 rows x 4 bytes, low nibble =
@   left pixel), tilerow = tiles + row*4, word aligned. tab: pair table. Uses both interpolators.
        .section .scratch_x.tiles_ncm8, "ax"
        .global tiles_ncm8
        .thumb_func
tiles_ncm8:
        ENTRY
        SETUP_I0 r3
        SETUP_I1_CODES CTRL_CODE32, r2
        mov  r8, r1
        mov  r9, r2
        adds r1, #80
        mov  lr, r1
1:      @ 4 cells a pass: 10 + 3*3 + 4*45 + 3 = 202 clocks
        mov  r1, r8                     @ 1
        ldm  r1!, {r2}                  @ 2  four tile numbers
        mov  r8, r1                     @ 1
        str  r2, [r7, #I1+I_ACC0]       @ 1  interp1: tile rows of codes 1..3
        lsls r1, r2, #24                @ 1  code 0 by the ALU
        lsrs r1, r1, #19                @ 1  * 32
        add  r1, r9                     @ 1
        ldr  r1, [r1]                   @ 2  8 pixels
        RENDER r1                       @ 45
        .rept 3
        ldr  r1, [r7, #I1+I_POP1]       @ 1
        ldr  r1, [r1]                   @ 2
        RENDER r1                       @ 45
        .endr
        cmp  r8, lr                     @ 1
        beq  2f                         @ 1
        b    1b                         @ 2
2:      EXIT
        .ltorg

@ ================================================================ a') NCM 40 cells of 16 pixels, b) FCM
@ void tiles_ncm16(uint32_t *out, const uint8_t *map, const uint8_t *tilerow, const uint32_t *tab)
@ void tiles_fcm  (same)
@   40 cells of 8 bytes: NCM = 16 pixels at 4bpp (pair table), FCM = 8 pixels at 8bpp shown
@   doubled (colour table): the same code. map: 40 tile numbers (bytes), word aligned; tiles 64
@   bytes (8 rows x 8 bytes), tilerow = tiles + row*8, word aligned. Uses both interpolators.
.macro CELL16
        ldm  r1, {r1, r2}               @ 3  16 pixels / 8 colours
        str  r2, [r7, #I_BASE2]         @ 1  park the second word in a spare SIO register
        RENDER r1                       @ 45
        ldr  r1, [r7, #I_BASE2]         @ 1
        RENDER r1                       @ 45
.endm
        .section .scratch_x.tiles_ncm16, "ax"
        .global tiles_ncm16
        .global tiles_fcm
        .thumb_func
tiles_ncm16:
        .thumb_func
tiles_fcm:
        ENTRY
        SETUP_I0 r3
        SETUP_I1_CODES CTRL_CODE64, r2
        mov  r8, r1
        mov  r9, r2
        adds r1, #40
        mov  lr, r1
1:      @ 4 cells a pass: 8 + 3*1 + 4*95 + 4 = 395 clocks
        mov  r1, r8                     @ 1
        ldm  r1!, {r2}                  @ 2
        mov  r8, r1                     @ 1
        str  r2, [r7, #I1+I_ACC0]       @ 1
        lsls r1, r2, #24                @ 1
        lsrs r1, r1, #18                @ 1  code 0 * 64
        add  r1, r9                     @ 1
        CELL16                          @ 95
        .rept 3
        ldr  r1, [r7, #I1+I_POP1]       @ 1
        CELL16                          @ 95
        .endr
        cmp  r8, lr                     @ 1
        beq  2f                         @ 1
        b    1b                         @ 2
2:      EXIT
        .ltorg

@ ================================================================ c') line of entry pointers
@ void line_ptr320(uint32_t *out, const uint32_t *ptr)
@   320 words, each the address of a table entry (tab + 16*index): no index arithmetic at all.
@   For a line buffer composer that can write words. No interpolator used.
        .section .scratch_x.line_ptr320, "ax"
        .global line_ptr320
        .thumb_func
line_ptr320:
        ENTRY
        mov  r7, r1
        ldr  r4, =HOP_UP
        mov  r10, r4
        ldr  r4, =HOP_DN
        mov  r11, r4
        ldr  r4, =1280
        add  r4, r0
        mov  lr, r4
1:      @ 8 words a pass: 4 * (3 + 19) + 3 = 91 clocks
        .rept 2
        ldm  r7!, {r3, r6}              @ 3
        PAIR_A                          @ 19
        ldm  r7!, {r3, r6}              @ 3
        PAIR_B                          @ 19
        .endr
        cmp  r0, lr                     @ 1
        bne  1b                         @ 2
        EXIT
        .ltorg
