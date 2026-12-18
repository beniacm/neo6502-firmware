# audio/: sound over HDMI for the 640x480 PicoDVI output (bench prototype)

*In this repository: the design note of the firmware's sound over HDMI (API group 8, function 10;
code in `core/firmware/sources/hardware/hdmi`). It was written for the bench prototype: the files
in its first table and the tests are a separate lab and are not in the repository. On the board the
sound was since heard by an HDMI capture device, in all screen modes, with no late lines. The
firmware now builds it with `HDA_STEREO=1`: the sound engine (`sndcreator.cpp`) gives left and right.*

State: in the firmware (section 6), bench tested there, **not yet on the board**. Nothing here has
met an HDMI sink or a capture dongle.

| File | What |
|---|---|
| `ref.py` | Reference encoder and decoder (packets, ECC, TERC4, islands, whole lines, stream checks). Self test: `../venv/bin/python ref.py` |
| `hda.h`, `hda_offsets.h`, `hda.c` | The structure, the tables' setup (`hda_init`, flash) and the line routine in C (`hda_line_c`) |
| `hda_kernel.S` | The line routine in assembler (`hda_line`): the one to use |
| `dmalist.py` | The scanline DMA lists of the plan as data, and a model of the DMA sending them |
| `test.py` | Bench test of both line routines against `ref.py`, and the clocks. `../venv/bin/python test.py [lines] [seed]` (3 minutes). It tests the **firmware's** files and the lists the firmware makes (section 6); `--lab` tests the copies here with `dmalist.py`'s lists |
| `timing.py` | What is left of a line in every mode with the longer interrupt (mode 7 and 320x240 have no cost rule) |
| `glue_fw.c`, `timing_glue.c` | Bench only |
| `model.py` | Rate matching model: PWM clocking options, the queue between the cores under late interrupts and stalls |
| `glue.c` | Bench only |

## 1. HDMI data islands at this timing

Timing: pixel clock 25.2 MHz, 800 pixels a line, 525 lines, both sync pulses low. PicoDVI starts
a line at the front porch: pixels 0-15 front porch, 16-111 sync, 112-159 back porch, 160-799
active. Lane 0 is TMDS channel 0 (blue, carries the syncs), lane 1 channel 1, lane 2 channel 2.

### What a sink needs to see

- **Control period**: the four control symbols. Lane 0 carries hsync (D0) and vsync (D1); lanes 1
  and 2 carry CTL0/CTL1 and CTL2/CTL3, all 0 in DVI. Between any two data periods (video or
  island) there must be a control period of at least 12 pixels, and its last 8 are the
  **preamble** of what follows: CTL0..3 = 1000 before video, 1010 before a data island (lane 1
  sends control value 01 in both cases, lane 2 00 or 01).
- **Data island**: 2 pixels of leading guard band, n x 32 pixels of packets (1 to 18), 2 pixels of
  trailing guard band. Guard band: lanes 1 and 2 send 0b0100110011; lane 0 sends the TERC4 symbol
  of (1, 1, vsync, hsync). In the packets every lane sends TERC4 symbols (4 bits a pixel).
  Lane 0: D0 hsync, D1 vsync, D2 one bit of the packet header, D3 0 on the first pixel of the
  island's first packet and 1 otherwise. Lanes 1 and 2: D0..D3 one bit of each of the four
  subpackets, lane 1 the even bits, lane 2 the odd bits.
  So **the syncs do not stop for an island**: lane 0 goes on carrying their levels in TERC4, and
  an island may lie anywhere in the blanking, across a sync edge too.
- **Video data period in HDMI**: the 8 pixel preamble, then 2 pixels of **video guard band**
  (lane 0 0b1011001100, lane 1 0b0100110011, lane 2 0b1011001100), then the pixels. A line of the
  vertical blank has neither.
- A packet is a header of 3 bytes + 1 parity byte (BCH(32,24)) and four subpackets of 7 bytes + 1
  parity byte (BCH(64,56)), all with the generator x^8 + x^7 + x^6 + 1, sent least significant bit
  first: header bit n on pixel n, subpacket bits 2n and 2n+1 on pixel n.
- TERC4, guard band and control symbols 00/01 have five ones each: the island changes nothing
  in the DC balance, and the picture's symbols start as before.

### The line of this design

One island with one packet on **every** line (vertical blank included), at the start of the sync
pulse, where hsync is constant:

