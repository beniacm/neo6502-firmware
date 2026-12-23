\ speed.fs - how fast the 6502 runs, and how long the sound interrupt takes, in twelve
\ states of the board: four screens (the Neo's console, an 80 x 60 text screen in mode 8,
\ mode 9 with nothing drawn, mode 9 with 128 objects) times three sounds (off, a song of
\ four voices, eight voices held).  Plain Tali Forth 2: the API through $FF00 only.
\   fload speed.fs  speeds
\ A state takes about 3.5 s, all twelve about 45 s; then a table, one line per state:
\   screen sound  kHz kHz100 irq irqmax voc st drop
\ kHz: 6502 cycles a millisecond while it ran a loop of its own for 3 s, by the cycles
\ and microseconds of system function 13 (the firmware's own time does not count as
\ cycles, so what the firmware takes shows as fewer kHz); kHz100: the same cycles by
\ the 100 Hz timer (function 1).  irq, irqmax: the sound interrupt's mean time and its
\ longest in the 3 s, clocks (sound function 16; it counts in steps of 32, irqmax 8160
\ means that or more).  voices: the voices sounding, as bits (voc).  st, drop: what the
\ video core reports in modes 8 and 9 for the last frame (1: objects left out, 8: a layer
\ left out; lines it had to leave something out on).
\ Every loop has a bound.  At the end the screen and the sound are as at the start of
\ Forth (console, sound reset).  Remove with -speed.

marker -speed
decimal

\ ---- The API: function, group; parameters at $FF04 -------------------------------
: sp-wait ( -- )   100 0 do $ff00 c@ 0= if leave then loop ;
: sp-api ( fn group -- )   swap $ff01 c!  $ff00 c!  sp-wait ;
: sp-p! ( b n -- )   $ff04 + c! ;
: sp-w! ( w n -- )   2dup sp-p!  swap 8 rshift swap 1+ sp-p! ;

\ ---- The clocks, copied off the parameters at once ---------------------------------
: sp-ticks ( -- u )   1 1 sp-api  $ff04 @ ;                       \ 100 Hz, low 16 bits
: sp-cyc ( -- dcycles dus )   13 1 sp-api  $ff04 @ $ff06 @  $ff08 @ $ff0a @ ;
: sp-snd ( -- mean longest voices )                               \ the longest starts again
  255 0 sp-p!  16 8 sp-api  $ff06 c@ $ff07 c@ $ff05 c@ ;
: sp-settle ( n -- )   sp-ticks  300 0 do  2000 0 do loop          \ n hundredths of a second
  sp-ticks over - 2 pick u< 0= if leave then  loop  2drop ;

\ ---- One measurement: the 6502 in a loop for 3 s ----------------------------------
2variable sp-c0   2variable sp-u0   variable sp-t0
: sp-measure ( -- khz khz100 mean longest voices )
  sp-snd drop 2drop
  sp-cyc sp-u0 2! sp-c0 2!  sp-ticks sp-t0 !
  500 0 do  2000 0 do loop  sp-ticks sp-t0 @ - 300 u< 0= if leave then  loop
  sp-cyc  sp-ticks sp-t0 @ - >r                                   ( dc du )
  sp-u0 2@ d- 1000 um/mod nip >r                                  ( dc )
  sp-c0 2@ d-  2dup r> um/mod nip  -rot  r> 10 * um/mod nip
  sp-snd ;

\ ---- Sounds --------------------------------------------------------------------
create sp-song                                  \ four voices, each a phrase for ever
  78 c, 83 c, 1 c, 4 c,  0 c, 0 c,  24 c, 0 c,  \ "NS", version 1, 4 instruments,
                                                \ tempo 0 (3000 ticks a minute)
  96 c, 0 c,  106 c, 0 c,  116 c, 0 c,  126 c, 0 c,   0 c, 0 c, 0 c, 0 c, 0 c, 0 c, 0 c, 0 c,
  32 c, 0 c,  48 c, 0 c,  64 c, 0 c,  80 c, 0 c,    \ the instruments' offsets
  0 c, $04 c, $C4 c, 96 c, 40 c, 5 c, 5 c, 22 c, 18 c, 0 c, 0 c, 0 c, 0 c, 0 c, 150 c, 0 c,  \ pulse
  2 c, $05 c, $C3 c, 0 c, 0 c, 0 c, 0 c, 0 c, 0 c, 0 c, 0 c, 0 c, 0 c, 0 c, 200 c, 0 c,      \ triangle
  3 c, $05 c, $A3 c, 0 c, 0 c, 0 c, 3 c, 20 c, 0 c, 0 c, 0 c, 0 c, 0 c, 206 c, 120 c, 0 c,  \ saw
  1 c, $00 c, $C4 c, 0 c, 0 c, 0 c, 0 c, 0 c, 0 c, 0 c, 0 c, 0 c, 0 c, 60 c, 60 c, 0 c,     \ noise
  $C3 c, 0 c, $87 c, $C6 c, 0 c, 69 c, 72 c, 76 c, 74 c, $C7 c,
  $C3 c, 1 c, $87 c, $C6 c, 0 c, 45 c, 45 c, 43 c, 43 c, $C7 c,
  $C3 c, 2 c, $87 c, $C6 c, 0 c, 57 c, 60 c, 55 c, 59 c, $C7 c,
  $C3 c, 3 c, $87 c, $C6 c, 0 c, 90 c, 90 c, 90 c, 90 c, $C7 c,
