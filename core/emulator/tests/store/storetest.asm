; storetest.asm - tests of the unified store functions (group 12, 7..10) on the emulator.
; Run: neo storetest.bin@800 cold path:<dir with graphics.gfx> exitonreset
; On the board: assemble with -D BOARD=1, make it an executable (bin/exec.zip
; storetest.bin@800 run@800 -ostoretest.neo) and start it as autoexec.neo.
; Writes STORE.RES (the log below, 256 bytes) and resets. Each check writes one
; log entry of 4 bytes: check number, 'P' or 'F', the error byte, a spare byte.
; Ranges asked for are logged as entries $80+ with the 8 parameter bytes after them.

        .cpu "65c02"

        .weak
BOARD   = 0
        .endweak
CMD     = $ff00
FUNC    = $ff01
ERR     = $ff02
PAR     = $ff04

zp_a    = $10       ; pointer a
zp_b    = $12       ; pointer b
zp_n    = $14       ; count
seed    = $16
step    = $17
logp    = $18       ; log index
chk     = $19       ; check number
tmp     = $1a
sa      = $1b       ; store address (3 bytes)
np      = $1e       ; pages to scan
cnt     = $1f       ; bytes found / waits

LOGB     = $2000     ; the log, 256 bytes
RAW     = $2100     ; getrange results, 8 bytes each, 16 of them

api     .macro group,func
        lda #\func
        sta FUNC
        lda #\group
        sta CMD
        .endm

; xfer function, cpu, store (24 bit), length: sets the parameters and calls
xfer    .macro func,cpu,store,len
        lda #<\cpu
        sta PAR+0
        lda #>\cpu
        sta PAR+1
        lda #<\store
        sta PAR+2
        lda #>\store
        sta PAR+3
        lda #`\store
        sta PAR+4
        lda #<\len
        sta PAR+5
        lda #>\len
        sta PAR+6
        #api 12,\func
        .endm

; blit pagefrom,from,pageto,to,len: blitter function 2
blit    .macro pf,af,pt,at,len
        lda #\pf
        sta PAR+0
        lda #<\af
        sta PAR+1
        lda #>\af
        sta PAR+2
        lda #\pt
        sta PAR+3
        lda #<\at
        sta PAR+4
        lda #>\at
        sta PAR+5
        lda #<\len
        sta PAR+6
        lda #>\len
        sta PAR+7
        #api 12,2
        .endm

; fill addr,len,seed,step
fill    .macro addr,len,sd,st
        lda #<\addr
        sta zp_a
        lda #>\addr
        sta zp_a+1
        lda #<\len
        sta zp_n
        lda #>\len
        sta zp_n+1
        lda #\sd
        sta seed
        lda #\st
        sta step
        jsr dofill
        .endm

; check pattern a,len,seed,step: A=0 if memory holds that pattern
ispat   .macro addr,len,sd,st
        lda #<\addr
        sta zp_a
        lda #>\addr
        sta zp_a+1
        lda #<\len
        sta zp_n
        lda #>\len
        sta zp_n+1
        lda #\sd
        sta seed
        lda #\st
        sta step
        jsr dopat
        .endm

        * = $800
start   sei
        cld
        ldx #$ff
        txs
        stz logp
        stz chk
        ldx #15
-       lda $fff0,x         ; keep the vectors (check 27 writes over them)
        sta vecs,x
        dex
        bpl -
        ldx #0
-       stz LOGB,x
        stz RAW,x
        inx
        bne -

; ---- 1. the ranges, no graphics loaded, the 320 x 240 screen
        ldx #0
-       phx
        txa
        jsr getrange           ; logs entry $80+x and the raw values
        plx
        inx
        cpx #5              ; 0..3 and 4 (an error)
        bne -

; ---- 2. write and read back 4096 bytes at $1C000
        #fill $3000,4096,3,7
        #xfer 7,$3000,$1C000,4096
        jsr okerr           ; check 1: no error
        #fill $4000,4096,0,0
        #xfer 8,$4000,$1C000,4096
        jsr okerr           ; check 2
        #ispat $4000,4096,3,7
        jsr okz             ; check 3: read back = written

