/*
 * test.c - checks the reference renderer's rules and renders sample scenes to PNG.
 *   gcc -O2 -Wall -std=c99 ref.c test.c -lz -lm -o test && ./test
 * All art is generated here. Font: the firmware's (font_test.h).
 */
#define _DEFAULT_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <zlib.h>
#include "ref.h"
#include "font_test.h"

static uint8_t CPU[65536], GFX[H8_GFX_SIZE], VRAM[H8_VRAM_SIZE];
static H8Mem M = { CPU, GFX, VRAM };
static uint8_t PAL[256][3];
static int fails = 0, checks = 0;

#define CHECK(c, ...) do { checks++;if (!(c)) { fails++;printf("FAIL %s:%d: ", __FILE__, __LINE__);printf(__VA_ARGS__);printf("\n"); } } while (0)

static uint8_t firmFont(uint8_t code, int line) {        /* as RSCHiresFontByte */
    int c = code & 0x7F;
    uint8_t b = c >= 32 ? test_font[(c - 32) * 8 + line] : 0;
    return code >= 0xA0 ? b ^ 0xFF : b;
}

static void w16(uint32_t a, int v) { CPU[a & 0xFFFF] = v & 255;CPU[(a + 1) & 0xFFFF] = (v >> 8) & 255; }
static void wfar(uint32_t a, uint32_t far) { CPU[a] = far & 255;CPU[a + 1] = (far >> 8) & 255;CPU[a + 2] = (far >> 16) & 15; }
static void farW(uint32_t far, uint8_t v) {
    if (far < 0x10000) CPU[far] = v;
    else if (far < 0x18000) GFX[far - 0x10000] = v;
    else if (far >= 0x20000 && far - 0x20000 < H8_VRAM_SIZE) VRAM[far - 0x20000] = v;
}

#define REGS 0x3F00
#define OBJT 0x4000
static uint32_t LA(int l) { return REGS + H8R_LAYER + l * H8_LAYERSIZE; }

static void obj(int i, int x, int y, uint32_t map, int w, int h, int flags, int colour, int paper, int set) {
    uint32_t e = OBJT + i * H8_OBJSIZE;
    w16(e + H8O_X, x);w16(e + H8O_Y, y);wfar(e + H8O_MAP, map);
    CPU[e + H8O_W] = w;CPU[e + H8O_H] = h;CPU[e + H8O_FLAGS] = flags;
    CPU[e + H8O_COLOUR] = colour;CPU[e + H8O_PAPER] = paper;CPU[e + H8O_SET] = set;CPU[e + H8O_STRIDE] = 0;
}

static void palette(void) {
    static const uint8_t c64[16][3] = {
        {0,0,0},{255,255,255},{136,0,0},{170,255,238},{204,68,204},{0,204,85},{0,0,170},{238,238,119},
        {221,136,85},{102,68,0},{255,119,119},{51,51,51},{119,119,119},{170,255,102},{0,136,255},{187,187,187}};
    memcpy(PAL, c64, sizeof(c64));
    for (int i = 0;i < 16;i++) {
        double t = i / 15.0;
        PAL[16 + i][0] = PAL[16 + i][1] = PAL[16 + i][2] = 255 * t;                                   /* grey */
        PAL[32 + i][0] = 60 + 195 * t;PAL[32 + i][1] = 20 + 120 * t * t;PAL[32 + i][2] = 30 + 60 * t;   /* red */
        PAL[48 + i][0] = 20 + 80 * t * t;PAL[48 + i][1] = 60 + 195 * t;PAL[48 + i][2] = 40 + 90 * t;    /* green */
        PAL[64 + i][0] = 30 + 90 * t * t;PAL[64 + i][1] = 50 + 150 * t;PAL[64 + i][2] = 90 + 165 * t;   /* blue */
        PAL[80 + i][0] = 90 + 165 * t;PAL[80 + i][1] = 60 + 170 * t;PAL[80 + i][2] = 10 + 80 * t * t;  /* gold */
        PAL[96 + i][0] = 70 + 50 * t;PAL[96 + i][1] = 90 + 70 * t;PAL[96 + i][2] = 150 + 60 * t;      /* far hills */
        PAL[112 + i][0] = 40 + 60 * t;PAL[112 + i][1] = 55 + 60 * t;PAL[112 + i][2] = 75 + 50 * t;    /* mountains */
        PAL[128 + i][0] = 20 + 90 * t;PAL[128 + i][1] = 70 + 150 * t;PAL[128 + i][2] = 20 + 50 * t;   /* grass */
        PAL[144 + i][0] = 40 + 120 * t;PAL[144 + i][1] = 25 + 70 * t;PAL[144 + i][2] = 10 + 30 * t;   /* bark */
        PAL[160 + i][0] = 40 + 60 * t;PAL[160 + i][1] = 20 + 30 * t;PAL[160 + i][2] = 60 + 120 * t;   /* panel */
        PAL[176 + i][0] = 150 + 105 * t;PAL[176 + i][1] = 160 + 95 * t;PAL[176 + i][2] = 190 + 65 * t;/* clouds */
    }
    for (int i = 192;i < 256;i++) { PAL[i][0] = i;PAL[i][1] = 255 - i;PAL[i][2] = (i * 3) & 255; }
}

static void reset(int mode) {
    memset(CPU, 0, sizeof(CPU));memset(GFX, 0, sizeof(GFX));memset(VRAM, 0, sizeof(VRAM));
    palette();
    CPU[REGS + H8R_MODE] = mode;
    w16(REGS + H8R_OBJTAB, OBJT);
    CPU[REGS + H8R_PALETTE + 2] = 0xFF;
    w16(REGS + H8R_SPLIT, 480);
    w16(REGS + H8R_IRQLINE, 0xFFFF);
}

