/*
 * ref.c - reference renderer for modes 8 and 9, version 1 (see ref.h and DESIGN.md).
 * Plain and slow on purpose: each rule of DESIGN.md once, in the order core 1 applies it.
 */
#include <string.h>
#include "layer_ref.h"

/* ---- Memory ------------------------------------------------------------------------------- */

uint8_t h8Far(const H8Mem *m, uint32_t far) {
    far &= 0xFFFFF;
    switch (far >> 16) {
    case 0:  return m->cpu[far];
    case 1:  return (far & 0xFFFF) < H8_GFX_SIZE ? m->gfx[far & 0xFFFF] : 0;
    case 2: case 3: return far - 0x20000 < H8_VRAM_SIZE ? m->vram[far - 0x20000] : 0;
    }
    return 0;
}

uint32_t h8FarAdd(uint32_t far, int32_t offset) {
    if ((far >> 16) == 0) return (uint16_t)(far + offset);
    return (far + offset) & 0xFFFFF;
}

static inline uint16_t rw(const uint8_t *r, int o) { return r[o] | (r[o + 1] << 8); }
static inline uint32_t rfar(const uint8_t *r, int o) { return r[o] | (r[o + 1] << 8) | ((uint32_t)(r[o + 2] & 15) << 16); }
static inline uint8_t cpu(const H8Mem *m, uint32_t a) { return m->cpu[a & 0xFFFF]; }

static uint8_t setByte(const H8State *s, const H8Mem *m, uint8_t set, uint32_t offset) {
    if (set == H8_SET_FIRM) return s->font ? s->font((uint8_t)(offset >> 3), offset & 7) : 0;
    return h8Far(m, h8FarAdd((uint32_t)set << 11, offset));
}

void h8Init(H8State *s, H8FontFn font) {
    memset(s, 0, sizeof(*s));
    s->font = font;
    s->cursorCol = s->cursorRow = -1;
    s->dropMin = 0xFF;
}

/* ---- FLIP: the object snapshot and the band lists (a counting sort into one pool) ---------- */

static void snapshot(H8State *s, const H8Mem *m) {
    uint16_t tab = rw(s->r, H8R_OBJTAB);
    int count = s->r[H8R_OBJCOUNT], nb = s->height / 8, used = 0;
    int b0[H8_OBJ_MAX], b1[H8_OBJ_MAX], cnt[61];
    s->bucketStatus = 0;s->bucketDropMin = 0xFF;
    if (count > H8_OBJ_MAX) { count = H8_OBJ_MAX;s->bucketStatus |= H8S_COUNT; }
    s->nobj = count;
    memset(cnt, 0, sizeof(cnt));
    for (int i = 0;i < count;i++) {
        uint32_t e = tab + i * H8_OBJSIZE;
        H8Obj *o = &s->obj[i];
        o->x = (int16_t)(cpu(m, e + H8O_X) | (cpu(m, e + H8O_X + 1) << 8));
        o->y = (int16_t)(cpu(m, e + H8O_Y) | (cpu(m, e + H8O_Y + 1) << 8));
        o->map = cpu(m, e + H8O_MAP) | (cpu(m, e + H8O_MAP + 1) << 8) | ((uint32_t)(cpu(m, e + H8O_MAP + 2) & 15) << 16);
        o->w = cpu(m, e + H8O_W);o->h = cpu(m, e + H8O_H);
        o->flags = cpu(m, e + H8O_FLAGS);
        o->colour = cpu(m, e + H8O_COLOUR);o->paper = cpu(m, e + H8O_PAPER);
        o->set = cpu(m, e + H8O_SET);
        o->stride = cpu(m, e + H8O_STRIDE);
        if (o->stride == 0) o->stride = o->w;
        int32_t x = o->x;                               /* visible cells: a pixel in 0..W-1 */
        o->c0 = (int16_t)(x < 0 ? (-x) / 8 : 0);
        o->c1 = (int16_t)(x > s->width - 1 ? -1 : (s->width - 1 - x) / 8);
        if (o->c1 > o->w - 1) o->c1 = o->w - 1;
        int cells = o->c1 - o->c0 + 1, depth = o->flags & H8F_DEPTH;
        if (cells < 0) cells = 0;
        if (s->mode == 8)
            o->cost = (uint16_t)(depth != 0 ? H8_COST8_OBJ + cells * H8_COST8_C4 :
                                 (o->flags & H8F_OPAQUE) ? H8_COST8_OBJO + cells * H8_COST8_C1O : H8_COST8_OBJ + cells * H8_COST8_C1);
        else
            o->cost = (uint16_t)(H8_COST9_OBJ + cells * (depth == 0 ? H8_COST9_C1 : depth == 1 ? H8_COST9_C4 : H8_COST9_C8));
        int32_t top = o->y, bottom = (int32_t)o->y + 8 * o->h - 1;
        b0[i] = 1;b1[i] = 0;                            /* not listed */
        if (o->w == 0 || o->h == 0 || (o->flags & H8F_HIDE) || depth == 3 || cells == 0 ||
            (o->set == H8_SET_FIRM && depth != 0) ||
            (s->mode == 8 && (depth == 2 || (depth == 1 && (o->flags & H8F_OPAQUE)))) ||   /* not for mode 8 */
            bottom < 0 || top > s->height - 1) continue;
        int f = top < 0 ? 0 : top >> 3, l = bottom >= s->height ? nb - 1 : bottom >> 3;
        if (used + (l - f + 1) > H8_POOL) {            /* the pool is full: left out */
            s->bucketStatus |= H8S_POOL;
            if (i < s->bucketDropMin) s->bucketDropMin = (uint8_t)i;
            continue;
        }
        used += l - f + 1;b0[i] = f;b1[i] = l;
        for (int b = f;b <= l;b++) cnt[b]++;
    }
    s->bandStart[0] = 0;
    for (int b = 0;b < 60;b++) s->bandStart[b + 1] = (uint16_t)(s->bandStart[b] + (b < nb ? cnt[b] : 0));
    int fill[61];
    for (int b = 0;b <= 60;b++) fill[b] = s->bandStart[b];
    for (int i = 0;i < count;i++)                       /* table order inside each band */
        for (int b = b0[i];b <= b1[i];b++) s->pool[fill[b]++] = (uint8_t)i;
}