; ---- 3. swap 2000 bytes: 6502 $5000 (pattern B) with store $1D001 (pattern A, odd address)
        #fill $5000,2000,$41,3      ; A
        #xfer 7,$5000,$1D001,2000
        jsr okerr           ; check 4
        #fill $5000,2000,$99,5      ; B
        #xfer 9,$5000,$1D001,2000
        jsr okerr           ; check 5
        #ispat $5000,2000,$41,3
        jsr okz             ; check 6: 6502 has A
        #xfer 8,$6000,$1D001,2000
        #ispat $6000,2000,$99,5
        jsr okz             ; check 7: store has B
        ; a large swap: 20480 bytes $8000-$CFFF with $1AC00, twice = no change
        #fill $8000,20480,$11,13
        #xfer 7,$8000,$1AC00,20480  ; store: pattern C
        #fill $8000,20480,$77,1     ; 6502: pattern D
        #xfer 9,$8000,$1AC00,20480
        jsr okerr           ; check 8
        #ispat $8000,20480,$11,13
        jsr okz             ; check 9: 6502 has C
        #xfer 9,$8000,$1AC00,20480
        #ispat $8000,20480,$77,1
        jsr okz             ; check 10: swapped back, D

; ---- 4. bounds: each must fail and change nothing
        #fill $3000,256,$5A,0       ; $5A everywhere
        #xfer 7,$3000,$1FF00,256    ; store $1FF00..$1FFFF = $5A
        jsr okerr           ; check 11: the last byte of the store is reachable
        #fill $3000,256,$C3,0
        #xfer 7,$3000,$1FF01,256    ; one byte past the end
        jsr failerr         ; check 12
        #xfer 9,$3000,$1FF01,256
        jsr failerr         ; check 13
        #xfer 8,$3000,$1FF01,256
        jsr failerr         ; check 14
        #ispat $3000,256,$C3,0
        jsr okz             ; check 15: the 6502 side unchanged
        #xfer 8,$3000,$1FF00,256
        #ispat $3000,256,$5A,0
        jsr okz             ; check 16: the store side unchanged
        #xfer 7,$3000,$20000,1      ; at the end of the store
        jsr failerr         ; check 17
        #xfer 7,$3000,$20000,0      ; nothing, at the end: allowed
        jsr okerr           ; check 18
        #xfer 7,$3000,$FFFFFF,1     ; far outside
        jsr failerr         ; check 19
        #xfer 7,$FFF0,$1C000,$11    ; 6502 getrange past $FFFF
        jsr failerr         ; check 20
        #xfer 8,$FEFF,$1C000,2      ; meets the control block ($FF00)
        jsr failerr         ; check 21
        #xfer 9,$FF0B,$1C000,1      ; its last parameter byte
        jsr failerr         ; check 22
        #xfer 7,$FF00,$1C000,1      ; reading it is refused too
        jsr failerr         ; check 23
        #xfer 8,$FF0C,$1F000,1      ; just after it: allowed
        jsr okerr           ; check 24
        #xfer 7,$0000,$1F000,$0100  ; the zero page (copy out): allowed
        jsr okerr           ; check 25
        #xfer 7,$0000,$10000,$FF00  ; everything below the control block
        jsr okerr           ; check 26
        #xfer 8,$FFF0,$1F000,$10    ; up to $FFFF: allowed (the vectors are put back below)
        jsr okerr           ; check 27
        jsr fixvec