static void writePNG(const char *name, const uint8_t *rgb, int w, int h, int scale) {
    int W = w * scale, H = h * scale;
    size_t rawLen = (size_t)(W * 3 + 1) * H;
    uint8_t *raw = malloc(rawLen);
    for (int y = 0;y < H;y++) {
        uint8_t *r = raw + (size_t)y * (W * 3 + 1);
        r[0] = 0;
        for (int x = 0;x < W;x++) memcpy(r + 1 + 3 * x, rgb + 3 * ((size_t)(y / scale) * w + x / scale), 3);
    }
    uLongf zLen = compressBound(rawLen);
    uint8_t *z = malloc(zLen);
    compress2(z, &zLen, raw, rawLen, 9);
    FILE *f = fopen(name, "wb");
    static const uint8_t sig[8] = {137,80,78,71,13,10,26,10};
    fwrite(sig, 1, 8, f);
    uint8_t ihdr[13] = { W >> 24, W >> 16, W >> 8, W, H >> 24, H >> 16, H >> 8, H, 8, 2, 0, 0, 0 };
    const char *types[3] = { "IHDR", "IDAT", "IEND" };
    const uint8_t *data[3] = { ihdr, z, NULL };
    uLong lens[3] = { 13, zLen, 0 };
    for (int k = 0;k < 3;k++) {
        uint8_t hd[8] = { lens[k] >> 24, lens[k] >> 16, lens[k] >> 8, lens[k], 0, 0, 0, 0 };
        memcpy(hd + 4, types[k], 4);
        fwrite(hd, 1, 8, f);
        if (lens[k]) fwrite(data[k], 1, lens[k], f);
        uLong crc = crc32(0, hd + 4, 4);
        if (lens[k]) crc = crc32(crc, data[k], lens[k]);
        uint8_t c[4] = { crc >> 24, crc >> 16, crc >> 8, crc };
        fwrite(c, 1, 4, f);
    }
    fclose(f);free(raw);free(z);
    printf("  wrote %s (%dx%d)\n", name, W, H);
}

static H8State S;
static uint8_t FRAME[640 * 480 * 3], IDX[480][640];
static int lineDrawn[480], lineDropped[480], lineBudget[480], lineUsed[480];

static void frame(void) {
    h8FrameStart(&S, &M, REGS, (const uint8_t (*)[3])PAL);
    for (int y = 0;y < S.height;y++) {
        h8Line(&S, &M, y, FRAME + (size_t)y * S.width * 3, IDX[y]);
        lineDrawn[y] = S.lastDrawn;lineDropped[y] = S.lastDropped;lineBudget[y] = S.lastBudget;lineUsed[y] = S.lastUsed;
    }
}

/* ---- Art ---------------------------------------------------------------------------------- */

static void put4(uint32_t base, int glyph, int x, int y, int n) {   /* 4bpp 8x8 glyph pixel */
    uint32_t a = base + glyph * 32 + y * 4 + x / 2;
    uint8_t v = h8Far(&M, a);
    farW(a, (x & 1) ? (v & 0xF0) | n : (v & 0x0F) | (n << 4));
}

static void artBall(uint32_t base, int g) {               /* 16x16 shaded ball: glyphs g..g+3 */
    for (int y = 0;y < 16;y++) for (int x = 0;x < 16;x++) {
        double dx = x - 7.5, dy = y - 7.5, r = sqrt(dx * dx + dy * dy);
        int n = 0;
        if (r < 7.6) {
            n = 15 - (int)(hypot(x - 5.0, y - 4.5) * 1.25);
            if (n < 1) n = 1;
            if (r > 6.8) n = 2;
        }
        put4(base, g + (y >> 3) * 2 + (x >> 3), x & 7, y & 7, n);
    }
}

static void artShip(uint32_t base, int g) {               /* 24x16 rocket: glyphs g..g+5 */
    for (int y = 0;y < 16;y++) for (int x = 0;x < 24;x++) {
        double cy = fabs(y - 7.5), half = x < 18 ? 4.5 : 4.5 * (24 - x) / 6.0;
        int n = 0;
        if (x >= 2 && cy < half) n = 12 - (int)(cy * 1.6);
        if (x >= 2 && x < 8 && cy >= half && cy < 4.5 + (8 - x) * 0.6) n = 3;
        if (x >= 13 && x <= 16 && cy < 1.6) n = 15;
        if (x < 2 && cy < 2.5) n = 6 + (y & 1) * 3;
        put4(base, g + (y >> 3) * 3 + (x >> 3), x & 7, y & 7, n);
    }
}

/* Cut a picture (nibbles, or bytes if bpp8) into tiles of ts with dedup; map cells 2 bytes. */
static int cutTiles(const uint8_t *pic, int w, int h, int ts, int bpp8, uint32_t tset, int first,
                    uint32_t map, int mapWl, int bank) {
    int n = first, tb = bpp8 ? ts * ts : ts * ts / 2;
    uint8_t t[256];
    for (int r = 0;r < h / ts;r++) for (int c = 0;c < w / ts;c++) {
        for (int y = 0;y < ts;y++) for (int x = 0;x < ts;x++) {
            uint8_t p = pic[(r * ts + y) * w + c * ts + x];
            if (bpp8) t[y * ts + x] = p;
            else if (x & 1) t[(y * ts + x) / 2] |= p; else t[(y * ts + x) / 2] = p << 4;
        }
        int found = -1;
        for (int k = first;k < n && found < 0;k++) {
            int same = 1;
            for (int i = 0;i < tb && same;i++) if (h8Far(&M, tset + k * tb + i) != t[i]) same = 0;
            if (same) found = k;
        }
        if (found < 0) { found = n++;for (int i = 0;i < tb;i++) farW(tset + found * tb + i, t[i]); }
        uint16_t cell = found | (bank << 10);
        uint32_t ca = map + 2 * ((r << mapWl) + c);
        farW(ca, cell & 255);farW(ca + 1, cell >> 8);
    }
    return n;
}

static void text8(uint32_t map, uint32_t cmap, int col, int row, const char *t, int attr) {
    for (int i = 0;t[i];i++) { farW(map + row * 80 + col + i, (uint8_t)t[i]);if (cmap) farW(cmap + row * 80 + col + i, attr); }
}

static void textBase(void) {                              /* mode 8 layer 0 in graphics RAM */
    CPU[LA(0) + H8L_TYPE] = H8T_TEXT;CPU[LA(0) + H8L_SET] = H8_SET_FIRM;
    wfar(LA(0) + H8L_MAP, 0x20000);wfar(LA(0) + H8L_AUX, 0x21300);
    for (int i = 0;i < 4800;i++) { VRAM[i] = ' ';VRAM[0x1300 + i] = 0x0B; }
}