| Pixels | Lane 0 | Lanes 1, 2 |
|---|---|---|
| 0-7 | control, hsync high | control 00 |
| 8-15 | control, hsync high | island preamble (control 01 on both) |
| 16-17 | guard band: TERC4(1, 1, v, 0) | guard band |
| 18-49 | packet: TERC4(1 (0 on pixel 18), header bit, v, 0) | packet |
| 50-51 | guard band | guard band |
| 52-111 | control, hsync low | control 00 |
| 112-149 | control, hsync high | control 00 |
| 150-157 | control, hsync high | active lines: video preamble (01 on lane 1, 00 on lane 2) |
| 158-159 | active lines: video guard band | active lines: video guard band |
| 160-799 | pixels, or control | pixels, or control |

Control periods: 16 pixels between the end of a line's video and the island (minimum 12, preamble
included), 106 between the island and the video guard band. The same place and the same single
packet as Shuichi Takano's implementation uses. There is room for four packets in 160 pixels
(4 + 8 + 2 + 4 x 32 + 2 + 4 + 8 + 2 = 158); one is enough and cheapest (section 4).

vsync is constant in a line (PicoDVI changes it at the start of the front porch, 16 pixels
before the place a standard source does; that is as it is now). In the island lane 0's D1 is the
line's vsync level (0 on the two sync lines), D0 is 0.

### What is sent, and how often

A cycle of 63 lines (2 ms) carries 64 samples, so 32000.000 samples a second:

| Line of the cycle | Packet |
|---|---|
| 0, 32 | Audio Clock Regeneration: N 4096, CTS 25200 (128 x 32000 = 25.2 MHz x N / CTS exactly). 1000 a second, the rate of the specification's model (128 fs / N) |
| 16 | An InfoFrame: AVI and Audio in turn, each every 126 lines (4 ms; required: every two fields) |
| 1, 17, 33, 49 | Audio Sample packet with 2 samples |
| the other 56 | Audio Sample packet with 1 sample |

- **Audio Sample packet** (type 2): HB1 = samples present (1 or 3), layout 0 (2 channels); HB2 =
  B bits << 4 (bit i set if subpacket i holds frame 0 of an IEC 60958 block of 192 frames), sample
  flat bits 0. Subpacket: left 24 bits, right 24 bits (the 16 bit sample in the top 16 bits), then a
  byte V, U, C, P of the left channel in bits 0-3 and of the right in bits 4-7. V 0 (valid), U 0,
  C the channel status bit of this frame, P even parity over the 24 bits, V, U and C. Unused
  subpackets are zero.
- **Channel status** (consumer, bit f sent in frame f, the rest of the 192 zero): byte 0 = 0x04
  (PCM, no copyright asserted, no emphasis), byte 1 = 0 (general), bits 20-23 channel number (1
  left, 2 right), byte 3 = 0x03 (32 kHz, clock accuracy level II), byte 4 = 0x02 (16 bits of at
  most 20), original frequency not indicated.
- **Audio InfoFrame** (0x84, version 1, length 10): 2 channels, coding type, sample size and
  sample frequency 0 ("refer to stream header", which HDMI requires), channel allocation 0.
- **AVI InfoFrame** (0x82, version 2, length 13), needed because with audio the signal is HDMI and
  a sink then goes by it: RGB, active format valid, underscan; 4:3, active format as the picture;
  IT content; **quantisation "default"**; VIC 1; no repetition. VIC 1 is the one CE format whose
  default is the full range 0-255, which is what the firmware sends. Saying "full" explicitly (Q
  = 2) is only allowed to a sink whose EDID says it can be selected, and the firmware does not
  read the EDID; "limited" would be wrong for the picture. If a television shows crushed blacks,
  it ignores the default for VIC 1: try Q = 2 (`ref.avi_infoframe(q=2)`, one byte in `hda_init`).
- **General Control packet**: not needed (no AVMUTE, 8 bits a colour).

### Where my knowledge of the specification is uncertain