; ---- 5. the store's parts are the old memories: page $90 and pages $80/$81
        #fill $3000,16,$21,9
        lda #0              ; blit $3000 (page 0) -> page $90 offset $0100
        sta PAR+0
        lda #$00
        sta PAR+1
        lda #$30
        sta PAR+2
        lda #$90
        sta PAR+3
        lda #$00
        sta PAR+4
        lda #$01
        sta PAR+5
        lda #16
        sta PAR+6
        stz PAR+7
        #api 12,2
        jsr okerr           ; check 28
        #xfer 8,$7000,$12C00+$100,16
        #ispat $7000,16,$21,9
        jsr okz             ; check 29: page $90 offset $100 = store $12D00
        #fill $3000,16,$33,1
        lda #0              ; blit $3000 -> page $81 offset $2000 (video RAM 73728)
        sta PAR+0
        lda #$00
        sta PAR+1
        lda #$30
        sta PAR+2
        lda #$81
        sta PAR+3
        lda #$00
        sta PAR+4
        lda #$20
        sta PAR+5
        lda #16
        sta PAR+6
        stz PAR+7
        #api 12,2
        jsr okerr           ; check 30
        #xfer 8,$7000,$12000,16
        #ispat $7000,16,$33,1
        jsr okz             ; check 31
        ; and the other way: store write at $1ABF0 shows in page $90 at $7FF0
        #fill $3000,16,$44,2
        #xfer 7,$3000,$1ABF0,16
        lda #$f0            ; blit page $90 $7FF0 -> $7100
        sta PAR+1
        lda #$7f
        sta PAR+2
        lda #$90
        sta PAR+0
        lda #0
        sta PAR+3
        lda #$00
        sta PAR+4
        lda #$71
        sta PAR+5
        lda #16
        sta PAR+6
        stz PAR+7
        #api 12,2
        #ispat $7100,16,$44,2
        jsr okz             ; check 32
        ; page $90 ends where it did: offset $8000 is refused
        lda #$90
        sta PAR+0
        stz PAR+1
        lda #$80
        sta PAR+2
        stz PAR+3
        stz PAR+4
        lda #$71
        sta PAR+5
        lda #1
        sta PAR+6
        stz PAR+7
        #api 12,2
        jsr failerr         ; check 33

; ---- 6. a swap of the code that calls it: the 6502 goes on in the new code
        ldx #0
-       lda stubA,x         ; $9000: stub A, $9400: stub B
        sta $9000,x
        lda stubB,x
        sta $9400,x
        inx
        cpx #stubEnd-stubA
        bne -
        #xfer 7,$9400,$1E000,$100   ; store: B
        stz tmp
        jsr $9000           ; swaps $9000..$90FF with the store, inside the stub
        lda tmp
        cmp #$22            ; B's code ran after the call
        jsr okeq            ; check 34
        #xfer 8,$7000,$1E000,stubEnd-stubA
        lda $7000+(stubSet-stubA)+1      ; the store now holds stub A: its LDA #$11
        cmp #$11
        jsr okeq            ; check 35

; ---- 7. ranges again, after loading graphics.gfx, and in modes 7, 8, 9
        lda #<gname
        sta PAR+0
        lda #>gname
        sta PAR+1
        lda #$ff
        sta PAR+2
        sta PAR+3
        #api 3,2            ; load to $FFFF: the graphics objects
        jsr okerr           ; check 36
        lda #1
        jsr getrange           ; entry $81 again (after the load)
        #xfer 8,$2180,$12C00,4      ; the .gfx header, for the checker
        ldx #7
        jsr mode            ; mode 7
        lda #3
        jsr getrange
        ldx #8
        jsr mode
        lda #3
        jsr getrange
        ldx #9
        jsr mode
        lda #3
        jsr getrange
        lda #0              ; off
        sta PAR+0
        sta PAR+1
        #api 5,68
        lda #3
        jsr getrange

; ---- 8. blitter pages $82,$83: the whole store from 0; $80,$81 keep their bounds
        #fill $3000,16,$55,3
        #blit $00,$3000,$83,$abf0,16    ; to store $1ABF0
        jsr okerr           ; check 37
        #xfer 8,$7000,$1ABF0,16
        #ispat $7000,16,$55,3
        jsr okz             ; check 38: the store has it
        #fill $3000,16,$66,5
        #xfer 7,$3000,$00100,16
        #blit $82,$0100,$00,$7200,16    ; from store $100 (video RAM)
        #ispat $7200,16,$66,5
        jsr okz             ; check 39
        #blit $81,$2c00,$00,$7100,1     ; video RAM ends at $12C00 on page $81, as before
        jsr failerr         ; check 40
        #blit $83,$ffff,$00,$7100,2     ; past the end of the store
        jsr failerr         ; check 41
        #fill $3000,32,$77,7
        #blit $00,$3000,$82,$fff0,32    ; across $82:$FFFF into page $83 (store $FFF0..$1000F)
        jsr okerr           ; check 42
        #xfer 8,$7000,$0FFF0,32
        #ispat $7000,32,$77,7
        jsr okz             ; check 43