/* ---- Unit tests ---------------------------------------------------------------------------- */

static void unitTests(void) {
    printf("unit tests\n");
    reset(8);
    CPU[0x1234] = 1;GFX[0x0010] = 2;VRAM[0] = 3;VRAM[76799] = 4;
    CHECK(h8Far(&M, 0x01234) == 1 && h8Far(&M, 0x10010) == 2 && h8Far(&M, 0x20000) == 3 && h8Far(&M, 0x32BFF) == 4, "far");
    CHECK(h8Far(&M, 0x18000) == 0 && h8Far(&M, 0x32C00) == 0 && h8Far(&M, 0x40000) == 0, "far outside");
    CHECK(h8FarAdd(0xFFFF, 2) == 1 && h8FarAdd(0x1FFFF, 2) == 0x20001, "far add");

    /* FLIP: latched at the first frame, then only with FLIP; $80 = every frame */
    reset(8);textBase();
    CPU[0x5000] = 'A';
    obj(0, 100, 100, 0x5000, 1, 1, 0, 1, 0, H8_SET_FIRM);CPU[REGS + H8R_OBJCOUNT] = 1;
    h8Init(&S, firmFont);frame();
    CHECK(S.obj[0].x == 100, "first frame latches");
    w16(OBJT + H8O_X, 200);CPU[LA(0) + H8L_BASE] = 16;frame();
    CHECK(S.obj[0].x == 100 && IDX[0][0] == 0, "no FLIP: nothing changes");
    CPU[REGS + H8R_FLIP] = 1;frame();
    CHECK(S.obj[0].x == 200 && IDX[0][0] == 16 && CPU[REGS + H8R_FLIP] == 0, "FLIP: all at once, then 0");
    CPU[REGS + H8R_FLIP] = 0x80;w16(OBJT + H8O_X, 300);frame();
    CHECK(S.obj[0].x == 300 && CPU[REGS + H8R_FLIP] == 0x80, "FLIP $80");

    /* Priority, transparency, clipping (mode 8) */
    reset(8);textBase();
    for (int l = 0;l < 8;l++) { CPU[0x6000 + 0xDB * 8 + l] = 0xFF;CPU[0x6000 + 'B' * 8 + l] = 0x81; }
    CPU[0x5000] = 0xDB;CPU[0x5001] = 'B';
    int set = 0x6000 >> 11;
    obj(0, 10, 10, 0x5000, 1, 1, 0, 2, 0, set);
    obj(1, 14, 10, 0x5000, 1, 1, 0, 5, 0, set);
    obj(2, 100, 10, 0x5001, 1, 1, 0, 7, 0, set);
    obj(3, 120, 10, 0x5001, 1, 1, H8F_OPAQUE, 7, 9, set);
    obj(4, -5, 30, 0x5001, 1, 1, 0, 7, 0, set);
    obj(5, 636, 30, 0x5001, 1, 1, 0, 7, 0, set);
    CPU[REGS + H8R_OBJCOUNT] = 6;
    h8Init(&S, firmFont);frame();
    CHECK(IDX[10][14] == 2 && IDX[10][17] == 2 && IDX[10][18] == 5, "object 0 on top");
    CHECK(IDX[10][100] == 7 && IDX[10][101] == 0 && IDX[10][107] == 7, "transparent 1bpp");
    CHECK(IDX[10][120] == 7 && IDX[10][121] == 9, "opaque 1bpp");
    CHECK(IDX[30][0] == 0 && IDX[30][2] == 7 && IDX[30][3] == 0, "clipped left");
    CHECK(IDX[30][636] == 7 && IDX[30][637] == 0, "clipped right");

    /* Flips of a 2x2 4bpp object */
    reset(8);textBase();
    for (int g = 0;g < 4;g++) for (int i = 0;i < 32;i++) GFX[g * 32 + i] = (uint8_t)((g + 1) * 0x11);
    GFX[0] = 0xF1;
    CPU[0x5000] = 0;CPU[0x5001] = 1;CPU[0x5002] = 2;CPU[0x5003] = 3;
    obj(0, 40, 40, 0x5000, 2, 2, 1, 32, 0, 0x20);
    obj(1, 100, 40, 0x5000, 2, 2, 1 | H8F_FLIPX | H8F_FLIPY, 32, 0, 0x20);
    CPU[REGS + H8R_OBJCOUNT] = 2;
    h8Init(&S, firmFont);frame();
    CHECK(IDX[40][40] == 47 && IDX[40][41] == 33 && IDX[40][48] == 34 && IDX[48][40] == 35, "4bpp cells");
    CHECK(IDX[55][115] == 47 && IDX[55][100] == 34 && IDX[47][100] == 36, "flip X and Y");
    /* Mode 8 has 1bpp and transparent 4bpp objects only; 4bpp colours wrap at 256 */
    obj(0, 40, 40, 0x5000, 2, 2, 1 | H8F_OPAQUE, 32, 0, 0x20);
    obj(1, 100, 40, 0x5000, 2, 2, 2, 32, 0, 0x20);
    obj(2, 200, 40, 0x5000, 2, 2, 1, 250, 0, 0x20);
    CPU[REGS + H8R_OBJCOUNT] = 3;CPU[REGS + H8R_FLIP] = 1;
    frame();
    CHECK(IDX[40][41] == 0 && IDX[40][101] == 0 && lineDrawn[40] == 1, "mode 8: no opaque 4bpp, no 8bpp objects");
    CHECK(IDX[40][200] == 9 && IDX[40][201] == 251, "4bpp colours wrap");

    /* The accounting rule, exactly */
    reset(8);textBase();
    CPU[0x5000] = 'O';CPU[0x5001] = 'K';
    for (int i = 0;i < 12;i++) obj(i, 20 + 50 * i, 200, 0x5000, 2, 1, 0, 1 + i % 15, 0, H8_SET_FIRM);
    CPU[REGS + H8R_OBJCOUNT] = 12;
    h8Init(&S, firmFont);frame();
    {
        int budget = H8_BUDGET8 - H8_COST8_TEXT - 12 * H8_COST8_CAND;
        int cost = H8_COST8_OBJ + 2 * H8_COST8_C1, k = budget / cost;
        CHECK(lineDrawn[200] == k && lineDropped[200] == 12 - k, "budget: %d drawn, %d dropped, want %d", lineDrawn[200], lineDropped[200], k);
        int painted = 0;for (int x = 20 + 50 * k;x < 640;x++) if (IDX[203][x] != 0 && IDX[203][x] != 11) painted++;
        CHECK(painted == 0, "dropped objects are not painted");
        printf("  mode 8 text line with 12 objects of 2 cells: budget %d, %d clocks each, %d drawn\n", budget, cost, k);
    }
    frame();
    CHECK(CPU[REGS + H8R_STATUS] == H8S_LINE && CPU[REGS + H8R_DROPLINES] == 8 &&
          CPU[REGS + H8R_DROPMIN] == (H8_BUDGET8 - H8_COST8_TEXT - 12 * H8_COST8_CAND) / (H8_COST8_OBJ + 2 * H8_COST8_C1),
          "status %02X lines %d min %d", CPU[REGS + H8R_STATUS], CPU[REGS + H8R_DROPLINES], CPU[REGS + H8R_DROPMIN]);

    /* The same with sound over HDMI: the line has 620 clocks less (H8_LIMIT8_SOUND), so fewer fit */
    h8Init(&S, firmFont);S.hdmiSound = 1;frame();
    {
        int budget = H8_BUDGET8_SOUND - H8_COST8_TEXT - 12 * H8_COST8_CAND;
        int cost = H8_COST8_OBJ + 2 * H8_COST8_C1, k = budget / cost;
        CHECK(H8_BUDGET8 - H8_BUDGET8_SOUND == 620 && lineBudget[200] == budget && lineBudget[100] == H8_BUDGET8_SOUND - H8_COST8_TEXT,
              "sound over HDMI, mode 8: budget %d want %d", lineBudget[200], budget);
        CHECK(lineDrawn[200] == k && lineDropped[200] == 12 - k, "sound over HDMI, mode 8: %d drawn, %d dropped, want %d", lineDrawn[200], lineDropped[200], k);
        printf("  the same with sound over HDMI: budget %d, %d drawn\n", budget, k);
        S.hdmiSound = 0;frame();                               /* off again: the next frame has the time back */
        CHECK(lineBudget[200] == H8_BUDGET8 - H8_COST8_TEXT - 12 * H8_COST8_CAND, "sound over HDMI off again: budget %d", lineBudget[200]);
    }

    /* Pool full */
    reset(8);textBase();CPU[0x5000] = '*';
    for (int i = 0;i < 128;i++) obj(i, (i * 5) % 600, 0, 0x5000, 1, 60, 0, 1, 0, H8_SET_FIRM);  /* 60 bands each */
    CPU[REGS + H8R_OBJCOUNT] = 130;
    h8Init(&S, firmFont);frame();frame();
    {   int k = (H8_BUDGET8 - H8_COST8_TEXT - 12 * H8_COST8_CAND) / (H8_COST8_OBJ + H8_COST8_C1);   /* of the 12 listed */
        if (k > 12) k = 12;
        CHECK(CPU[REGS + H8R_STATUS] == (H8S_POOL | H8S_COUNT | (k < 12 ? H8S_LINE : 0)) && CPU[REGS + H8R_DROPMIN] == k && lineDrawn[0] == k,
              "pool: status %02X min %d drawn %d", CPU[REGS + H8R_STATUS], CPU[REGS + H8R_DROPMIN], lineDrawn[0]);
    }
    /* Opaque 1bpp cells are cheaper than transparent ones; no text: a line of colour 0, more time */
    reset(8);textBase();
    CPU[0x5000] = 'O';CPU[0x5001] = 'K';
    for (int i = 0;i < 12;i++) obj(i, 20 + 50 * i, 200, 0x5000, 2, 1, H8F_OPAQUE, 1 + i % 15, 3, H8_SET_FIRM);
    CPU[REGS + H8R_OBJCOUNT] = 12;CPU[LA(0) + H8L_TYPE] = H8T_OFF;
    h8Init(&S, firmFont);frame();
    {   int k = (H8_BUDGET8 - H8_COST8_FILL - 12 * H8_COST8_CAND) / (H8_COST8_OBJO + 2 * H8_COST8_C1O);
        if (k > 12) k = 12;
        CHECK(lineDrawn[200] == k && IDX[100][0] == 0 && IDX[200][21] != 0, "no text: %d drawn, want %d", lineDrawn[200], k);
    }

    /* Mode 8 has no copper: a list is ignored (no colour changes, no register writes, no cost) */
    reset(8);textBase();
    w16(REGS + H8R_COPPER, 0x6000);
    {   uint16_t cp = 0x6000;
        CPU[cp++] = 0x01;w16(cp, 10);cp += 2;                                   /* WAIT 10 */
        for (int i = 0;i < 10;i++) { CPU[cp++] = 0x10;CPU[cp++] = 10 * i;CPU[cp++] = 0;CPU[cp++] = 0; }  /* SET 0 */
        CPU[cp++] = 0x01;w16(cp, 20);cp += 2;CPU[cp++] = 0x40;CPU[cp++] = H8R_LAYER + H8L_BASE;CPU[cp++] = 16;
        CPU[cp++] = 0x00;
    }
    h8Init(&S, firmFont);frame();
    CHECK(FRAME[9 * 640 * 3] == FRAME[10 * 640 * 3] && FRAME[10 * 640 * 3] == FRAME[11 * 640 * 3], "mode 8: copper colours ignored");
    CHECK(IDX[19][0] == 0 && IDX[20][0] == 0 && S.live[H8R_LAYER + H8L_BASE] == 0, "mode 8: copper register writes ignored");
    CHECK(lineBudget[10] == H8_BUDGET8 - H8_COST8_TEXT, "mode 8: no copper cost");

    /* Mode 8 split and fine scroll */
    reset(8);textBase();
    for (int r = 0;r < 60;r++) VRAM[0x1300 + r * 80] = (uint8_t)(r << 4);   /* paper = row number */
    w16(LA(0) + H8L_SCROLLY, 3);
    CPU[LA(1) + H8L_TYPE] = H8T_TEXT;CPU[LA(1) + H8L_SET] = H8_SET_FIRM;wfar(LA(1) + H8L_MAP, 0x5000);
    wfar(LA(1) + H8L_AUX, 0x5400);memset(CPU + 0x5000, ' ', 480);memset(CPU + 0x5400, 0x60, 480);
    w16(REGS + H8R_SPLIT, 432);
    h8Init(&S, firmFont);frame();
    CHECK(IDX[4][0] == 0 && IDX[5][0] == 1 && IDX[431][0] == (435 >> 3) % 16 && IDX[432][0] == 6, "fine scroll 3, split at 432");

    /* Mode 9: layers, tile 0, opaque tiles, 4bpp banks, scroll table, object depth */
    reset(9);
    for (int i = 0;i < 32;i++) { VRAM[32 + i] = 0x11;VRAM[64 + i] = (i & 3) == 0 ? 0x20 : 0;VRAM[96 + i] = 0x00; }
    for (int c = 0;c < 64 * 32;c++) {                      /* maps 64 x 32 cells */
        VRAM[0x1000 + 2 * c] = 1;VRAM[0x1001 + 2 * c] = 3 << 2;  /* layer 0: tile 1, bank 3 */
        VRAM[0x3000 + 2 * c] = 2;                               /* layer 1: tile 2 */
    }
    VRAM[0x3000] = 3;                                       /* cell 0 of layer 1: tile 3 (all 0), opaque from 3 */
    for (int l = 0;l < 2;l++) {
        CPU[LA(l) + H8L_TYPE] = H8T_TILES;CPU[LA(l) + H8L_SET] = 0x40;CPU[LA(l) + H8L_SIZE] = 0x56;
    }
    wfar(LA(0) + H8L_MAP, 0x21000);wfar(LA(1) + H8L_MAP, 0x23000);
    CPU[LA(1) + H8L_FLAGS] = H8LF_TRANSP | H8LF_TABX;CPU[LA(1) + H8L_OPAQUE] = 3;CPU[LA(1) + H8L_BASE] = 96;
    wfar(LA(1) + H8L_AUX, 0x7000);
    for (int y = 0;y < 240;y++) w16(0x7000 + 2 * y, y >= 16 ? -2 : 0);
    for (int i = 0;i < 32;i++) GFX[i] = 0x55;
    CPU[0x5000] = 0;
    obj(0, 50, 50, 0x5000, 1, 1, 1 | (0 << 5), 64, 0, 0x20);
    obj(1, 60, 50, 0x5000, 1, 1, 1 | (1 << 5), 64, 0, 0x20);
    CPU[REGS + H8R_OBJCOUNT] = 2;
    h8Init(&S, firmFont);frame();
    CHECK(IDX[1][0] == 96 && IDX[1][7] == 96 && IDX[1][8] == 98 && IDX[1][9] == 0x31, "tile 3 opaque, tile 2 keyed");
    CHECK(IDX[16][2] == 98 && IDX[16][10] == 98 && IDX[16][0] == 0x31 && IDX[15][0] == 98, "scroll table: line 16 moved by 2");
    CHECK(IDX[50][50] == 98 && IDX[50][51] == 69 && IDX[50][66] == 69 && IDX[50][58] == 98, "object depth: 0 behind layer 1, 1 in front");
    {   static const int lo[4] = H8_COST9_OPAQUE, tb[4] = H8_COST9_TBASE, tt[4] = H8_COST9_TTILE;
        /* layer 0 opaque 4bpp 8x8; layer 1 transparent, scrolled by -2: 41 tiles, none empty, not counted again */
        int exp = H8_BUDGET9 - H8_COST_COPPER - lo[0] - tb[0] - 41 * tt[0] - 2 * H8_COST_CAND;
        CHECK(lineBudget[50] == exp, "mode 9 budget %d want %d", lineBudget[50], exp);
        /* with sound over HDMI: 8823 for 9900, the costs as they are */
        h8Init(&S, firmFont);S.hdmiSound = 1;frame();
        CHECK(H8_BUDGET9 == 9900 && H8_BUDGET9_SOUND == 8823 && lineBudget[50] == exp - (H8_BUDGET9 - H8_BUDGET9_SOUND),
              "sound over HDMI, mode 9: budget %d want %d", lineBudget[50], exp - (H8_BUDGET9 - H8_BUDGET9_SOUND)); }
    printf("  %d checks, %s\n", checks, fails ? "FAILED" : "all passed");
}