/* ---- Vertical blank ----------------------------------------------------------------------- */

void h8FrameStart(H8State *s, const H8Mem *m, uint16_t regs, const uint8_t pal[256][3]) {
    uint8_t *mem = m->cpu;
    int mode = mem[regs];
    if (mode != s->mode || regs != s->regs) s->latched = 0;
    if (s->latched) {                                   /* 1. report the frame just shown */
        mem[(uint16_t)(regs + H8R_STATUS)] = s->status;
        mem[(uint16_t)(regs + H8R_DROPLINES)] = s->dropLines;
        mem[(uint16_t)(regs + H8R_DROPMIN)] = s->dropMin;
    }
    mem[(uint16_t)(regs + H8R_FRAME)] = ++s->frame;
    s->mode = mode;s->regs = regs;
    s->width = mode == 9 ? 320 : 640;s->height = mode == 9 ? 240 : 480;
    if (mode == 8) s->frameBudget = s->hdmiSound ? H8_BUDGET8_SOUND : H8_BUDGET8;    /* what a line of */
    else s->frameBudget = s->hdmiSound ? H8_BUDGET9_SOUND : H8_BUDGET9;              /* this frame has */
    uint8_t flip = mem[(uint16_t)(regs + H8R_FLIP)];   /* 2. FLIP: block and table at once */
    if (!s->latched || flip) {
        for (int i = 0;i < H8_REGS;i++) s->r[i] = mem[(uint16_t)(regs + i)];
        if (flip < 0x80) mem[(uint16_t)(regs + H8R_FLIP)] = 0;
        s->latched = 1;
        snapshot(s, m);
    }
    memcpy(s->live, s->r, H8_REGS);                     /* 3. copper changes last one frame */
    if (s->r[H8R_PALETTE + 2] == 0xFF) memcpy(s->pal, pal, sizeof(s->pal));
    else {
        uint32_t p = rfar(s->r, H8R_PALETTE);
        for (int i = 0;i < 256;i++)
            for (int k = 0;k < 3;k++) s->pal[i][k] = h8Far(m, h8FarAdd(p, k * 256 + i));
    }
    s->copper = rw(s->r, H8R_COPPER);                   /* the copper starts again */
    s->copperWait = s->copper ? 0 : 0xFFFF;s->copperBank = 0;
    for (int i = 0;i < H8_COPPER_RUNS;i++) { s->run[i].on = 0;s->run[i].e = 0; }
    s->status = s->bucketStatus;s->dropMin = s->bucketDropMin;s->dropLines = 0;
    for (int l = 0;l < H8_LAYERS;l++) s->countKey[l] = 0xFFFFFFFF;   /* count each layer's tiles afresh */
}