; ---- 9. mode 8: each frame the firmware writes the text windows' fonts and colour tables
;      into the top of the video RAM (window 0: 41984.. and 60416..; window 1: 39936.. and
;      44032..). Fill 39936..76799 with $11 and see what is written.
        jsr fill11
        ldx #9
        jsr mode
        jsr frames
        lda #<39936
        ldx #>39936
        ldy #36864/256
        jsr scan
        lda same
        jsr okz             ; check 44: mode 9 leaves it
        jsr fill11
        ldx #8
        jsr mode            ; mode 8, window 0 text, window 1 off
        lda #2
        sta $2420
        lda #$26            ; characters at $2600
        sta $2423
        lda #1
        sta $2401           ; FLIP
        jsr frames
        lda #<41984
        ldx #>41984
        ldy #2048/256
        jsr scan
        lda diff
        jsr okz             ; check 45: window 0's font written over
        lda #<60416
        ldx #>60416
        ldy #16384/256
        jsr scan
        lda diff
        jsr okz             ; check 46: window 0's colour table written over
        lda #<39936
        ldx #>39936
        ldy #2048/256
        jsr scan
        lda same
        bne +
        lda #<44032
        ldx #>44032
        ldy #16384/256
        jsr scan
        lda same
+       jsr okz             ; check 47: window 1's (off) left
        lda #2              ; window 1 on, its own font slot and colours
        sta $2430
        lda #$26
        sta $2433
        lda #1
        sta $2435
        lda #16
        sta $2436
        lda #1
        sta $2401           ; FLIP: take the registers at the next frame
        jsr frames
        lda #<39936
        ldx #>39936
        ldy #2048/256
        jsr scan
        lda diff
        bne +
        lda #<44032
        ldx #>44032
        ldy #16384/256
        jsr scan
        lda diff