/* ---- Scenes -------------------------------------------------------------------------------- */

typedef struct { double x, y, dx, dy; } Mover;

static void sceneMode8(void) {
    printf("mode 8: text, a split status panel, 12 bouncing objects\n");
    reset(8);textBase();
    static const char *lines[] = {
        ": star  ( -- )  42 emit ;", ": stars  ( n -- )  0 ?do star loop ;",
        "\\ mode 8: 640x480, an 80x60 text layer + objects from one table", "variable score  0 score !",
        ": bounce  ( a -- )  dup @ negate swap ! ;", "create balls  12 16 * allot",
        ": obj-xy!  ( x y n -- )  obj >r  r@ 2 + !  r> ! ;", ": frame  ( -- )  hr-wait  move-all  hr-flip ;",
    };
    for (int r = 0;r < 54;r++) {
        char buf[100];
        snprintf(buf, sizeof buf, "%4d %s", 100 + r * 10, lines[r % 8]);
        text8(0x20000, 0x21300, 0, r, buf, (r % 8 == 2) ? 0x0D : (r % 8 == 0) ? 0x0F : 0x0E);
    }
    CPU[LA(1) + H8L_TYPE] = H8T_TEXT;CPU[LA(1) + H8L_SET] = H8_SET_FIRM;
    wfar(LA(1) + H8L_MAP, 0x5000);wfar(LA(1) + H8L_AUX, 0x5200);w16(REGS + H8R_SPLIT, 432);
    memset(CPU + 0x5000, ' ', 480);memset(CPU + 0x5200, 0x61, 480);
    for (int c = 0;c < 80;c++) { CPU[0x5000 + c] = 0xAD;CPU[0x5200 + c] = 0x6E; }
    artBall(0x10000, 0);artShip(0x10000, 4);
    for (int i = 0;i < 4;i++) CPU[0x5800 + i] = i;
    for (int i = 0;i < 6;i++) CPU[0x5810 + i] = 4 + i;
    static const char *labels[4] = { "NEO6502", "MODE 8", "640x480", "objects!" };
    for (int i = 0;i < 4;i++) memcpy(CPU + 0x5900 + 16 * i, labels[i], strlen(labels[i]));
    /* A copper list as mode 9 would take it (a gradient on colour 0): mode 8 ignores it */
    {   static const uint8_t list[] = { 0x10, 0, 0, 20,             /* SET 0 */
                                        0x20, 0, 10, 8, 52,         /* GRAD 0 in 256 lines (k = 0) */
                                        0x02, 0,                    /* SKIP 256 */
                                        0x20, 176, 18, 14, 74,      /* GRAD 0 in 176 lines */
                                        0x01, 432 & 255, 432 >> 8,  /* WAIT 432: the status panel */
                                        0x10, 0, 0, 0,  0x00 };
        memcpy(CPU + 0x6000, list, sizeof list);
    }
    w16(REGS + H8R_COPPER, 0x6000);
    Mover mv[12];
    srand(6502);
    for (int i = 0;i < 12;i++) {
        mv[i].x = 20 + rand() % 560;mv[i].y = 20 + rand() % 380;
        mv[i].dx = (rand() % 9 - 4) * 0.9 + 0.5;mv[i].dy = (rand() % 9 - 4) * 0.8 + 0.3;
    }
    CPU[REGS + H8R_OBJCOUNT] = 12;
    h8Init(&S, firmFont);
    for (int f = 0;f <= 120;f++) {
        for (int i = 0;i < 12;i++) {                    /* the 6502's part: move, bounce, write X, Y */
            int w = i < 6 ? 16 : i < 8 ? 24 : 8 * (int)strlen(labels[i - 8]);
            mv[i].x += mv[i].dx;mv[i].y += mv[i].dy;
            if (mv[i].x < -w / 2 || mv[i].x > 640 - w / 2) mv[i].dx = -mv[i].dx;
            if (mv[i].y < 0 || mv[i].y > 432 - 16) mv[i].dy = -mv[i].dy;
            int x = (int)mv[i].x, y = (int)mv[i].y;
            if (i < 6) obj(i, x, y, 0x5800, 2, 2, 1, 32 + 16 * (i % 4), 0, 0x20);
            else if (i < 8) obj(i, x, y, 0x5810, 3, 2, 1 | (mv[i].dx < 0 ? H8F_FLIPX : 0), 64, 0, 0x20);
            else obj(i, x, y, 0x5900 + 16 * (i - 8), strlen(labels[i - 8]), 1, i == 9 ? H8F_OPAQUE : 0, i == 9 ? 1 : 7, 2, H8_SET_FIRM);
        }
        char st[81];
        snprintf(st, sizeof st, " frame %3d   objects 12   status %02X   lines with drops %3d   split at line 432",
                 CPU[REGS + H8R_FRAME], CPU[REGS + H8R_STATUS], CPU[REGS + H8R_DROPLINES]);
        for (int c = 0;st[c] && c < 80;c++) { CPU[0x5000 + 160 + c] = st[c];CPU[0x5200 + 160 + c] = 0x67; }
        CPU[REGS + H8R_FLIP] = 1;
        frame();
        if (f % 60 == 0) { char name[64];snprintf(name, sizeof name, "m8_sprites_f%03d.png", f);writePNG(name, FRAME, 640, 480, 1); }
    }
}

