@ lay_kernel.S -- (from hires-lab/linebuf) software Raster Rewrite Buffer for mode 9 / form A (320 pixels, 8 bit colour
@ index, each line sent twice). Original code (nothing from PicoDVI). Thumb-1, Cortex-M0+ (RP2040).
@ Clocks in the comments are the bench's: ALU 1, load/store 2, ldm/stm 1+N, branch taken 2 / not 1.
@
@ The planes of a line are drawn back to front into a line buffer of colour indices (pixel x at
@ byte x), then ../tiles line_lut320 encodes 320 bytes of it from ANY byte: the first plane is
@ drawn word aligned and read shifted, so its fine scroll costs nothing.
@
@ A line is a list of entries run by lb_run, threaded: every entry starts with its handler's
@ address (|1); the handler takes its arguments, draws, and jumps to the next entry (5 clocks).
@     void lb_run(const uint32_t *list);     the list ends with { lb_end }
@ Formats follow ../design/DESIGN.md sections 3-4 (map cell: bits 9..0 tile, 13..10 palette bank;
@ tiles linear, 4bpp high nibble = left pixel; objects = rows of 8x8 glyph cells).
@
@ Tile layer entries  { h, dst, map, rowbase, n, opq, base }  (lb_[to|tt][16|8][_4]):
@   dst      where the first tile's pixel 0 goes: any byte (opaque layers: word aligned)
@   map      the first of n cells (uint16_t); the builder splits a run where the map wraps
@   rowbase  tile set + this line's row in the tile * bytes a tile row; tile t at rowbase + t*size
@   n        tiles (>= 1)
@   opq      transparent: tiles >= opq paint every pixel (1024 = none); tile 0 is empty
@   base     4bpp: BASE (colour = BASE + 16 bank + nibble; BASE % 16 == 0); 8bpp: must be 0
@ Object entries  { h, dst, cells, rowbase, n, colour }  (lb_oc8, lb_oc4, lb_oc1 and ..f = flip X):
@   dst      pixel 0 of the first cell drawn, any byte (cells may lie in the margins)
@   cells    the glyph numbers of this object row (bytes); flip X: still the first one
@   rowbase  glyph set + line in the glyph * bytes a glyph line (8 / 4 / 1)
@   n        cells drawn (>= 1)
@   colour   4bpp: COLOUR (+ nibble); 1bpp: ink; 8bpp: unused
@ Pre-shifted objects {h, dst, src} (lb_po8/16/32): (w/4+1) pairs {data, keep} for dst & 3.
@ Fill {h, dst, nwords, colour * 0x01010101} (lb_fill): dst word aligned, nwords % 4 == 0.
@ Every entry writes exactly its own pixels; give the buffer >= 36 bytes of margin both sides.

        .syntax unified
        .cpu cortex-m0plus
        .thumb

@ next entry: 5 clocks
.macro NEXT
        mov  r0, r12            @ 1
        ldm  r0!, {r1}          @ 2
        bx   r1                 @ 2
.endm