I have no copy of the specification here; the above is from memory and from two open
implementations read online (not cloned, no code copied):
`shuichitakano/pico_lib` (dvi/data_packet.cpp, dma.cpp, dvi.cpp) and `hdl-util/hdmi`
(packet_assembler.sv, audio_sample_packet.sv, packet_picker.sv, hdmi.sv, tmds_channel.sv, the
InfoFrame modules). Checked against them: the ECC (all 256 entries of pico_lib's table equal
`ref.ECC_TABLE`, and hdl-util's shift register is `ref.ecc_lfsr`), the 16 TERC4 symbols (both),
guard bands and control symbols, which bit goes on which lane and pixel, preamble values, island
and video guard positions, subpacket layout, the channel status codes for 32 kHz and 16 bits
(hdl-util), N/CTS, InfoFrame checksum. Where they differ, or I am not sure:

1. **Lane 0, D3 on the island's first packet pixel**: 0 here and in pico_lib; hdl-util sends 1
   always. Both are said to work, so sinks seem not to care. `ref.decode_packet(strict_d3=False)`
   accepts both.
2. **Validity bit**: 0 means valid in IEC 60958, and so here and in hdl-util; pico_lib sends 1
   ("valid") and works on its author's sinks. `HDA_VALID=1` builds the other (tested).
3. **Audio InfoFrame**: pico_lib sets coding type PCM and sample size 16; hdl-util and this design
   send zeros, which I believe HDMI requires.
4. **ACR rate**: pico_lib sends one a frame (60 Hz), hdl-util 1000 a second as here. I know no
   minimum; N/CTS never change, so only the first one matters to a sink that latches them.
5. **Control period minimum of 12 pixels** and the 8 + 2 + 2 of preamble and guard bands: from
   memory, consistent with both implementations (hdl-util budgets 4 + 8).
6. The specification also wants an "extended control period" (32 pixels at least every 50 ms):
   the 106 pixels of every line cover it. Its HDCP rules (keep-out windows) do not apply.
7. Channel status details beyond frequency and word length (category, copyright) are my choice,
   not checked against a second source. Sinks commonly ignore them.
8. **No published packet example was found** to compare whole islands with (the Hamsterworks page
   that both implementations cite is only in the web archive, which I could not fetch). So the
   island as a whole is checked only by my own decoder; the parts are checked as listed above.

## 2. ref.py

Encoder: `Packet` -> `packet_symbols` / `island_symbols` / `line_symbols` (800 symbols a lane).
Decoder, written from the receiving side: `decode_packet` (reverse TERC4 map, sync bits, D3, the
five syndromes), `decode_island` (guard bands), `decode_line` (finds control and data periods in
800 symbols and checks the rules: 12 pixels of control before data, exactly 8 of the right
preamble, guard bands, no stray CTL bits, constant vsync, where hsync is), `parse_packet`
(sample parity, InfoFrame checksum, equal ACR subpackets), `StreamChecker` (blocks of 192 frames,
channel status of both channels, V/U bits, what was sent when).

ECC in four formulations that the self test compares on random data: the shift register, a
polynomial division (message times x^8 modulo g, first bit the highest power), a 256 entry
table, a 16 entry table; the receiver's syndrome (whole block modulo g = 0) is a fifth; single
and double bit errors are detected. Known answers from pico_lib's table are in the self test.

## 3. The M0+ code

PicoDVI's serialiser takes 32 bit words through one DMA channel a lane; a word is two symbols,
the first in bits 0-9, the second in bits 10-19 (`DVI_SYMBOLS_PER_WORD` 2), each sent bit 0
first; the PIO program makes the differential pair from the single bit. The blanking is sent the
same way from `dvi_ctrl_syms` (each control symbol twice in a word), so a data island is simply
18 more words a lane.

`hda_line(hda *s, unsigned vsync_level)` builds the island of one line into three buffers in the
structure: `isl0` (lane 0: guard, 16 packet words, guard) and `isl12[2]` (lanes 1 and 2: the
line's first 52 pixels: 4 words of control, 4 of preamble, guard, 16 packet words, guard; only
the 16 are written each line). It:

1. steps the cycle of 63 lines and picks the packet (table above);
2. for a sample: takes it from the queue, makes the subpacket: both parities in one fold, the
   channel status bits from a 40 byte table by frame number, the ECC through a 256 byte table (6
   lookups: the subpacket's first byte is 0); headers come ready with ECC from a table of the 5
   that occur; ACR and the two InfoFrames are kept as header + one subpacket with ECC (12 bytes
   each: their other subpackets are zero, or equal for ACR);
3. sorts the bits by lane (even bits lane 1, odd bits lane 2, subpacket 1's beside subpacket
   0's), and expands: lane 0 two header bits a word through a 4 entry table (for this line's
   vsync level), lanes 1 and 2 four bits a word (two pixels x subpackets 0 and 1) through a 16
   entry table. Subpackets 2 and 3 are always zero, which is what keeps the tables at 64 bytes:
   at most 2 samples a packet. ACR, whose four subpackets are equal, has a 6 entry table.

Everything is checked word for word against `ref.py`, for the assembler and the C routine, on
random 16 bit samples (and separate left/right with `HDA_STEREO=1`), 1890 lines a build (3.6
frames, 10 blocks of 192 frames, all vsync levels), and each line is also sent through the
planned DMA lists and decoded as a sink would.

### Rate matching: lock, do not resample

- The sink regenerates 32000 Hz from the pixel clock by N/CTS, and the line routine sends 64
  samples every 63 lines: exactly 32000 a second of the same clock. So the source of the samples
  must make exactly 32000 a second of that clock too, or samples must be dropped or repeated.
- The sound generator (`SNDGetNextSample`, with `RSDGetSample`) cannot run in the line interrupt:
  it is flash code, it divides, and it belongs to core 0's state. It stays in the PWM interrupt on
  core 0, and **the PWM is retuned to exactly 32000 Hz: divider 25, wrap 314** (252 MHz / 25 /
  315). Both rates then come from one crystal and cannot drift; no resampling at all.
  (Found on the way: the PWM now runs at 252 MHz / 32 / 256 = 30761.7 Hz while
  `SNDGetSampleFrequency` returns 31623, so every note is 2.7 % flat today. With the retuned PWM
  it returns 32000 and is right.)
- Between the cores: a queue of 16 samples in the structure, one writer (`hda_push`, core 0), one
  reader (core 1), byte indices, no lock. If it is empty the reader repeats the last sample (the
  sink's stream never stops) and then waits until 4 are queued, so that one break makes room for
  the lateness that caused it. If it is full the writer drops the sample.
- `model.py`, 20 seconds each: locked and on time: no break, 3 to 5 queued. Interrupt served up to
  5 lines (160 us) late at random: no break. Up to 10 lines late: 1 break, then none. Six stalls of
  50 ms (a flash block being written, which stops the sound anyway): 6 breaks, one each, and 12
  without the waiting rule. Not locked, for comparison: the PWM as it is now would break the
  stream about 300 times a second; the nearest setting with 256 levels (divider 30.75, 32012.2
  Hz) loses 12 samples a second.

## 4. Measurements (bench clocks; the board adds about 5 % in main RAM)

`hda_line`, the longest over the frame numbers that differ (0-41, 100, 190, 191) and six states
of the queue, set by hand (`test.py`, last table):

| Line | Assembler | C (-O2) |
|---|---|---|
| audio, 1 sample (56 of 63 lines) | 481 | 784 |
| audio, 2 samples (4 of 63) | **589** | 935 |
| clock regeneration (2 of 63) | 389 | 679 |
| InfoFrame (1 of 63) | 399 | 687 |
| mean | 479 | 780 |
| no island (DVI mode) | 0 | 0 |

The assembler routine is the choice: 350 clocks less on the longest line and 384 bytes less
code. Variants (assembler, longest line / mean / bytes of code + structure): ECC by a 16 byte
table 713 / 542 / 636 + 600 (124 clocks for 128 bytes: not worth it); stereo queue 586 / 477 /
520 + 872; validity bits set 593 / 481 / 528 + 840.

Where the 589 go (profile of a line with two samples): entry, schedule and header 42, the two
subpackets 164, sorting their bits by lane 50, lane 0's words about 125, the 32 words of lanes 1
and 2 about 208. So two thirds is the 48 table lookups and stores, at about 7 clocks a word.

Bytes (the recommended build: mono queue, 256 byte ECC table):

| What | Bytes | Where |
|---|---|---|
| `hda_line` (code and literals) | 524 | RAM (runs in the DVI interrupt) |
| structure `hda`: island buffers 280, ECC table 256, lane tables 160, fixed packets and headers 56, channel status 40, queue 32, state 16 | 840 | RAM (the DMA reads the buffers; the rest is read every line) |
| video preamble and guard band words | 44 | RAM (the DMA reads them) |
| scanline DMA lists, section 5: 14 blocks x 16 bytes x 4 lists | 896 | RAM |
| **total** | **2304** | of the 2.5 KB aimed at |
| `hda_init`, `hda_null` | 1237 | flash (once) |
| stack in the interrupt | 40 | core 1's stack |

Two ways to less RAM if needed: change PicoDVI's own list structure instead of adding lists
beside it (then +384 instead of 896, but PicoDVI's source is patched), or keep two lists instead
of four and patch them at the four vertical state changes and for a late line (448, more code).

Nothing can go to flash but the setup: there is no "vertical blank work". The packets are
needed on every line, the tables are read on every line, and the interrupt must not touch flash.

Packets a line, decided by cost: one packet on every line is the cheapest worst case. Two
packets a line (audio + a second that is null or ACR/InfoFrame) costs 192 bytes more buffer, 576
bytes of ready packets, and its longest line is no shorter (a 48 word copy on the lines that
change the second packet). A packet every second or third line needs 3 or 4 samples a packet:
256 entry tables (1 KB) and a longer longest line. Audio only in the vertical blank would leave
the 640x480 lines alone, but 480 lines without samples is more than a sink's buffer can be
expected to bridge.

One sample more than lines in a cycle means some line must make two subpackets. If 80 clocks
matter later: keep the ACR's 32 lane words ready (128 bytes) so that its line is a copy with
time to make two subpackets ahead; the longest line then is about 510. Not built.

## 5. Integration plan (nothing of this is done)

### PicoDVI's lists and interrupt

Now (dvi_timing.c): a line is one list of control blocks a lane, which the lane's control
channel feeds to its data channel block by block. Lane 0: front porch (8 words, ring-repeating
one word of `dvi_ctrl_syms`), sync (48), back porch (24, its end raises the interrupt), active
(320: the TMDS buffer, or a ring word in the vertical blank). Lanes 1 and 2: blank (80), active
(320). Four lists: vertical blank with and without vsync, active, error (red line).

With audio (`dmalist.py` is this table as tested data):

| Lane 0 | Words | Source |
|---|---|---|
| front porch | 8 | ring: control, hsync high (as now) |
| island | 18 | `hda.isl0` |
| rest of sync | 30 | ring: control, hsync low |
| back porch | 23 | ring: control, hsync high |
| video guard | 1 | ring: guard band word (vertical blank: control). **Its end raises the interrupt**: the same moment as now |
| active | 320 | as now |

| Lanes 1, 2 | Words | Source |
|---|---|---|
| island | 26 | `hda.isl12[lane - 1]` (starts with the line: control, preamble, guard, packet, guard) |
| control | 49 | ring: control 00 |
| video lead | 5 | 4 words of preamble + guard band, a constant of 20 bytes a lane (vertical blank: ring, control) |
| active | 320 | as now |

So every line reads the same three island buffers; only the last blocks differ between the
lists, as now. 6 + 4 + 4 blocks instead of 4 + 2 + 2.

The interrupt: nothing changes in its timing. It still comes when lane 0's last blanking block
ends, still waits until all three data channels have loaded their 320 word block, still points
the three control channels at the next line's list (the same three `dma_channel_configure`
calls), and still updates three read addresses on an active line (block 5, 3, 3 instead of 3, 1,
1). The control channels reload their data channel 14 times a line instead of 8, which costs no
processor time; the blocks of 1 and 5 words are as short as those pico_lib runs on the same
chip. Added to the interrupt: one call, `hda_line(&hda, state of the next line is not SYNC)`,
after the lists are loaded: **about 600 -> 1200 clocks on the longest line, 1080 on average**.

The island is built in the interrupt of line k for line k + 1. Line k's island was sent 108
pixels before that interrupt, and line k + 1's is read 6240 clocks after it at the earliest, so
one set of buffers is enough and nothing is written while the DMA reads it. It cannot be built in
core 1's loop: the loop makes no lines in the vertical blank, makes one line for two in the 320
modes, and its lines wait in a queue of three.

How to do it without patching PicoDVI (which the firmware keeps unchanged): a new file with its
own four lists (structure with 6, 4, 4 blocks; setup functions after `dvi_setup_scanline_for_*`)
and its own interrupt handler after PicoDVI's `dvi_dma_irq_handler` (BSD-3, say so), registered
by core 1 in place of `dvi_register_irqs_this_core`. `dvi_init` and `dvi_start` stay: the first
line goes out from PicoDVI's own list, then the new handler takes over. PicoDVI's handler (1436
bytes of RAM in today's build) is then not linked, and the new one takes its place, so the
handler itself costs about nothing. With audio switched off the same handler loads PicoDVI's
own lists (`inst->dma_list_*`, which `dvi_init` still builds) and does not call `hda_line`: that
is plain DVI, bit for bit as now.

### The line budgets (no slack: the longest line counts)

Take 589 x 1.05 = **620 clocks off every line**, 1125 off a pair of lines (589 + 481, a pair
never has two long ones).

- **Mode 7** (text kernel 5574 worst on the board + interrupt 600): 6174 -> about 6800 of 8000. Fits.
- **Mode 8**: `L8C_LIMIT` 6700 -> 6080 (taking the 1300 it leaves now as what loop and interrupt need). A text line (4610 + 285) then has 1185 clocks for objects
  instead of 1805: about three objects fewer on a line. This is the mode that pays.
- **Mode 9** (two physical lines a picture line): `LAYC_LOOP` 1300 -> 2430, so `LAYC_BUDGET`
  9900 -> 8823 (11 % less). The same constants are in the emulator's reference
  (`H8_COST9_*`, `H8_COST8_*`): they are rules, so they should not depend on a switch. Decide
  once whether the rules assume audio.
- **320x240**: 4100 of 16000 now; no question.
- Vertical blank: the frame setups lose 45 x 620 = 27900 of 360000 clocks. Mode 7's is 29000 +
  the font; check modes 8 and 9 on the board (`dviMaxClocks` does not cover the setup).
- While flash is written (`DVIHold`) the interrupt goes on: `hda_line` and its data are in RAM,
  core 0 is stopped, the queue runs empty and the last sample is held.

### Sound

- `sound.cpp`: divider 25, wrap 314; `SNDGetSampleFrequency` returns 32000; the handler does
  `s = SNDGetNextSample(); pwm_set_gpio_level(AUDIO_PIN, 158 + ((s * 315) >> 8)); hda_push(&hda, s << 8);`
  (1..314 of 315 for -127..127: the PWM output keeps its loudness and gains a little resolution).
  The handler stays on core 0 and may stay in flash. 4 % more interrupts than now.
- 8 bit mono becomes 16 bit on both channels; the queue is 16 bit already, and `HDA_STEREO`
  makes it left/right if the generator ever is.

### Order of work

1. `sound.cpp` alone (32000 Hz, PWM levels): audible check of pitch, nothing else changes.
2. Lists and handler with audio off: must be the picture as now (redcount, all modes).
3. Islands on, no budget changes: modes 7 and 320x240. Then the budgets, modes 8 and 9, emulator.
4. A stored setting for DVI-only monitors (below), default to be decided.

### Risks

- **DVI-only sinks** (a DVI monitor on an adapter, some old panels): TERC4 and guard band symbols
  are not control symbols, so such a sink takes the island for pixels in the blanking: a shifted
  or lost picture. The firmware cannot tell (it does not read the EDID): there must be a switch,
  and a way to reach it blind.
- **The capture dongle**: these often resample everything to 48 kHz and some accept only 48 kHz
  from the source. 32 kHz is one of the three rates every HDMI sink with audio must take, but a
  dongle is not a certified sink. If it stays silent while a monitor plays, that is the reason,
  not the packets. 48 kHz from this design would need N 6144, 32 samples every 21 lines, three
  samples in some packets (bigger tables; my estimate is 800 clocks on the longest line) and a sound
  generator running half as often again: a redesign, not a constant.
- **Sinks that are strict about N/CTS**: both are exact here and the sample count is exact, by one
  crystal. Sinks that want an ACR before they unmute get one within a millisecond.
- **The uncertain points of section 1** (D3, validity bit, InfoFrame fields, AVI range): each is
  one constant; try them in that order if a sink shows the picture but stays silent.
- **Televisions** may treat 640x480 with an AVI InfoFrame differently from the DVI signal they
  get now (overscan, range, sharpening). IT content and underscan are set to prevent that.
- **Time**: modes 8 and 9 lose the clocks listed above; the 5 % for the board is an estimate
  taken from the lab's README, not measured for this code.
- **Core 1's stack** (0x3C0 bytes in scratch X): 40 bytes deeper in the interrupt.
- The handler is a copy of PicoDVI's: a later PicoDVI update does not reach it.

### Testing on the board (HDMI capture dongle attached)

1. Picture: `tools/redcount.sh` in modes 7, 8, 9 and 320x240, as for any timing change; a late
   line is red. Put `dviMaxClocks` and `hda.under` / `hda.over` where the 6502 can read them.
2. Does the dongle see audio at all: `arecord -l`, then
   `ffmpeg -f alsa -i hw:N,0 -t 10 /path/out.wav` while a note plays (SOUND 0, 440 Hz).
3. Rate and pitch: the dominant frequency of the recording (ffmpeg `-af astats`, or an FFT) must
   be the note's within 0.1 %; the same note measured on the PWM pin must agree.
4. Glitches: record a steady tone for a minute; a repeated or lost sample is a phase step. Count
   them (period to period) and compare with `hda.under` / `hda.over`, which must stay 0 after the
   start except across flash writes.
5. A long silence must be digital silence (all samples equal), not noise: that checks parity and
   ECC, because sinks mute or drop packets that fail.
6. The real monitor: picture as before, sound from its speakers or headphone jack, its
   information display says 640x480 60 Hz. Then the same with audio switched off.
7. Mode changes and flash writes while a tone plays: the sound may stop, the picture must not.

## 6. In the firmware (built from this plan; bench tested, not on a board)

`core/firmware/sources/hardware/hdmi/`: `hda.h`, `hda_offsets.h`, `hda_kernel.S`, `hda.c` (the files
of this directory; `hda_line_c` only with `HDA_BENCH`), `hda_lists.c/.h` (the four lists of section
5, no SDK in them, so `test.py` runs `hda_lists_build` in the bench), `hdmi_sound.c/.h` (the
handler, the switch). Sound group (8), function 10: parameter 0 = 1 on, 0 off, other values leave
it; returns the setting, and for testing the queue's `under` (parameters 1, 2) and `over` (3, 4)
and, in a `HIRES_STATS` build, the handler's longest time in clocks (5, 6). Off after a start;
nothing is stored.

Where it differs from section 5:

- **Off is PicoDVI's own handler**, not the new one loading PicoDVI's lists: both are linked, and
  core 1 exchanges them in the vertical blank by writing the DMA interrupt's word of the vector
  table (in RAM; one store, interrupts off). Both work on the same `struct dvi_inst`, so either
  takes over at any line. Cost: the new handler is 1412 bytes of RAM beside PicoDVI's 1436, where
  the plan had one handler ("costs about nothing"). RAM in all: 3907 bytes (handler 1412, lists
  896, structure 840, `hda_line` 524, switch 104, preamble and guard words 44, the rest
  variables), about 4.7 KB of main RAM left.
- The lists' control words and FIFO addresses are **copied from PicoDVI's lists** (the block of
  the same kind), not made again with the SDK's functions: the channels are set up as PicoDVI
  sets them whatever it does there, and the bench can check them.
- The queue is filled only while the sound is on (`hdmiSoundOn`), and is emptied at the switch.
- Stack in the interrupt: 120 bytes with the exception frame (handler 48, `hda_line` 40) for 88
  with PicoDVI's handler: 32 deeper, not 40.
- The budgets of modes 8 and 9 **follow the switch** (the rules are told at the frame start:
  `LAY8Frame`/`LAYFrame`, and `hdmiSound` in the reference renderer's state), where the plan asked
  to decide once.
- PWM: divider 25, wrap 314, level 158 + (sample x 315 >> 8): 1..314 of 315 for -127..127, as
  planned. The duty cycle swings as far as before (0.3 %..99.7 % for 0.4 %..99.6 %), so the
  loudness is the same; the 255 sample values land on 255 of the 315 levels with steps of 1 or 2
  counts (at most one count of 315 off the straight line), so nothing is gained in resolution
  while the generator makes 8 bits. `SNDGetSampleFrequency` returns 32000, which is now true
  (it said 31623 while the PWM ran at 30762): notes are 2.8 % higher than before, and right.
- Not done: a stored setting (order of work, 4): the switch is the API function only.
- Mode 9: the rule with LOOP 2430 leaves the same room as without sound, but that rule counts
  less than some lines take (`../design/DESIGN.md` 5), and with the smaller budget more lines
  fill up: by the bench estimate 114 of 76800 random lines come out over 16000 (10 without
  sound). The constants are the plan's; a reserve is the user's decision after the board.