static void sceneSplit(void) {
    printf("mode 8: two windows with a font and colours each, text objects\n");
    reset(8);textBase();
    for (int i = 0;i < 4800;i++) VRAM[0x1300 + i] = 0x01;      /* ink 1, paper 0 */
    for (int r = 0;r < 60;r += 2) text8(0x20000, 0x21300, 4, r, "The upper window: layer 0, the firmware's font, colours 0-15.", r % 4 ? 0x01 : 0x0E);
    for (int c = 0;c < 128;c++) for (int l = 0;l < 8;l++) {      /* a bold font in display memory, slot $50 */
        uint8_t b = c >= 32 ? test_font[(c - 32) * 8 + l] : 0;
        farW(0x50 * 2048 + c * 8 + l, b | (b >> 1));
    }
    /* The lower window: layer 1 from line 240, its own characters, font and 16 colours (BASE 16) */
    for (int i = 0;i < 16;i++) { PAL[16 + i][0] = (uint8_t)(40 + 12 * i);PAL[16 + i][1] = (uint8_t)(20 + 6 * i);PAL[16 + i][2] = (uint8_t)(90 - 4 * i); }
    PAL[17][0] = PAL[17][1] = 250;PAL[17][2] = 200;
    CPU[LA(1) + H8L_TYPE] = H8T_TEXT;CPU[LA(1) + H8L_SET] = 0x50;CPU[LA(1) + H8L_BASE] = 16;
    wfar(LA(1) + H8L_MAP, 0x22800);wfar(LA(1) + H8L_AUX, 0x23B00);w16(REGS + H8R_SPLIT, 240);
    for (int i = 0;i < 2400;i++) { farW(0x22800 + i, ' ');farW(0x23B00 + i, (uint8_t)(((i / 80) % 15) << 4 | 1)); }
    for (int r = 0;r < 30;r += 2) text8(0x22800, 0x23B00, 4, r, "The lower window: layer 1 from SPLIT, a bold font, colours 16-31.", (uint8_t)((r % 15) << 4 | 1));
    static const char *msg[4] = { " opaque text ", "transparent", " both windows ", " at any X " };   /* a line of text leaves time */
    for (int i = 0;i < 4;i++) {                                                 /* for 15 opaque cells, or 12 others */
        memcpy(CPU + 0x5900 + 64 * i, msg[i], strlen(msg[i]));
        obj(i, i == 1 ? -20 : 61 + 90 * i, i == 2 ? 236 : 60 + 110 * i, 0x5900 + 64 * i, strlen(msg[i]), 1, (i & 1) ? 0 : H8F_OPAQUE, i == 1 ? 7 : 1, 6, H8_SET_FIRM);
    }
    CPU[REGS + H8R_OBJCOUNT] = 4;
    h8Init(&S, firmFont);frame();
    printf("  line 64: %d drawn, %d dropped (a label of %d opaque cells: %d clocks of %d)\n", lineDrawn[64], lineDropped[64],
           (int)strlen(msg[0]), H8_COST8_OBJO + (int)strlen(msg[0]) * H8_COST8_C1O, H8_BUDGET8 - H8_COST8_TEXT - H8_COST8_CAND);
    CHECK(lineDrawn[64] == 1 && lineDrawn[172] == 1 && lineDrawn[238] == 1 && lineDrawn[392] == 1, "the labels of the sample are drawn");
    writePNG("m8_split.png", FRAME, 640, 480, 1);
}