/* ---- Copper (the format in ref.h; effects/kernel.S is the firmware's) ---------------------- */

static int lineReg(const H8State *s, int o) {                 /* DESIGN.md 3: registers a line may change */
    if (o >= H8_REGS) return 0;
    return s->mode == 9 && (o == H8R_BACK || o >= H8R_LAYER);   /* (mode 8 has no copper at all) */
}
static void copperStop(H8State *s, int e) {
    for (int i = 0;i < H8_COPPER_RUNS;i++) if (s->run[i].e == e) s->run[i].on = 0;
}
static int copperRun(H8State *s, int e) {                       /* first free of 0..2, else 3 */
    copperStop(s, e);
    int i = 0;while (i < H8_COPPER_RUNS - 1 && s->run[i].on) i++;
    s->run[i].on = 1;s->run[i].e = (uint8_t)e;
    return i;
}
static uint32_t copperStep(int from, int to, int n) {           /* 8.24 a line, rounded down */
    uint32_t m = from > to ? from - to : to - from;
    uint32_t d = n == 1 ? m << 24 : (m * (65536 / n)) << 8;
    return from > to ? (uint32_t)-d : d;
}
/* Before line y: the runs step, then up to 8 commands; returns the line's copper cost (clocks). */
static int copperLine(H8State *s, const H8Mem *m, int y) {
    int cost = H8_COST_COPPER, wrote = 0;                       /* wrote: bit l, a register of layer l */
    for (int i = 0;i < H8_COPPER_RUNS;i++) {
        if (!s->run[i].on) continue;
        uint8_t *p = s->pal[s->run[i].e];
        cost += H8_COST_CRUN;
        if (s->run[i].type == 0) for (int k = 0;k < 3;k++) { s->run[i].acc[k] += s->run[i].d[k];p[k] = s->run[i].acc[k] >> 24; }
        else for (int k = 0;k < 3;k++) p[k] = cpu(m, s->run[i].a + k);
        s->run[i].a = (uint16_t)(s->run[i].a + 3);
        if (--s->run[i].n == 0) {
            if (s->run[i].type == 0) memcpy(p, s->run[i].to, 3);
            s->run[i].on = 0;
        }
    }
    if (!s->copper || y < s->copperWait) return cost;
    cost += H8_COST_CDUE;
    uint16_t pc = s->copper;
    for (int left = H8_COPPER_MAX;;) {
        uint8_t op = cpu(m, pc);
        int e = (s->copperBank + (op & 15)) & 255, k = cpu(m, pc + 1) ? cpu(m, pc + 1) : 256;
        if (op == 0x01) {                                       /* WAIT */
            int l = cpu(m, pc + 1) | (cpu(m, pc + 2) << 8);pc += 3;
            if (l > y) { s->copperWait = l;break; }
            cost += H8_COST_CCMD;
        } else if (op == 0x02) { s->copperWait = y + k;pc += 2;break; }        /* SKIP */
        else if (op == 0x03) { pc = cpu(m, pc + 1) | (cpu(m, pc + 2) << 8);cost += H8_COST_CCMD; }
        else if (op == 0x04) { s->copperBank = cpu(m, pc + 1);pc += 2;cost += H8_COST_CCMD; }
        else if (op >> 4 == 1) {                                /* SET */
            copperStop(s, e);
            for (int c = 0;c < 3;c++) s->pal[e][c] = cpu(m, pc + 1 + c);
            pc += 4;cost += H8_COST_CCMD;
        } else if (op >> 4 == 2) {                              /* GRAD */
            int i = copperRun(s, e);
            s->run[i].type = 0;s->run[i].n = k;
            for (int c = 0;c < 3;c++) {
                s->run[i].to[c] = cpu(m, pc + 2 + c);
                s->run[i].acc[c] = (uint32_t)s->pal[e][c] << 24 | 1u << 23;
                s->run[i].d[c] = copperStep(s->pal[e][c], s->run[i].to[c], k);
            }
            pc += 5;cost += H8_COST_CCMD + H8_COST_CSTART;
        } else if (op >> 4 == 3) {                              /* TABLE */
            uint16_t a = cpu(m, pc + 2) | (cpu(m, pc + 3) << 8);
            copperStop(s, e);
            for (int c = 0;c < 3;c++) s->pal[e][c] = cpu(m, a + c);
            if (k > 1) { int i = copperRun(s, e);s->run[i].type = 1;s->run[i].n = k - 1;s->run[i].a = (uint16_t)(a + 3); }
            pc += 4;cost += H8_COST_CCMD + H8_COST_CSTART;
        } else if (op == 0x40 || op == 0x41) {                  /* REG, REGW */
            int o = cpu(m, pc + 1);
            if (lineReg(s, o)) { s->live[o] = cpu(m, pc + 2);wrote |= 1 << (o >> 4) >> 2; }
            if (op == 0x41 && lineReg(s, o + 1)) { s->live[o + 1] = cpu(m, pc + 3);wrote |= 1 << ((o + 1) >> 4) >> 2; }
            pc += op == 0x41 ? 4 : 3;cost += H8_COST_CCMD;
        } else { s->copperWait = 0xFFFF;break; }                /* END, unknown */
        if (--left == 0) { s->copperWait = y + 1;break; }
    }
    s->copper = pc;
    if (s->mode == 9) for (int l = 0;l < H8_LAYERS;l++)         /* and its tiles are counted again */
        if (wrote >> l & 1) { cost += H8_COST_CLAYER;s->countKey[l] = 0xFFFFFFFF; }
    return cost;
}