+       jsr okz             ; check 48: window 1's written over
        lda #0              ; off: the 320x240 screen
        sta PAR+0
        sta PAR+1
        #api 5,68
        jsr fill11
        jsr frames          ; (the 320x240 screen is this memory: the console may draw
        lda #$a5            ; in it, so look for the tables' bytes only)
        sta val
        lda #<39936
        ldx #>39936
        ldy #4096/256
        jsr scanv
        lda diff
        bne +
        lda #$5a
        sta val
        lda #<44032
        ldx #>44032
        ldy #32768/256
        jsr scanv
        lda diff
+       jsr okz             ; check 49: no tables written on the 320x240 screen

; ---- 10. mode 7: each frame the firmware builds its colour table in the top 16 KB of the
;      video RAM (60416..76799). Fill 39936..76799 with $11 and see what is written. The
;      table's bytes are the firmware's (TMDS symbols; the emulator writes $5A): what is
;      checked is that it is written, and the same again after a program wrote over it.
        jsr fill11
        ldx #7
        jsr mode
        jsr frames
        lda #<60416
        ldx #>60416
        ldy #16384/256
        jsr sumv
        lda sum
        sta sum1
        lda sum+1
        sta sum1+1
        lda n11+1           ; fewer than 4096 of the 16384 bytes still $11
        cmp #$10
        bcs +
        lda #0
+       jsr okz             ; check 50: the table is written
        lda #<39936
        ldx #>39936
        ldy #20480/256
        jsr scan
        lda same
        jsr okz             ; check 51: below it left
        jsr fill11          ; a program writes over it: the next frames write it again
        jsr frames
        lda #<60416
        ldx #>60416
        ldy #16384/256
        jsr sumv
        ldx #1
        lda sum
        cmp sum1
        bne +
        lda sum+1
        cmp sum1+1
        bne +
        ldx #0
+       txa
        jsr okz             ; check 52: written again, the same
        lda #0              ; off: the 320x240 screen
        sta PAR+0
        sta PAR+1
        #api 5,68
        jsr fill11
        jsr frames
        lda #<60416
        ldx #>60416
        ldy #16384/256
        jsr scan
        lda same
        jsr okz             ; check 53: not after mode 7 has ended

; ---- 11. API 1,14: the build. Part 0: the store's size, the same as range 0 says;
;      part 30 is not there (error)
        stz PAR+0
        #api 1,14
        lda ERR
        bne +
        ldx #3
-       lda PAR+0,x
        cmp RAW+4,x
        bne +
        dex
        bpl -
        lda #30
        sta PAR+0
        #api 1,14
        lda ERR
        eor #1
+       jsr okz             ; check 54: build information

; ---- the build (API 1,14 parts 0..7) into RAW+$C0, saved with the log: on the board
;      the stacks' depth so far, the heap left and the last restart (check.py shows them)
        ldx #0
bild    stx PAR+0
        #api 1,14
        txa
        asl a
        asl a
        asl a
        tay
        phx
        ldx #0
-       lda PAR,x
        sta RAW+$c0,y
        iny
        inx
        cpx #8
        bne -
        plx
        inx
        cpx #8
        bne bild

; ---- done: save the log and reset
        lda #<fname
        sta PAR+0
        lda #>fname
        sta PAR+1
        lda #<LOGB
        sta PAR+2
        lda #>LOGB
        sta PAR+3
        lda #0
        sta PAR+4
        lda #2              ; 512 bytes: log and ranges
        sta PAR+5
        #api 3,3
        .if BOARD           ; on the board (64tass -D BOARD=1): stop here, so that
-       bra -               ; an autoexec.neo does not run again and again
        .endif
        #api 1,7
-       bra -

; ---- the routine that is swapped: A at $9000, B (in the store) the same but $22
stubA
        #xfer 9,$9000,$1E000,$100
stubSet lda #$11
        sta tmp
        rts
stubEnd
stubB
        #xfer 9,$9000,$1E000,$100
        lda #$22
        sta tmp
        rts

; ---- mode X: a register block at $2400 (96 bytes, zero but the mode), group 5,68
mode    ldy #0
-       lda #0
        sta $2400,y
        iny
        cpy #96
        bne -
        stx $2400
        cpx #7
        bne +
        lda #$00            ; mode 7: screen $2500, colours $2500, firmware font
        sta $2401
        sta $2405
        lda #$25
        sta $2402
        sta $2406
        lda #$ff
        sta $2410
        sta $2411
+       cpx #7
        beq +
        lda #$ff            ; modes 8, 9: no line interrupt
        sta $2406
        sta $2407
+       lda #$00
        sta PAR+0
        lda #$24
        sta PAR+1
        #api 5,68
        rts

; ---- store 39936..76799 := $11 (18 x 2048 from $3000)
fill11  #fill $3000,2048,$11,0
        lda #<39936
        sta sa
        lda #>39936
        sta sa+1
        lda #`39936
        sta sa+2
        ldx #18
-       phx
        lda #<$3000
        sta PAR+0
        lda #>$3000
        sta PAR+1
        lda sa
        sta PAR+2
        lda sa+1
        sta PAR+3
        lda sa+2
        sta PAR+4
        lda #<2048
        sta PAR+5
        lda #>2048
        sta PAR+6
        #api 12,7
        clc
        lda sa+1
        adc #8
        sta sa+1
        bcc +
        inc sa+2
+       plx
        dex
        bne -
        rts

; ---- wait 10 centiseconds (some 6 frames)
frames  #api 1,1
        lda PAR+0
        clc
        adc #10
        sta cnt
-       #api 1,1
        lda PAR+0
        cmp cnt
        bne -
        rts

; ---- scan Y pages of the store from (X:A, bank 0): same = 0 if every byte is $11,
;      diff = 0 if none is (scanv: the same against the byte in val)
scan    pha
        lda #$11
        sta val
        pla
scanv   sta sa
        stx sa+1
        stz sa+2
        sty np
        lda #1
        sta same
        sta diff
        stz nsame
        stz ndiff
-       lda #<$7000
        sta PAR+0
        lda #>$7000
        sta PAR+1
        lda sa
        sta PAR+2
        lda sa+1
        sta PAR+3
        lda sa+2
        sta PAR+4
        stz PAR+5
        lda #1
        sta PAR+6
        #api 12,8
        ldy #0
scanb   lda $7000,y
        cmp val
        bne scand
        lda #1
        sta nsame
        bra scann
scand   lda #1
        sta ndiff
scann   iny
        bne scanb
        inc sa+1
        bne +
        inc sa+2
+       dec np
        bne -
        lda ndiff
        bne +
        stz same            ; no byte differed
+       lda nsame
        bne +
        stz diff            ; no byte was $11
+       rts
same    .byte 0
diff    .byte 0
val     .byte $11
nsame   .byte 0             ; 1: a byte was $11
ndiff   .byte 0             ; 1: a byte was not

; ---- sumv: Y pages of the store from (X:A, bank 0): sum = the bytes added (16 bits),
;      n11 = how many are $11
sumv    sta sa
        stx sa+1
        stz sa+2
        sty np
        stz sum
        stz sum+1
        stz n11
        stz n11+1
-       lda #<$7000
        sta PAR+0
        lda #>$7000
        sta PAR+1
        lda sa
        sta PAR+2
        lda sa+1
        sta PAR+3
        lda sa+2
        sta PAR+4
        stz PAR+5
        lda #1
        sta PAR+6
        #api 12,8
        ldy #0
sumb    lda $7000,y
        cmp #$11
        bne +
        inc n11
        bne +
        inc n11+1
+       clc
        adc sum
        sta sum
        bcc +
        inc sum+1
+       iny
        bne sumb
        inc sa+1
        dec np
        bne -
        rts
sum     .word 0
sum1    .word 0
n11     .word 0

; ---- getrange A: log entry $80+A, error, then the 8 bytes at RAW+8*n (n = entry count)
getrange   pha
        sta PAR+0
        #api 12,10
        pla
        ora #$80
        ldx logp
        sta LOGB,x
        lda ERR
        sta LOGB+2,x
        lda #'R'
        sta LOGB+1,x
        lda rawn
        sta LOGB+3,x
        asl a
        asl a
        asl a
        tay
        ldx #0
-       lda PAR,x
        sta RAW,y
        iny
        inx
        cpx #8
        bne -
        inc rawn
        lda logp
        clc
        adc #4
        sta logp
        rts
rawn    .byte 0

; ---- log a check: A = 0 pass
logit   pha
        inc chk
        ldx logp
        lda chk
        sta LOGB,x
        lda ERR
        sta LOGB+2,x
        pla
        beq +
        lda #'F'
        bra ++
+       lda #'P'
+       sta LOGB+1,x
        inx
        inx
        inx
        inx
        stx logp
        rts
okerr   lda ERR             ; pass if no error
        jmp logit
failerr lda ERR             ; pass if an error
        eor #1
        jmp logit
okz     jmp logit           ; A = 0 from the compare
okeq    beq +               ; Z from a CMP
        lda #1
        jmp logit
+       lda #0
        jmp logit

; ---- fill zp_a, zp_n bytes, seed + i * step
dofill  ldy #0
-       lda zp_n
        ora zp_n+1
        beq +
        lda seed
        sta (zp_a),y
        clc
        adc step
        sta seed
        inc zp_a
        bne *+4
        inc zp_a+1
        lda zp_n
        bne *+4
        dec zp_n+1
        dec zp_n
        bra -
+       rts

; ---- A = 0 if zp_a holds the pattern
dopat   ldy #0
-       lda zp_n
        ora zp_n+1
        beq +
        lda (zp_a),y
        cmp seed
        bne ++
        lda seed
        clc
        adc step
        sta seed
        inc zp_a
        bne *+4
        inc zp_a+1
        lda zp_n
        bne *+4
        dec zp_n+1
        dec zp_n
        bra -
+       lda #0
        rts
+       lda #1
        rts

; ---- the vectors: check 27 wrote store bytes over $FFF0..$FFFF; put the reset vector
;      and the rest back as they were (this program does not use interrupts)
fixvec  ldx #0
-       lda vecs,x
        sta $fff0,x
        inx
        cpx #16
        bne -
        rts
vecs    .fill 16,0

gname   .byte 12
        .text "graphics.gfx"
fname   .byte 9
        .text "STORE.RES"