static void sceneOverload(void) {
    printf("mode 8: overload, 40 balls of 2x2 cells on the same lines\n");
    reset(8);textBase();
    for (int r = 0;r < 60;r++) text8(0x20000, 0x21300, 0, r, "overload: 40 objects of 2x2 cells share lines 196-219; object 0 is the leftmost", 0x0B);
    artBall(0x10000, 0);for (int i = 0;i < 4;i++) CPU[0x5800 + i] = i;
    for (int i = 0;i < 40;i++) obj(i, 4 + 15 * i, 196 + (i % 3) * 4, 0x5800, 2, 2, 1, 32 + 16 * (i % 4), 0, 0x20);
    CPU[REGS + H8R_OBJCOUNT] = 40;
    h8Init(&S, firmFont);frame();
    printf("  line 210: %d drawn, %d dropped (budget %d); ", lineDrawn[210], lineDropped[210], lineBudget[210]);
    frame();
    printf("STATUS %02X, %d lines with drops, first dropped object %d\n", CPU[REGS + H8R_STATUS], CPU[REGS + H8R_DROPLINES], CPU[REGS + H8R_DROPMIN]);
    writePNG("m8_overload.png", FRAME, 640, 480, 1);
}

/* Mode 9: layer 0 opaque 4bpp 8x8 hills (scroll table: parallax by height, a wave at the
 * bottom), layer 1 transparent 8bpp 16x16 clouds, layer 2 transparent 4bpp 8x8 trees and
 * grass, 32 gems (2 of them behind the trees), a 1bpp score line, a copper sky. */