@ ---------------------------------------------------------------------------- building blocks
@ MIXB j, o0..o3: source word j (4 pixels at [r1 + 4j]) to [r0 + o0..o3], index 0 transparent.
@ Empty word 5 clocks; then 5 a painted pixel, 4 a transparent one; a full word 22. Uses r3, r4.
.macro MIXB j, o0, o1, o2, o3
        ldr  r3, [r1, #4*\j]    @ 2
        cmp  r3, #0             @ 1
        beq  9f                 @ 2 / 1
        lsls r4, r3, #24        @ 1  pixel 0
        beq  1f                 @ 2 / 1
        strb r3, [r0, #\o0]     @ 2
1:      lsrs r3, r3, #8         @ 1  pixel 1
        lsls r4, r3, #24        @ 1
        beq  2f
        strb r3, [r0, #\o1]
2:      lsrs r3, r3, #8         @ 1  pixel 2
        lsls r4, r3, #24        @ 1
        beq  3f
        strb r3, [r0, #\o2]
3:      lsrs r3, r3, #8         @ 1  pixel 3 (Z from the shift)
        beq  9f
        strb r3, [r0, #\o3]
9:
.endm

@ MIXN j, o0..o7: source word j (8 pixels, 4 bit) at [r1 + 4j] to [r0 + o], colour + nibble
@ (r2 = colour), nibble 0 transparent. o lists the destination of the nibbles from bit 0 up.
@ Empty word 5; then 7 a painted pixel, 4 a transparent one. Uses r3, r4.
.macro NIB o
        lsls r4, r3, #28        @ 1
        beq  1f                 @ 2 / 1
        lsrs r4, r4, #28        @ 1
        adds r4, r2             @ 1
        strb r4, [r0, #\o]      @ 2
1:      lsrs r3, r3, #4         @ 1
.endm
.macro MIXN j, o0, o1, o2, o3, o4, o5, o6, o7
        ldr  r3, [r1, #4*\j]    @ 2
        cmp  r3, #0             @ 1
        beq  9f                 @ 2 / 1
        NIB  \o0
        NIB  \o1
        NIB  \o2
        NIB  \o3
        NIB  \o4
        NIB  \o5
        NIB  \o6
        beq  9f                 @ the last nibble (Z from the shift)
        adds r3, r2
        strb r3, [r0, #\o7]
9:
.endm

@ FULLK nw: a solid row of nw words at [r1] to r0, r0 & 3 = k != 0: word aligned stores, the
@ first and last word keep their bytes outside. 4 words 50 clocks, 2 words 34. Uses r2-r7.
.macro FULLW j, snew, sprev
        ldr  \snew, [r1, #4*\j] @ 2
        lsrs \sprev, r7         @ 1  previous word's right part
        mov  r5, \snew          @ 1
        lsls r5, r6             @ 1
        orrs \sprev, r5         @ 1
        str  \sprev, [r2, #4*\j] @ 2
.endm
.macro FULLK nw
        lsls r6, r0, #30        @ 1
        lsrs r6, r6, #27        @ 1  8k
        movs r7, #32            @ 1
        subs r7, r6             @ 1  32-8k
        lsrs r2, r0, #2         @ 1
        lsls r2, r2, #2         @ 1  the word holding the first pixel
        ldr  r3, [r2]           @ 2
        lsls r3, r7             @ 1
        lsrs r3, r7             @ 1  its k bytes before the row
        ldr  r4, [r1]           @ 2
        mov  r5, r4             @ 1
        lsls r5, r6             @ 1
        orrs r3, r5             @ 1
        str  r3, [r2]           @ 2
        FULLW 1, r3, r4         @ 8
        .if \nw == 4
        FULLW 2, r4, r3         @ 8
        FULLW 3, r3, r4         @ 8
        .endif
        lsrs r3, r7             @ 1  last word: k bytes of the row ...
        ldr  r4, [r2, #4*\nw]   @ 2
        lsrs r4, r6             @ 1
        lsls r4, r6             @ 1  ... and 4-k bytes after it
        orrs r4, r3             @ 1
        str  r4, [r2, #4*\nw]   @ 2
.endm

@ SPREAD x: 4 nibbles in bits 0-15 of x (high nibble = left) -> 4 bytes, left pixel in byte 0,
@ ORed with r5 (colour in every byte). r6 = 0x00ff00ff, r7 = 0x0f0f0f0f, r4 temp. 8 clocks
.macro SPREAD x
        lsls r4, \x, #8         @ 1
        orrs \x, r4             @ 1
        ands \x, r6             @ 1
        lsls r4, \x, #4         @ 1
        orrs \x, r4             @ 1
        ands \x, r7             @ 1  low nibble of each byte first ...
        rev16 \x, \x            @ 1  ... so swap the bytes of each half (high nibble = left)
        orrs \x, r5             @ 1
.endm

@ ---------------------------------------------------------------------------- the line
        .section .scratch_y.linebuf, "ax"

        .global lb_run
        .thumb_func
lb_run:
        push {r4-r7, lr}        @ 6
        mov  r4, r8
        mov  r5, r9
        mov  r6, r10
        mov  r7, r11
        push {r4-r7}            @ 9
        ldr  r1, =lbStack       @ 2  where a hard fault may return to (see below)
        mov  r2, sp             @ 1
        str  r2, [r1]           @ 2
        ldm  r0!, {r1}          @ 2
        bx   r1                 @ 2

        .global lb_end
        .thumb_func
lb_end:
        ldr  r0, =lbStack       @ 2
        movs r1, #0             @ 1
        str  r1, [r0]           @ 2
        pop  {r4-r7}            @ 5
        mov  r8, r4
        mov  r9, r5
        mov  r10, r6
        mov  r11, r7
        pop  {r4-r7, pc}        @ 9
        .ltorg

@ BACK: {h, dst (word aligned), nwords (multiple of 4), colour word}. 5 + 5 per 16 bytes + 13
        .global lb_fill
        .thumb_func
lb_fill:
        ldm  r0!, {r1, r2, r3}  @ 4
        mov  r12, r0
        lsls r2, r2, #2
        adds r2, r1             @ end
        mov  r4, r3
        mov  r5, r3
        mov  r6, r3
1:      stm  r1!, {r3-r6}       @ 5
        cmp  r1, r2             @ 1
        bne  1b                 @ 2
        NEXT

@ ---------------------------------------------------------------------------- tile layers
@ r1 dst, r2 map, r3 rowbase, r4 n, r5 opq, r6 base -> r0 dst, r8 = map - (dst >> lw-1),
@ r9 base, r10 rowbase, r11 end, lr opq, r12 list. 19 clocks.
.macro TL_ENTRY lw
        ldm  r0!, {r1-r6}       @ 7
        mov  r12, r0            @ 1
        mov  r10, r3            @ 1
        mov  lr, r5             @ 1
        mov  r9, r6             @ 1
        lsls r4, r4, #\lw       @ 1
        adds r4, r1             @ 1
        mov  r11, r4            @ 1  end
        lsrs r3, r1, #(\lw-1)   @ 1
        subs r2, r3             @ 1
        mov  r8, r2             @ 1  cell of the tile at r0: r8 + (r0 >> lw-1)
        mov  r0, r1             @ 1
.endm
@ CELL lw: r5 = the cell of the tile at r0, r1 = cell << 22 (Z: tile 0). 5 clocks
.macro CELL lw
        lsrs r5, r0, #(\lw-1)   @ 1
        add  r5, r8             @ 1
        ldrh r5, [r5]           @ 2
        lsls r1, r5, #22        @ 1
.endm

@ transparent 8bpp layer; lw = log2 tile width, ls = log2 tile size in bytes.
@ Per tile: tile 0: 11; mixed: 15 + MIXBs; solid: 21 (k = 0) or 13 + FULLK.
.macro TT8 lw, ls, flags=0
10:     CELL \lw                @ 5
        beq  12f                @ 1 / 2  tile 0
        lsrs r1, r1, #22        @ 1
        .if \flags
        mov  r2, lr             @ 1  flags[row][tile]: 0 empty, 1 mixed, 2 solid
        ldrb r2, [r2, r1]       @ 2
        cmp  r2, #1             @ 1
        bhi  30f                @ 1 / 2  solid
        bne  12f                @ 1 / 2  empty
        .else
        cmp  r1, lr             @ 1
        bhs  30f                @ 1 / 2  solid
        .endif
        lsls r1, r1, #\ls       @ 1
        add  r1, r10            @ 1  tile row
        .if \lw == 4
        MIXB 0, 0, 1, 2, 3
        MIXB 1, 4, 5, 6, 7
        MIXB 2, 8, 9, 10, 11
        MIXB 3, 12, 13, 14, 15
        .else
        MIXB 0, 0, 1, 2, 3
        MIXB 1, 4, 5, 6, 7
        .endif
12:     adds r0, #(1 << \lw)    @ 1
13:     cmp  r0, r11            @ 1
        bne  10b                @ 2
        NEXT
30:     lsls r1, r1, #\ls       @ 1
        add  r1, r10            @ 1
        lsls r2, r0, #30        @ 1
        bne  31f                @ 1 / 2
        .if \lw == 4
        ldm  r1!, {r2-r5}       @ 5
        stm  r0!, {r2-r5}       @ 5
        .else
        ldm  r1!, {r2-r3}
        stm  r0!, {r2-r3}
        .endif
        b    13b                @ 2
31:     FULLK (1 << (\lw-2))
        b    12b
.endm

        .global lb_tt16
        .thumb_func
lb_tt16:
        TL_ENTRY 4
        TT8  4, 8

        .global lb_tt8
        .thumb_func
lb_tt8:
        TL_ENTRY 3
        TT8  3, 6

@ opaque 8bpp layer, dst word aligned. 18 a 16 pixel tile, 16 an 8 pixel one.
.macro TO8 lw, ls
        mov  r7, r8
        lsrs r3, r0, #(\lw-1)
        add  r7, r3             @ the first cell
1:      ldrh r1, [r7]           @ 2
        adds r7, #2             @ 1
        lsls r1, r1, #22        @ 1
        lsrs r1, r1, #(22-\ls)  @ 1
        add  r1, r10            @ 1
        .if \lw == 4
        ldm  r1!, {r2-r5}       @ 5
        stm  r0!, {r2-r5}       @ 5
        .else
        ldm  r1!, {r2-r3}
        stm  r0!, {r2-r3}
        .endif
        cmp  r0, r11            @ 1
        bne  1b                 @ 2
        NEXT
.endm
        .global lb_to16
        .thumb_func
lb_to16:
        TL_ENTRY 4
        TO8  4, 8
        .global lb_to8
        .thumb_func
lb_to8:
        TL_ENTRY 3
        TO8  3, 6

@ ---------------------------------------------------------------------------- objects
@ object entry: r1 dst, r2 cells, r3 rowbase, r4 n, r5 colour -> r0 dst, r6 cell pointer,
@ r10 rowbase, r11 end of the cells, r2 colour. 12 clocks (flip: 13).
.macro OB_ENTRY flip
        ldm  r0!, {r1-r5}       @ 6
        mov  r12, r0            @ 1
        mov  r0, r1             @ 1
        mov  r10, r3            @ 1
        .if \flip
        adds r6, r2, r4         @ 1
        subs r6, #1             @ 1  the last cell first
        subs r2, #1
        mov  r11, r2            @ 1  stop before the first
        .else
        adds r4, r2             @ 1
        mov  r11, r4            @ 1
        mov  r6, r2             @ 1
        .endif
        mov  r2, r5             @ 1
.endm
@ GLYPH ls, flip: r1 = glyph row of the next cell. 6 clocks
.macro GLYPH ls, flip
        ldrb r1, [r6]           @ 2
        .if \flip
        subs r6, #1             @ 1
        .else
        adds r6, #1
        .endif
        lsls r1, r1, #\ls       @ 1
        add  r1, r10            @ 1
.endm
.macro OBTAIL
        adds r0, #8             @ 1
        cmp  r6, r11            @ 1
        bne  50b                @ 2
        NEXT
.endm

@ 8bpp glyphs (64 bytes). A cell: 10 + 2 MIXB.
        .global lb_oc8
        .thumb_func
lb_oc8:
        OB_ENTRY 0
50:      GLYPH 6, 0
        MIXB 0, 0, 1, 2, 3
        MIXB 1, 4, 5, 6, 7
        OBTAIL
        .global lb_oc8f
        .thumb_func
lb_oc8f:
        OB_ENTRY 1
50:      GLYPH 6, 1
        MIXB 0, 7, 6, 5, 4
        MIXB 1, 3, 2, 1, 0
        OBTAIL

@ 1bpp glyphs (8 bytes, bit 7 = left), ink. A cell: 13 + 8 * (3 clear / 4 set), empty row 13.
.macro BIT o
        lsls r3, r3, #1         @ 1  C = this pixel
        bcc  1f                 @ 2 / 1
        strb r2, [r0, #\o]      @ 2
1:
.endm
.macro OC1 flip
50:     GLYPH 3, \flip
        ldrb r3, [r1]           @ 2
        lsls r3, r3, #24        @ 1  bit 7 to bit 31
        beq  2f                 @ 1 / 2
        .if \flip
        .irp o, 7, 6, 5, 4, 3, 2, 1, 0
        BIT  \o
        .endr
        .else
        .irp o, 0, 1, 2, 3, 4, 5, 6, 7
        BIT  \o
        .endr
        .endif
2:      OBTAIL
.endm
        .global lb_oc1
        .thumb_func
lb_oc1:
        OB_ENTRY 0
        OC1  0
        .global lb_oc1f
        .thumb_func
lb_oc1f:
        OB_ENTRY 1
        OC1  1

@ ---------------------------------------------------------------------------- 4bpp tile layers
@ (colour = base + 16 bank + nibble; base % 16 == 0 because solid rows OR the colour in)
        .section .time_critical.linebuf4, "ax"

@ 4bpp glyphs (32 bytes, high nibble = left), colour + nibble. A cell: 10 + MIXN.
        .global lb_oc4
        .thumb_func
lb_oc4:
        OB_ENTRY 0
50:      GLYPH 5, 0
        MIXN 0, 1, 0, 3, 2, 5, 4, 7, 6
        OBTAIL
        .global lb_oc4f
        .thumb_func
lb_oc4f:
        OB_ENTRY 1
50:      GLYPH 5, 1
        MIXN 0, 6, 7, 4, 5, 2, 3, 0, 1
        OBTAIL

@ r2 = colour of the cell in r5 (base + 16 bank), byte. 5 clocks
.macro BANK
        lsrs r2, r5, #10        @ 1
        lsls r2, r2, #28        @ 1
        lsrs r2, r2, #24        @ 1  16 bank
        add  r2, r9             @ 1  + base
        uxtb r2, r2             @ 1
.endm

@ transparent 4bpp layer. Per tile: tile 0: 11; mixed: 20 + MIXN; solid: k = 0 68 (16 px).
.macro TT4 lw, ls
10:     CELL \lw                @ 5
        beq  12f                @ 1 / 2
        lsrs r1, r1, #22        @ 1
        BANK                    @ 5
        cmp  r1, lr             @ 1
        bhs  30f                @ 1 / 2
        lsls r1, r1, #\ls       @ 1
        add  r1, r10            @ 1
        .if \lw == 4
        MIXN 0, 1, 0, 3, 2, 5, 4, 7, 6
        MIXN 1, 9, 8, 11, 10, 13, 12, 15, 14
        .else
        MIXN 0, 1, 0, 3, 2, 5, 4, 7, 6
        .endif
12:     adds r0, #(1 << \lw)
13:     cmp  r0, r11
        bne  10b
        add  sp, #16
        NEXT
30:     lsls r1, r1, #\ls       @ 1
        add  r1, r10            @ 1
        ldr  r5, =0x01010101    @ 2
        muls r5, r2             @ 1  colour in every byte
        ldr  r6, =0x00ff00ff    @ 2
        ldr  r7, =0x0f0f0f0f    @ 2
        .if \lw == 4
        ldm  r1, {r1, r2}       @ 3
        uxth r3, r1             @ 1
        SPREAD r3               @ 8
        lsrs r1, r1, #16        @ 1
        SPREAD r1               @ 8
        str  r3, [sp, #0]       @ 2
        str  r1, [sp, #4]       @ 2
        uxth r3, r2
        SPREAD r3
        lsrs r2, r2, #16
        SPREAD r2
        str  r3, [sp, #8]
        str  r2, [sp, #12]
        .else
        ldr  r1, [r1]
        uxth r3, r1
        SPREAD r3
        lsrs r1, r1, #16
        SPREAD r1
        str  r3, [sp, #0]
        str  r1, [sp, #4]
        .endif
        mov  r1, sp             @ 1
        lsls r2, r0, #30        @ 1
        bne  31f                @ 1 / 2
        .if \lw == 4
        ldm  r1!, {r2-r5}       @ 5
        stm  r0!, {r2-r5}       @ 5
        .else
        ldm  r1!, {r2-r3}
        stm  r0!, {r2-r3}
        .endif
        b    13b                @ 2
31:     FULLK (1 << (\lw-2))
        b    12b
        .ltorg
.endm

        .global lb_tt16_4
        .thumb_func
lb_tt16_4:
        TL_ENTRY 4
        sub  sp, #16
        TT4  4, 7

        .global lb_tt8_4
        .thumb_func
lb_tt8_4:
        TL_ENTRY 3
        sub  sp, #16
        TT4  3, 5

@ opaque 4bpp layer, dst word aligned. 16 px: 56 a tile, 8 px: 34.
.macro TO4 lw, ls
        ldr  r6, =0x00ff00ff
        ldr  r7, =0x0f0f0f0f
1:      CELL \lw                @ 5
        BANK                    @ 5
        ldr  r5, =0x01010101    @ 2
        muls r5, r2             @ 1  colour in every byte
        lsrs r1, r1, #(22-\ls)  @ 1
        add  r1, r10            @ 1  tile row
        .if \lw == 4
        ldm  r1, {r1, r2}       @ 3
        uxth r3, r1             @ 1
        SPREAD r3               @ 8
        str  r3, [r0, #0]       @ 2
        lsrs r1, r1, #16        @ 1
        SPREAD r1               @ 8
        str  r1, [r0, #4]       @ 2
        uxth r3, r2
        SPREAD r3
        str  r3, [r0, #8]
        lsrs r2, r2, #16
        SPREAD r2
        str  r2, [r0, #12]
        .else
        ldr  r1, [r1]
        uxth r3, r1
        SPREAD r3
        str  r3, [r0, #0]
        lsrs r1, r1, #16
        SPREAD r1
        str  r1, [r0, #4]
        .endif
        adds r0, #(1 << \lw)    @ 1
        cmp  r0, r11            @ 1
        bne  1b                 @ 2
        NEXT
        .ltorg
.endm
        .global lb_to16_4
        .thumb_func
lb_to16_4:
        TL_ENTRY 4
        TO4  4, 7
        .global lb_to8_4
        .thumb_func
lb_to8_4:
        TL_ENTRY 3
        TO4  3, 5

        .section .scratch_y.linebuf_build, "ax"
@ uint32_t *lb_layer_entries(uint32_t *e, const lb_lprep *p, int y, uint8_t *view)
@ p (setup.c lb_layer_prep, once a frame): handler, scrollx, tabx (int16 a line, or 0), map width in
@ pixels - 1, scrolly, map height in pixels - 1, map, log2 map width (tiles), log2 tile width, set,
@ bytes a tile row, opq, base. Writes one entry (7 words), two where the map wraps. Returns e.
@ 87 clocks (with tabx; wrap +20) including the call.
        .global lb_layer_entries
        .thumb_func
lb_layer_entries:
        push {r4-r7, lr}            @ 6
        mov  r4, r8
        mov  r5, r9
        mov  r6, r10
        push {r4-r6}                @ 4
        ldm  r1!, {r4-r6}           @ 4  h, sx, tabx
        mov  r12, r4                @ 1
        cmp  r6, #0                 @ 1
        beq  1f                     @ 2 / 1
        lsls r7, r2, #1             @ 1
        ldrsh r7, [r6, r7]          @ 2
        adds r5, r7                 @ 1  sx + tabx[y]
1:      ldm  r1!, {r4, r6, r7}      @ 4  wmask, sy, hmask
        ands r5, r4                 @ 1  mx
        adds r6, r2                 @ 1
        ands r6, r7                 @ 1  my
        ldm  r1!, {r2, r4, r7}      @ 4  map, wl, lw
        mov  r8, r7                 @ 1  lw
        mov  r10, r4                @ 1  wl
        movs r4, #1                 @ 1
        lsls r4, r7                 @ 1
        subs r4, #1                 @ 1  ts - 1
        mov  lr, r4                 @ 1
        ands r4, r5                 @ 1  fine
        lsrs r5, r7                 @ 1  col
        mov  r9, r5                 @ 1
        subs r3, r4                 @ 1  dst = view - fine
        add  r4, lr                 @ 1
        adds r4, #160               @ 1
        adds r4, #160               @ 1
        lsrs r4, r7                 @ 1  n = (fine + 320 + ts - 1) >> lw
        mov  r5, lr                 @ 1
        ands r5, r6                 @ 1  line in the tile
        lsrs r6, r7                 @ 1  map row
        mov  r7, r10                @ 1
        lsls r6, r7                 @ 1
        lsls r6, r6, #1             @ 1
        adds r2, r6                 @ 1  the map row
        mov  r10, r2                @ 1
        mov  r6, r9                 @ 1
        lsls r6, r6, #1             @ 1
        adds r2, r6                 @ 1  cell of the first tile
        movs r6, #1                 @ 1
        lsls r6, r7                 @ 1  map width in tiles
        mov  r7, r9                 @ 1
        subs r6, r7                 @ 1  tiles before the wrap
        mov  r9, r6                 @ 1
        ldm  r1!, {r6, r7}          @ 3  set, rowbytes
        muls r5, r7                 @ 1
        adds r5, r6                 @ 1  rowbase
        ldm  r1!, {r6, r7}          @ 3  opq, base
        mov  r1, r12                @ 1  h
        mov  r12, r2                @ 3  r2 <-> r3: dst, cells
        mov  r2, r3
        mov  r3, r12
        mov  r12, r4                @ 3  r4 <-> r5: rowbase, n
        mov  r4, r5
        mov  r5, r12
        cmp  r5, r9                 @ 1
        bhi  2f                     @ 1 / 2
        stm  r0!, {r1-r7}           @ 8
3:      pop  {r4-r6}                @ 4
        mov  r8, r4
        mov  r9, r5
        mov  r10, r6
        pop  {r4-r7, pc}            @ 9
2:      mov  r12, r5                @ the map wraps: two runs
        mov  r5, r9
        stm  r0!, {r1-r7}
        mov  r3, r8
        lsls r5, r3                 @ first run << lw
        adds r2, r5                 @ dst of the second
        mov  r3, r10                @ the map row
        mov  lr, r1
        mov  r5, r12
        mov  r1, r9
        subs r5, r1                 @ n - first run
        mov  r1, lr
        stm  r0!, {r1-r7}
        b    3b

@ uint32_t *lb_obj_entries(uint32_t *e, const lay_obj *o, const uint8_t *idx, int n, int y, uint8_t *view)
@ One entry (6 words) for each of the objects idx[0..n-1], n >= 1, which must be on line y.
@ A lay_obj is 24 bytes (layers.h): y, 8h, handler, dx, n, colour, cells, set, gl, stride,
@ cost (bit 15: flip Y).
        .global lb_obj_entries
        .thumb_func
lb_obj_entries:
        push {r4-r7, lr}            @ 6
        mov  r4, r8
        mov  r5, r9
        mov  r6, r10
        mov  r7, r11
        push {r4-r7}                @ 9
        ldr  r4, [sp, #36]          @ 2  y
        ldr  r5, [sp, #40]          @ 2  view
        mov  r8, r4
        mov  r9, r5
        mov  r11, r1
        adds r3, r2
        mov  r10, r3                @ end of idx
1:      ldrb r4, [r2]               @ 2
        adds r2, #1                 @ 1
        lsls r5, r4, #1             @ 1
        adds r4, r5                 @ 1
        lsls r4, r4, #3             @ 1  * 24
        add  r4, r11                @ 1
        movs r6, #0                 @ 1
        ldrsh r6, [r4, r6]          @ 2  y
        mov  r7, r8                 @ 1
        subs r7, r6                 @ 1  line of the object
        ldrh r6, [r4, #22]          @ 2
        lsrs r6, r6, #16            @ 1  C = flip Y
        bcc  2f                     @ 2 / 1
        ldrh r5, [r4, #2]           @ 2  8h
        subs r7, r5, r7             @ 1
        subs r7, #1                 @ 1
2:      ldr  r1, [r4, #4]           @ 2  handler
        movs r5, #8                 @ 1
        ldrsh r3, [r4, r5]          @ 2  dx
        add  r3, r9                 @ 1
        stm  r0!, {r1, r3}          @ 3
        lsrs r1, r7, #3             @ 1
        ldrb r5, [r4, #21]          @ 2  stride
        muls r1, r5                 @ 1
        ldr  r5, [r4, #12]          @ 2
        adds r1, r5                 @ 1  cells of this row
        lsls r7, r7, #29            @ 1
        lsrs r7, r7, #29            @ 1
        ldrb r5, [r4, #20]          @ 2  bytes a glyph line
        muls r7, r5                 @ 1
        ldr  r3, [r4, #16]          @ 2
        adds r3, r7                 @ 1  glyph line
        ldrb r5, [r4, #10]          @ 2  n
        ldrb r6, [r4, #11]          @ 2  colour
        stm  r0!, {r1, r3, r5, r6}  @ 5
        cmp  r2, r10                @ 1
        bne  1b                     @ 2
        pop  {r4-r7}
        mov  r8, r4
        mov  r9, r5
        mov  r10, r6
        mov  r11, r7
        pop  {r4-r7, pc}

@ ---------------------------------------------------------------------------- wild addresses
@ Tile numbers and pointers come from the program: they may lead a kernel out of the memory,
@ a hard fault. On core 1 inside lb_run that ends the list (the line stays as far as it was
@ drawn) and is counted; the 6502 side sees it in STATUS. Anything else stops as before.
        .section .bss.lbStack, "aw", %nobits
        .balign 4
        .global lbStack, layFaults
lbStack:   .space 4                 @ lb_run's stack pointer, 0 outside
layFaults: .space 4
#ifndef LAY_BENCH
        .section .text.isr_hardfault, "ax"
        .global isr_hardfault
        .thumb_func
isr_hardfault:
        ldr  r0, =0xd0000000        @ CPUID
        ldr  r0, [r0]
        cmp  r0, #1
        bne  9f
        ldr  r1, =lbStack
        ldr  r0, [r1]
        cmp  r0, #0
        beq  9f
        movs r2, #0
        str  r2, [r1]
        ldr  r1, =layFaults
        ldr  r2, [r1]
        adds r2, #1
        str  r2, [r1]
        subs r0, #32                @ an exception frame that returns to lb_end with lb_run's
        movs r2, #7                 @ stack; frames are 8 byte aligned: bit 9 of xPSR says that
        ands r2, r0                 @ 4 bytes were left out
        subs r0, r2
        lsls r2, r2, #7
        movs r3, #1
        lsls r3, r3, #24            @ Thumb
        orrs r2, r3
        str  r2, [r0, #28]
        ldr  r3, =lb_end
        movs r2, #1
        bics r3, r2
        str  r3, [r0, #24]
        mov  sp, r0
        bx   lr
#if NEO_RESCUE || NEO_SELFHEAL
9:      ldr  r0, =healRegs+16       @ r4..r7 as they were, r0..r3 from the frame (rescue.cpp)
        stm  r0!, {r4-r7}
        subs r0, #32
        mov  r1, sp
        ldm  r1!, {r4-r7}
        stm  r0!, {r4-r7}
        mov  r2, sp                 @ NEO_SELFHEAL, NEO_RESCUE: the fault's frame (main stack) to
        ldr  r0, [r2, #24]          @ rescue.cpp, which restarts the board: pc,
        ldr  r1, [r2, #20]          @ lr,
        ldr  r3, [r2, #28]          @ xpsr, on this core's stack from its top
        ldr  r4, =0xd0000000
        ldr  r4, [r4]
        ldr  r5, =__StackTop
        cmp  r4, #0
        beq  8f
        ldr  r5, =__StackOneTop
8:      mov  sp, r5
        bl   RESCUEFault
7:      b    7b
#else
9:      bkpt #0
        b    9b
#endif
        .ltorg
#endif