: sp-quiet ( -- )   1 8 sp-api ;                                   \ sound reset
: sp-song4 ( -- )   sp-quiet  1 0 sp-p!  sp-song 1 sp-w!  0 3 sp-p!  15 8 sp-api ;
: sp-voices8 ( -- )   sp-quiet  8 0 do                             \ eight held notes
    i 0 sp-p!  48 i 5 * + 8 lshift 1 sp-w!  100 3 sp-p!  0 4 sp-p!
    sp-song 32 + i 3 and 16 * + 5 sp-w!  0 7 sp-p!  12 8 sp-api  loop ;
: sp-sound ( n -- )   dup 0= if sp-quiet then  dup 1 = if sp-song4 then  2 = if sp-voices8 then ;

\ ---- Screens -------------------------------------------------------------------
create sp-hr 96 allot   create sp-objs 2048 allot   create sp-row 80 allot
: sp-regs ( mode -- )   sp-hr 96 erase  sp-hr c!  -1 sp-hr 6 + !  sp-objs sp-hr 8 + !
  $FF sp-hr 16 + c!  480 sp-hr 19 + ! ;
: sp-show ( -- )   sp-hr 0 sp-w!  68 5 sp-api  1 sp-hr 1+ c! ;     \ mode on, then a flip
: sp-console ( -- )   0 0 sp-w!  68 5 sp-api  34 5 sp-api  page  sp-hr 96 erase ;  \ off
: sp-blit ( src dst u -- )   6 sp-w!  4 sp-w!  $80 3 sp-p!  1 sp-w!  0 0 sp-p!  2 12 sp-api ;
: sp-text ( -- )                                 \ mode 8: 80 x 60 characters, all set
  80 0 do 33 i + sp-row i + c! loop  60 0 do sp-row i 80 * 80 sp-blit loop
  sp-row 80 $21 fill  60 0 do sp-row $1400 i 80 * + 80 sp-blit loop
  8 sp-regs  2 sp-hr 32 + c!  0 sp-hr 34 + !  2 sp-hr 36 + c!  $FF sp-hr 37 + c!
  $1400 sp-hr 44 + !  2 sp-hr 46 + c!  sp-show ;
: sp-m9 ( -- )   9 sp-regs  sp-show ;            \ mode 9, nothing in it
: sp-obj ( i -- )                                \ 4 x 4 characters of the font, 32 x 32
  dup 16 * sp-objs + >r
  dup 15 and 20 * r@ !  dup 4 rshift 30 * r@ 2 + !
  sp-row r@ 4 + !  0 r@ 6 + c!  4 r@ 7 + c!  4 r@ 8 + c!  0 r@ 9 + c!
  15 and 1+ r@ 10 + c!  $FF r@ 12 + c!  0 r> 13 + c! ;
: sp-m9obj ( -- )                                \ mode 9, 128 objects: 16 or 32 a line
  16 0 do 65 i + sp-row i + c! loop  128 0 do i sp-obj loop
  9 sp-regs  128 sp-hr 10 + c!  sp-show ;
: sp-screen ( n -- )   dup 0= if sp-console then  dup 1 = if sp-text then
  dup 2 = if sp-m9 then  3 = if sp-m9obj then ;

\ ---- The twelve states, and the table --------------------------------------------
create sp-res 120 allot                          \ 12 x 10 bytes: kHz kHz100 (2 each), irq
: sp-state ( n -- )                              \ irqmax voices status dropped (1 each)
  dup 3 / sp-screen  dup 3 mod sp-sound  50 sp-settle  sp-measure   \ screen n / 3, sound n mod 3
  5 pick 10 * sp-res + >r  r@ 6 + c!  r@ 5 + c!  r@ 4 + c!  r@ 2 + !  r@ !
  sp-hr 2 + c@ r@ 7 + c!  sp-hr 3 + c@ r> 8 + c!  drop ;
: sp-name ( n -- )   dup 3 / dup 0= if ." console " then  dup 1 = if ." text80  " then
  dup 2 = if ." m9empty " then  3 = if ." m9obj   " then
  3 mod dup 0= if ." off     " then  dup 1 = if ." song4   " then  2 = if ." voices8 " then ;
: sp-table ( -- )
  cr ." screen  sound   kHz kHz100 irq irqmax voc st drop" cr
  12 0 do  i sp-name  i 10 * sp-res + >r
    r@ @ u.  r@ 2 + @ u.  r@ 4 + c@ 32 * u.  r@ 5 + c@ 32 * u.
    r@ 6 + c@ u.  r@ 7 + c@ u.  r> 8 + c@ u.  cr  loop ;
: speeds ( -- )   sp-res 120 erase  sp-hr 96 erase  12 0 do i sp-state loop
  sp-quiet sp-console  sp-table ;
cr .( speed.fs loaded: speeds runs the twelve states, about 45 s; -speed removes it) cr