static uint8_t PIC[512 * 256];
static void sceneMode9(int fr, const char *name) {
    reset(9);
    /* Layer 0: 256 x 256 picture (32 x 32 cells), colours 96.. (far hills, bank 6), 112.. (bank 7) */
    memset(PIC, 0, sizeof PIC);
    uint8_t bankOf[32][32];memset(bankOf, 6, sizeof bankOf);
    for (int x = 0;x < 256;x++) {
        double a = 2 * M_PI * x / 256;
        int hill = 110 + 18 * sin(a * 2) + 9 * sin(a * 5 + 1), mount = 150 + 22 * sin(a * 3 + 2) + 8 * fabs(sin(a * 7));
        for (int y = hill;y < 256;y++) { int v = 5 + (y - 96) / 12;PIC[y * 256 + x] = v > 15 ? 15 : v < 5 ? 5 : v; }
        for (int y = mount;y < 256;y++) { int v = 3 + (y - 128) / 16 + ((x & 7) == ((y * 3) & 7));PIC[y * 256 + x] = v > 12 ? 12 : v; }
    }
    int n0 = cutTiles(PIC, 256, 256, 8, 0, 0x20000, 0, 0x28000, 5, 6);
    for (int r = 0;r < 32;r++) for (int c = 0;c < 32;c++) {      /* mountains: bank 7 */
        double a = 2 * M_PI * (c * 8 + 4) / 256;
        if (r * 8 + 4 >= 150 + 22 * sin(a * 3 + 2)) farW(0x28000 + 2 * (r * 32 + c) + 1, (h8Far(&M, 0x28000 + 2 * (r * 32 + c) + 1) & 3) | (7 << 2));
    }
    CPU[LA(0) + H8L_TYPE] = H8T_TILES;CPU[LA(0) + H8L_FLAGS] = H8LF_TABX;CPU[LA(0) + H8L_SET] = 0x40;
    wfar(LA(0) + H8L_MAP, 0x28000);CPU[LA(0) + H8L_SIZE] = 0x55;wfar(LA(0) + H8L_AUX, 0x7000);
    w16(LA(0) + H8L_SCROLLY, 16);
    for (int y = 0;y < 240;y++) {                                 /* parallax by line, a wave below */
        int v = y < 196 ? fr / 4 : fr / 2 + (int)(3 * sin((y + fr) * 0.4));   /* far: slow; a wave below */
        w16(0x7000 + 2 * y, v);
    }
    /* Layer 1: clouds, 8bpp 16x16 tiles in gfxObjectMemory (slot $20), colours 176.. (BASE 176) */
    memset(PIC, 0, sizeof PIC);
    for (int k = 0;k < 9;k++) {
        double cx = 30 + k * 57, cy = 20 + (k * 37) % 70;
        for (int j = 0;j < 5;j++) {
            double bx = cx + (j - 2) * 11, by = cy + (j % 2) * 5, rad = 10 + (j == 2) * 6;
            for (int y = by - rad;y < by + rad;y++) for (int x = bx - rad;x < bx + rad;x++) {
                double d = hypot(x - bx, y - by) / rad;
                if (d < 1 && y >= 0 && y < 256) { int v = 176 + 15 - (int)(d * d * 8) - (y > by) * 3;uint8_t *p = &PIC[y * 512 + ((x + 512) & 511)];if (v > *p) *p = v; }
            }
        }
    }
    int n1 = cutTiles(PIC, 512, 256, 16, 1, 0x10000, 0, 0x29000, 5, 0);
    CPU[LA(1) + H8L_TYPE] = H8T_TILES;CPU[LA(1) + H8L_FLAGS] = H8LF_TRANSP | H8LF_TILE16 | H8LF_8BPP;CPU[LA(1) + H8L_SET] = 0x20;
    CPU[LA(1) + H8L_BASE] = 176;wfar(LA(1) + H8L_MAP, 0x29000);CPU[LA(1) + H8L_SIZE] = 0x45;
    w16(LA(1) + H8L_SCROLLX, fr / 2);
    /* Layer 2: trees and grass, 4bpp 8x8, tile set after layer 0's, bank 8 grass, bank 9 bark */
    memset(PIC, 0, sizeof PIC);
    for (int x = 0;x < 512;x++) {
        int g = 214 + 4 * sin(x * 0.07) + 3 * sin(x * 0.31);
        for (int y = g;y < 256;y++) { int v = 6 + ((x + 2 * y) & 3) + (y - 208) / 8;PIC[y * 512 + x] = v > 15 ? 15 : v; }
        if ((x & 7) == 3 || (x & 15) == 9) for (int y = g - 3 - (x & 3);y < g;y++) PIC[y * 512 + x] = 12;
    }
    for (int k = 0;k < 4;k++) {
        int cx = 60 + 125 * k, cy = 150 + 12 * (k & 1);
        for (int y = cy + 20;y < 218;y++) for (int x = cx - 3;x <= cx + 3;x++) PIC[y * 512 + x] = 1 + (x == cx - 3) ;
        for (int y = cy - 34;y < cy + 30;y++) for (int x = cx - 30;x < cx + 30;x++) {
            double d = hypot((x - cx) / 30.0, (y - cy) / 34.0);
            if (d < 1) PIC[y * 512 + x] = 3 + (int)((1 - d) * 9) + (((x ^ y) & 3) == 0);
        }
    }
    int n2 = cutTiles(PIC, 512, 256, 8, 0, 0x20000, n0, 0x29800, 6, 8);
    for (int r = 0;r < 32;r++) for (int c = 0;c < 64;c++) {      /* trunks (nibbles 1-2) want bank 9 */
        int trunk = 0;
        for (int y = 0;y < 8;y++) for (int x = 0;x < 8;x++) { int v = PIC[(r * 8 + y) * 512 + c * 8 + x];if (v == 1 || v == 2) trunk = 1; }
        if (trunk) farW(0x29800 + 2 * (r * 64 + c) + 1, (h8Far(&M, 0x29800 + 2 * (r * 64 + c) + 1) & 3) | (9 << 2));
    }
    PAL[145][0] = 90;PAL[145][1] = 55;PAL[145][2] = 25;PAL[146][0] = 60;PAL[146][1] = 35;PAL[146][2] = 15;
    PAL[147][0] = 30;PAL[147][1] = 90;PAL[147][2] = 30;           /* bank 9 nibble 3: leaves' edge */
    CPU[LA(2) + H8L_TYPE] = H8T_TILES;CPU[LA(2) + H8L_FLAGS] = H8LF_TRANSP;CPU[LA(2) + H8L_SET] = 0x40;
    CPU[LA(2) + H8L_BASE] = 0;                                    /* bank 8: 128.. grass, bank 9: 144.. bark */
    wfar(LA(2) + H8L_MAP, 0x29800);CPU[LA(2) + H8L_SIZE] = 0x56;
    w16(LA(2) + H8L_SCROLLX, fr * 3);w16(LA(2) + H8L_SCROLLY, 16);
    printf("  tiles: %d (4bpp 8x8, %d bytes) + %d (8bpp 16x16, %d bytes)\n", n2, n2 * 32, n1, n1 * 256);
    /* Objects: 30 gems on a wave (depth 2: in front), 2 behind the trees (depth 1), a score line */
    artBall(0x17800, 0);for (int i = 0;i < 4;i++) CPU[0x5800 + i] = i;
    for (int i = 0;i < 32;i++) {
        int behind = i >= 30;
        int x = behind ? 40 + 250 * (i - 30) : -6 + i * 11, y = behind ? 175 : 100 + (int)(6 * sin((i + fr * 0.3) * 0.45));
        obj(1 + i, x, y, 0x5800, 2, 2, 1 | ((behind ? 1 : 2) << 5), 32 + 16 * (i % 4), 0, 0x2F);
    }
    char t[41];snprintf(t, sizeof t, "SCORE %06d    GEMS 32    FRAME %3d", fr * 10, fr);
    memset(CPU + 0x5000, ' ', 40);memcpy(CPU + 0x5000, t, strlen(t));
    obj(0, 8, 4, 0x5000, 38, 1, 0 | (3 << 5), 1, 0, H8_SET_FIRM);
    CPU[REGS + H8R_OBJCOUNT] = 33;
    /* Copper: the sky (BACK = 0, and layer 0's colour 96 = nibble 0 of bank 6): BANK $60, SET, GRAD */
    {   static const uint8_t list[] = { 0x04, 0x60,  0x10, 30, 60, 150,  0x20, 238, 188, 218, 229,  0x00 };
        memcpy(CPU + 0x6000, list, sizeof list);
    }
    w16(REGS + H8R_COPPER, 0x6000);
    h8Init(&S, firmFont);frame();
    int mx = 0, my = 0, minB = 1 << 30;
    for (int y = 0;y < 240;y++) { if (lineDrawn[y] > mx) { mx = lineDrawn[y];my = y; } if (lineBudget[y] - 0 < minB) minB = lineBudget[y]; }
    printf("  up to %d objects on a line (line %d, %d clocks of objects of %d left), %d dropped in the frame\n",
           mx, my, lineUsed[my], lineBudget[my], CPU[REGS + H8R_DROPLINES]);
    writePNG(name, FRAME, 320, 240, 2);
}

int main(void) {
    unitTests();
    sceneMode8();
    sceneSplit();
    sceneOverload();
    sceneMode9(0, "m9_layers_f000.png");
    sceneMode9(120, "m9_layers_f120.png");
    if (fails) printf("%d of %d checks FAILED\n", fails, checks);
    return fails != 0;
}