/* ---- Layers ------------------------------------------------------------------------------- */

static int tileLayerCost(H8State *s, const H8Mem *m, int l, const uint8_t *d, int y) {
    static const uint16_t opaque[4] = H8_COST9_OPAQUE, tbase[4] = H8_COST9_TBASE, ttile[4] = H8_COST9_TTILE;
    static const uint16_t recount[2] = H8_COST9_COUNT;
    int f = d[H8L_FLAGS], t16 = (f & H8LF_TILE16) ? 1 : 0, kind = ((f & H8LF_8BPP) ? 2 : 0) + t16;
    if (!(f & H8LF_TRANSP)) return opaque[kind];
    int ts = t16 ? 16 : 8, wl = d[H8L_SIZE] & 15, hl = d[H8L_SIZE] >> 4;
    if (wl < 6 - t16) wl = 6 - t16;
    int32_t wpx = (int32_t)ts << wl, hpx = (int32_t)ts << hl;
    int32_t sx = (int16_t)rw(d, H8L_SCROLLX), sy = (int16_t)rw(d, H8L_SCROLLY) + y;
    if (f & H8LF_TABX) {
        uint32_t t = h8FarAdd(rfar(d, H8L_AUX) & ~1u, 2 * y);
        sx += (int16_t)(h8Far(m, t) | (h8Far(m, h8FarAdd(t, 1)) << 8));
    }
    sx %= wpx;if (sx < 0) sx += wpx;
    sy %= hpx;if (sy < 0) sy += hpx;
    int col = sx / ts, n = (sx % ts + 320 + ts - 1) / ts, cost = tbase[kind];
    uint32_t map = rfar(d, H8L_MAP) & ~1u, rowAddr = h8FarAdd(map, 2 * ((sy / ts) << wl));
    uint32_t key = h8FarAdd(rowAddr, 2 * col) | (uint32_t)wl << 24;
    if (key != s->countKey[l] || n != s->countN[l]) {           /* count the line's tiles again */
        int c = 0;
        for (int i = 0;i < n;i++) {
            uint32_t ca = h8FarAdd(rowAddr, 2 * ((col + i) & ((1 << wl) - 1)));
            if ((h8Far(m, ca) | (h8Far(m, h8FarAdd(ca, 1)) << 8)) & 1023) c++;
        }
        s->countKey[l] = key;s->countN[l] = n;s->count[l] = c;
        cost += recount[t16];
    }
    return cost + ttile[kind] * s->count[l];
}

static void tileLine(H8State *s, const H8Mem *m, const uint8_t *d, int y, uint8_t *px) {
    int f = d[H8L_FLAGS], ts = (f & H8LF_TILE16) ? 16 : 8, wl = d[H8L_SIZE] & 15, hl = d[H8L_SIZE] >> 4;
    if (wl < (ts == 16 ? 5 : 6)) wl = ts == 16 ? 5 : 6;          /* at least 512 pixels wide */
    int transp = f & H8LF_TRANSP, bpp8 = f & H8LF_8BPP, opq = d[H8L_OPAQUE];
    int32_t wpx = (int32_t)ts << wl, hpx = (int32_t)ts << hl;
    int32_t sx = (int16_t)rw(d, H8L_SCROLLX), sy = (int16_t)rw(d, H8L_SCROLLY) + y;
    if (f & H8LF_TABX) {
        uint32_t t = h8FarAdd(rfar(d, H8L_AUX) & ~1u, 2 * y);
        sx += (int16_t)(h8Far(m, t) | (h8Far(m, h8FarAdd(t, 1)) << 8));
    }
    sy %= hpx;if (sy < 0) sy += hpx;
    int row = sy / ts, ty = sy % ts;
    uint32_t map = rfar(d, H8L_MAP) & ~1u;
    uint8_t set = d[H8L_SET], base = d[H8L_BASE] & 0xF0;
    for (int x = 0;x < 320;x++) {
        int32_t mx = (sx + x) % wpx;if (mx < 0) mx += wpx;
        int col = mx / ts, tx = mx % ts;
        uint32_t ca = h8FarAdd(map, 2 * (((int32_t)row << wl) + col));
        uint16_t cell = h8Far(m, ca) | (h8Far(m, h8FarAdd(ca, 1)) << 8);
        int tile = cell & 1023, bank = (cell >> 10) & 15;
        if (transp && tile == 0) continue;                       /* tile 0: empty */
        int all = !transp || (opq && tile >= opq);               /* every pixel painted */
        uint8_t v, c;
        if (bpp8) {
            v = setByte(s, m, set, (uint32_t)tile * ts * ts + ty * ts + tx);
            c = v;
        } else {
            uint8_t b = setByte(s, m, set, (uint32_t)tile * ts * ts / 2 + ty * ts / 2 + tx / 2);
            v = (tx & 1) ? (b & 15) : (b >> 4);
            c = (uint8_t)(base + 16 * bank + v);
        }
        if (v == 0 && !all) continue;
        px[x] = c;
    }
}

static void textLine(H8State *s, const H8Mem *m, int li, const uint8_t *d, int v, uint8_t *px) {
    int stride = d[H8L_SIZE] ? d[H8L_SIZE] : 80, row = v >> 3, line = v & 7;
    uint32_t map = h8FarAdd(rfar(d, H8L_MAP), row * stride), cmap = rfar(d, H8L_AUX);
    uint8_t set = d[H8L_SET], base = d[H8L_BASE];
    for (int c = 0;c < 80;c++) {
        uint8_t code = h8Far(m, h8FarAdd(map, c));
        uint8_t a = cmap ? h8Far(m, h8FarAdd(cmap, row * stride + c)) : 0x0F;
        if (li == 0 && row == s->cursorRow && c == s->cursorCol) a = (uint8_t)((a >> 4) | (a << 4));
        uint8_t bits = setByte(s, m, set, code * 8 + line);
        for (int i = 0;i < 8;i++) px[c * 8 + i] = (uint8_t)(base + ((bits & (0x80 >> i)) ? (a & 15) : (a >> 4)));
    }
}

/* ---- Objects ------------------------------------------------------------------------------ */

static void drawObject(H8State *s, const H8Mem *m, const H8Obj *o, int y, uint8_t *px) {
    int dy = y - o->y;
    if (o->flags & H8F_FLIPY) dy = 8 * o->h - 1 - dy;
    int row = dy >> 3, gl = dy & 7, depth = o->flags & H8F_DEPTH;
    int fx = o->flags & H8F_FLIPX, opaque = s->mode == 8 && depth == 0 && (o->flags & H8F_OPAQUE);
    uint32_t rowAddr = h8FarAdd(o->map, row * o->stride);
    for (int c = o->c0;c <= o->c1;c++) {
        uint8_t code = h8Far(m, h8FarAdd(rowAddr, fx ? o->w - 1 - c : c));
        int x0 = o->x + 8 * c;
        for (int i = 0;i < 8;i++) {
            int x = x0 + i, si = fx ? 7 - i : i;
            if (x < 0 || x >= s->width) continue;
            if (depth == 0) {
                uint8_t b = setByte(s, m, o->set, code * 8 + gl);
                if (b & (0x80 >> si)) px[x] = o->colour;
                else if (opaque) px[x] = o->paper;
            } else if (depth == 1) {
                uint8_t b = setByte(s, m, o->set, code * 32 + gl * 4 + (si >> 1));
                uint8_t n = (si & 1) ? (b & 15) : (b >> 4);
                if (n || opaque) px[x] = (uint8_t)(o->colour + n);
            } else {
                uint8_t b = setByte(s, m, o->set, code * 64 + gl * 8 + si);
                if (b || opaque) px[x] = b;
            }
        }
    }
}

/* ---- A line ------------------------------------------------------------------------------- */

void h8Line(H8State *s, const H8Mem *m, int y, uint8_t *rgb, uint8_t *idx) {
    uint8_t px[640];
    int W = s->width;
    int ccost = s->mode == 9 ? copperLine(s, m, y) : 0;          /* 1. copper, before the line (mode 9) */
    const uint8_t *L[H8_LAYERS];
    for (int l = 0;l < H8_LAYERS;l++) L[l] = s->live + H8R_LAYER + l * H8_LAYERSIZE;
    /* 2. The fixed costs of the line. Mode 9: nothing under the highest opaque layer is seen, so
     *    it starts there; a layer that does not fit in the time left is not drawn. */
    int firstLayer = 0, on = 0;
    int budget = s->frameBudget - ccost;
    int textLayer = -1;
    if (s->mode == 8) {
        int split = rw(s->live, H8R_SPLIT);
        textLayer = (y >= split && L[1][H8L_TYPE] == H8T_TEXT) ? 1 : 0;
        if (L[textLayer][H8L_TYPE] == H8T_TEXT) budget -= H8_COST8_TEXT;
        else { textLayer = -1;budget -= H8_COST8_FILL; }
    } else {
        int opaque = 0;
        for (int l = 0;l < H8_LAYERS;l++)
            if (L[l][H8L_TYPE] == H8T_TILES && !(L[l][H8L_FLAGS] & H8LF_TRANSP)) { firstLayer = l;opaque = 1; }
        if (!opaque) budget -= H8_COST9_CLEAR;
        for (int l = firstLayer;l < H8_LAYERS;l++) {
            if (L[l][H8L_TYPE] != H8T_TILES) continue;
            int c = tileLayerCost(s, m, l, L[l], y);
            if (c <= budget) { budget -= c;on |= 1 << l; } else s->status |= H8S_LAYER;
        }
    }
    /* 3. Objects: the band's list in table order; accept while the budget lasts; the first one
     *    that does not fit and all after it are dropped on this line. */
    int b = y >> 3, n = 0, used = 0, dropped = 0;
    int first = s->bandStart[b], last = s->bandStart[b + 1];
    budget -= (s->mode == 8 ? H8_COST8_CAND : H8_COST_CAND) * (last - first);
    uint8_t acc[H8_OBJ_MAX];
    for (int k = first;k < last;k++) {
        const H8Obj *o = &s->obj[s->pool[k]];
        if ((unsigned)(y - o->y) >= (unsigned)(8 * o->h)) continue;
        if (dropped || used + o->cost > budget) {
            if (s->pool[k] < s->dropMin) s->dropMin = s->pool[k];
            dropped++;continue;
        }
        used += o->cost;acc[n++] = s->pool[k];
    }
    /* 4. Paint, back to front; objects highest number first (object 0 on top). */
    if (s->mode == 8) {
        if (textLayer >= 0) {
            int v = (textLayer == 1 ? y - rw(s->live, H8R_SPLIT) : y) + (int16_t)rw(L[textLayer], H8L_SCROLLY);
            textLine(s, m, textLayer, L[textLayer], v, px);
        } else memset(px, 0, W);
        for (int k = n - 1;k >= 0;k--) drawObject(s, m, &s->obj[acc[k]], y, px);
    } else {
        memset(px, s->live[H8R_BACK], W);
        for (int l = firstLayer;l < H8_LAYERS;l++) {
            if (on >> l & 1) tileLine(s, m, L[l], y, px);
            for (int k = n - 1;k >= 0;k--)
                if (((s->obj[acc[k]].flags & H8F_LAYER) >> 5) == l) drawObject(s, m, &s->obj[acc[k]], y, px);
        }
    }
    if (dropped) {
        s->status |= H8S_LINE;
        if (s->dropLines < 255) s->dropLines++;
    }
    s->lastDrawn = n;s->lastDropped = dropped;s->lastBudget = budget;s->lastUsed = used;s->lastCopper = ccost;
    for (int x = 0;x < W;x++) {                                 /* 5. through the line's palette */
        if (rgb) { rgb[3 * x] = s->pal[px[x]][0];rgb[3 * x + 1] = s->pal[px[x]][1];rgb[3 * x + 2] = s->pal[px[x]][2]; }
        if (idx) idx[x] = px[x];
    }
}
