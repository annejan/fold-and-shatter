// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// The picture breaks: shards, and each shard falls apart in grains that are the picture's own pixels.
// The cracks and who falls when do not depend on the picture, so sand_init() makes them.
#include "take.h"
#define CX 208.0f
#define CY 112.0f
#define NS 170
#define N (W * H)
#define NG 40000
#define STEPS 256
#define FLAT 3.4f
#define RIN 34.0f
#define RHOLE 23.0f
#define NONE 0xffff
#define G9 0x20080200u          // the guard bits over three values of 9 bits
typedef struct { float x, y; int16_t vx, vy; uint32_t h; } grain;   // speed in 1/256; h: the swirl's own rates
#define SORT 16                 // steps between two sorts of the grains
typedef struct { float x, y, n, vx, vy, vz, ax, ay, wa, wb, delay; } shard_t;
typedef struct { float xx, xy, x0, yx, yy, y0, dx, dy, d0; int glint; } move_t;  // a shard at one time
static uint16_t *pic, *grid, *col; static uint8_t *shard, *rel, *wall, *wall0; static uint32_t *buf, *order, *bricks; static grain *g, *g2; static uint16_t *col2, *going;
static shard_t sh[NS]; static move_t mv[NS]; static uint32_t first[STEPS + 1]; static uint16_t tone9[3][512]; static uint8_t crack[400], tint[NS];
static int ng, done, tick, nbricks, gone; static uint32_t seed, seeds[3]; static bool clean; static float gx, gy, hole_t; static uint16_t* out_; static float T; static volatile int next_;    // clean: no shards in buf
#define TAKE() __atomic_fetch_add(&next_, 1, __ATOMIC_RELAXED)
static void both(void (*f)(int)) { next_ = 0; plat_both(f); }
INLINE uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static float rndf(void) { return unit(rnd()); }

// A bit for each cell: full (a wall or a grain; and all around the picture), held (a grain). A line of
// bits goes across gravity, so a step looks at 32 cells at once and only goes to the grains that can move.
#define BITS (402 * 10)         // the larger of 242 rows of 15 words and 402 columns of 10
#define RW 13                   // words in a row of the picture
static uint32_t *rows_, *wins, *wins0;    // a bit for each cell, always in rows: a grain; a window of the outline
static uint32_t *full, *held, *todo_; static bool upright; static int words;    // upright: a line is a row
static uint32_t work_[16];      // the grains that moved in each column of words, to share the work
#define WORDS(up) ((up) ? 15 : 10)
INLINE int bit_of(bool up, int x, int y, uint32_t* m) { int l = up ? y : x, k = (up ? x : y) + 32; *m = 1u << (k & 31); return (l + 1) * WORDS(up) + (k >> 5); }
INLINE int bit_at(int x, int y, uint32_t* m) { return bit_of(upright, x, y, m); }
INLINE bool solid(int x, int y) { if ((unsigned)x >= W || (unsigned)y >= H) return true; uint32_t m; int i = bit_at(x, y, &m); return full[i] & m; }
INLINE void put(int x, int y) { uint32_t m; int i = bit_at(x, y, &m); full[i] |= m; held[i] |= m; }
INLINE void take_out(int x, int y) { uint32_t m; int i = bit_at(x, y, &m); full[i] &= ~m; held[i] &= ~m; }
static HOT void make_bits(bool up) {
    upright = up; words = WORDS(up); memset(work_, 0, sizeof work_); memset(full, 0xff, BITS * 4); memset(held, 0, BITS * 4);
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) { int c = y * W + x; if (grid[c] != NONE) put(x, y); else if (!wall[c]) take_out(x, y); }
}

INLINE uint32_t when(uint32_t i) { return hash(i * 3 + 1) & 0xffffff; }
static int sooner(const void* a, const void* b) { uint32_t p = when(*(const uint32_t*)a), q = when(*(const uint32_t*)b); return p < q ? -1 : p > q; }
bool sand_init(void) {
    pic = plat_big(N * 2); grid = plat_big(N * 2); col = plat_big(NG * 2); shard = plat_big(N); rel = plat_big(N); wall = plat_big(N); wall0 = plat_big(N); buf = plat_big(N * 4); bricks = plat_big(N * 4); order = plat_big(N * 4); g = plat_big(NG * sizeof(grain)); g2 = plat_big(NG * sizeof(grain)); col2 = plat_big(NG * 2); going = plat_big(N * 2);
    rows_ = plat_fast(H * RW * 4); wins = plat_fast(H * RW * 4); wins0 = plat_big(H * RW * 4);
    full = plat_fast(BITS * 4); held = plat_fast(BITS * 4); todo_ = plat_fast(BITS * 4);
    if (!pic || !grid || !col || !shard || !rel || !wall || !wall0 || !buf || !bricks || !order || !g || !g2 || !col2 || !going || !full || !held || !todo_ || !rows_ || !wins || !wins0) return false;
    static float px[NS], py[NS]; seed = 0x9e3779b9u;
    for (int i = 0; i < NS; i++) { float r = 5 * powf(62, (i + .5f) / NS), A = i * 2.39996f + .9f * rndf(); px[i] = CX + r * cosf(A); py[i] = CY + r * sinf(A); }
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        float best = 1e9f; int id = 0;
        for (int i = 0; i < NS; i++) { float a = x - px[i], b = y - py[i], d = a * a + b * b; if (d < best) best = d, id = i; }
        shard[y * W + x] = id; sh[id].x += x; sh[id].y += y; sh[id].n++;
    }
    for (int i = 0; i < NS; i++) {
        shard_t* s = &sh[i]; tint[i] = 27 + (int)(9 * unit(hash(i + 31))); if (!s->n) continue;
        s->x /= s->n; s->y /= s->n; float dx = s->x - CX, dy = s->y - CY, r = sqrtf(dx * dx + dy * dy) + 8;
        s->delay = r * .0022f + .10f * rndf(); s->vx = dx / r * (26 + 40 * rndf()); s->vy = dy / r * 26 - 34 * rndf(); s->vz = .20f + .9f * rndf();
        float a = rndf() * 6.28f; s->ax = cosf(a); s->ay = sinf(a); s->wa = (rndf() - .5f) * 7; s->wb = (rndf() - .5f) * 3;
    }
    memset(first, 0, sizeof first);
    for (int i = 0; i < N; i++) { int s = shard[i], k = (int)((sh[s].delay + .30f + 1.0f * unit(hash(s)) + .75f * unit(hash(i + 5))) * 60); rel[i] = k > STEPS - 1 ? STEPS - 1 : k; first[rel[i] + 1]++; }
    for (int i = 0; i < STEPS; i++) first[i + 1] += first[i];
    static uint32_t at[STEPS]; memcpy(at, first, sizeof at); for (int i = 0; i < N; i++) order[at[rel[i]]++] = i | (uint32_t)shard[i] << 24;    // its shard along with it
    for (int x = 0, k = 0; x < W; k++) {   // the city that was: an outline for the sand to find. 1: dark, 2: a window
        int w = 13 + unit(hash(k + 400)) * 25, h = 30 + unit(hash(k + 900)) * 92; if (k % 3 == 1) h += 22;
        for (int i = x + 3; i < x + w - 3 && i < W; i++) for (int y = H - h; y < H; y++) if (y >= 0) wall0[y * W + i] = i % 5 > 0 && i % 5 < 4 && y % 7 > 1 && y % 7 < 6 && unit(hash3(i / 5, y / 7, 3)) < .42f ? 2 : 1;
        x += w;
    }
    nbricks = 0; for (int i = 0; i < N; i++) if (wall0[i]) { bricks[nbricks++] = i; if (wall0[i] == 2) wins0[i / W * RW + (i % W >> 5)] |= 1u << (i % W & 31); }
    qsort(bricks, nbricks, 4, sooner);    // the outline goes in this order
    for (int i = 0; i < 512; i++) { uint16_t c = tone565(i / 128.0f, i / 128.0f, i / 128.0f); tone9[0][i] = c & 0xf800; tone9[1][i] = c & 0x07e0; tone9[2][i] = c & 31; }
    for (int i = 0; i < 400; i++) crack[i] = (int)(22 * expf(-sqrtf(i * 256.0f) / 330));
    return true;
}
void sand_start(const uint16_t* last) {
    memcpy(pic, last, N * 2); for (int j = 0; j < N; j++) going[j] = last[order[j] & 0xffffff];    // the colours in the order they go
    memset(grid, 0xff, N * 2); memcpy(wall, wall0, N); memset(buf, 0, N * 4); make_bits(true); memset(rows_, 0, H * RW * 4); memcpy(wins, wins0, H * RW * 4);
    ng = done = tick = gone = 0; hole_t = 0; seeds[0] = 0x1234567u; seeds[1] = 0x89abcdeu; seeds[2] = 0x5bd1e995u; clean = false; memset(work_, 0, sizeof work_);
}
static void moves(float a, bool shine) {   // where each shard's pixels go at `a`: X = W/2 + (xx x + xy y + x0) / (1 - depth)
    for (int s = 0; s < NS; s++) {
        const shard_t* q = &sh[s]; move_t* m = &mv[s]; float b = maxf(0, a - q->delay), A = q->wa * b, B = q->wb * b, c, n, ca, sa; sincos_fast(B, &n, &c); sincos_fast(A, &sa, &ca);
        float ux = q->ax * c + q->ay * n, uy = -q->ax * n + q->ay * c, ox = -q->ay * c + q->ax * n, oy = q->ay * n + q->ax * c;  // along, off of (x, y)
        float px = q->x + q->vx * b - W / 2, py = q->y + q->vy * b + 66 * b * b - H / 2;
        m->xx = ux * q->ax - ox * ca * q->ay; m->xy = uy * q->ax - oy * ca * q->ay; m->yx = ux * q->ay + ox * ca * q->ax; m->yy = uy * q->ay + oy * ca * q->ax;
        m->x0 = px - m->xx * q->x - m->xy * q->y; m->y0 = py - m->yx * q->x - m->yy * q->y;
        m->dx = -ox * sa / 420; m->dy = -oy * sa / 420; m->d0 = 1 - q->vz * b * .42f - m->dx * q->x - m->dy * q->y;
        m->glint = shine && b > 0 ? (int)(7 * powf(fabsf(sinf(A + 1.1f)), 26)) : 0;
    }
}
INLINE int fl(float x) { return (int)(x + 1024) - 1024; }
static struct { int gx, gy, down[2], side[2][2][2]; } D;       // this step's down, and the ways to slide
INLINE bool shut(bool up, int x, int y) { uint32_t m; int i = bit_of(up, x, y, &m); return full[i] & m; }    // up to one cell outside
INLINE void fall(bool up, int x, int y, uint32_t* sd) {
    const int c = y * W + x;
    int id = grid[c]; grain* p = &g[id]; int vx = p->vx + D.gx, vy = p->vy + D.gy; const int top = 5 * 256;
    vx = vx > top ? top : vx < -top ? -top : vx; vy = vy > top ? top : vy < -top ? -top : vy;
    float fx = vx * (1 / 256.0f), fy = vy * (1 / 256.0f), nx = p->x + fx, ny = p->y + fy; int ax = abs(vx), ay = abs(vy), n = ((ax > ay ? ax : ay) >> 8) + 1, ox = x, oy = y; bool hit = false;
    static const float part[8] = {1, 1, 1.0f / 2, 1.0f / 3, 1.0f / 4, 1.0f / 5, 1.0f / 6, 1.0f / 7};    // n is 6 at most
    float in = part[n], sx = p->x, sy = p->y; fx *= in; fy *= in;
    for (int k = 0; k < n; k++) { sx += fx; sy += fy; int qx = fl(sx), qy = fl(sy); if (qx == x && qy == y) continue; if (shut(up, qx, qy)) { hit = true; break; } x = qx; y = qy; }
    if (hit) {
        uint32_t r = *sd; r ^= r << 13; r ^= r >> 17; r ^= r << 5; *sd = r; int f = r & 1; bool ok = false;
        for (int j = 0; j < 2 && !ok; j++, f ^= 1) for (int m = 0; m < 2 && !ok; m++) {
            if (m && (r >> (8 + 8 * j) & 255) > 90) continue;
            int qx = x + D.side[f][m][0], qy = y + D.side[f][m][1]; if (!shut(up, qx, qy)) { x = qx; y = qy; ok = true; }
        }
        if (ok) { vx = vx * 5 >> 3; vy = vy * 5 >> 3; } else { vx /= 10; vy /= 10; }
        p->x = x + .5f; p->y = y + .5f;
    } else { p->x = nx; p->y = ny; int qx = fl(nx), qy = fl(ny); if (qx != x || qy != y) { p->x = x + .5f; p->y = y + .5f; } }
    p->vx = vx; p->vy = vy;
    if (x != ox || y != oy) { grid[c] = NONE; grid[y * W + x] = id;
        __atomic_fetch_and(&rows_[oy * RW + (ox >> 5)], ~(1u << (ox & 31)), __ATOMIC_RELAXED); __atomic_fetch_or(&rows_[y * RW + (x >> 5)], 1u << (x & 31), __ATOMIC_RELAXED);    // the other core can be in this word
        uint32_t m; int i = bit_of(up, ox, oy, &m); full[i] &= ~m; held[i] &= ~m; i = bit_of(up, x, y, &m); full[i] |= m; held[i] |= m; }
}
static void let_go(int k) {    // the pixels whose time has come
    move_t* m; float a = k / 60.0f; static move_t was[NS]; if (first[k] == first[k + 1]) return;
    moves(a - 1 / 60.0f, false); memcpy(was, mv, sizeof was); moves(a, false);
    for (uint32_t j = first[k]; j < first[k + 1]; j++) {
        int c = going[j]; if ((c >> 11) + (c >> 5 & 63) + (c & 31) < 21 || ng >= NG) continue;  // the dark is air
        const int i = order[j] & 0xffffff, sn = order[j] >> 24; float x = i % W, y = i / W; m = &mv[sn]; float d = 1 / maxf(.25f, m->d0 + m->dx * x + m->dy * y), X = W / 2 + (m->xx * x + m->xy * y + m->x0) * d, Y = H / 2 + (m->yx * x + m->yy * y + m->y0) * d;
        m = &was[sn]; d = 1 / maxf(.25f, m->d0 + m->dx * x + m->dy * y); float X2 = W / 2 + (m->xx * x + m->xy * y + m->x0) * d, Y2 = H / 2 + (m->yx * x + m->yy * y + m->y0) * d;
        if (X < 0 || X >= W || Y >= H || Y < -200) continue;
        int qx = (int)X, qy = Y < 0 ? 0 : (int)Y; for (int n = 0; n < 40 && qy > 0 && solid(qx, qy); n++) qy--;
        if (solid(qx, qy)) continue;
        g[ng] = (grain){qx + .5f, qy + .5f, (int)(clampf(X - X2, -4, 4) * 150), (int)(clampf(Y - Y2, -4, 4) * 150), hash(i)}; col[ng] = c; grid[qy * W + qx] = ng++; put(qx, qy); rows_[qy * RW + (qx >> 5)] |= 1u << (qx & 31);
    }
}
static HOT void sort(void) {    // neighbours in the picture become neighbours in memory
    int n = 0;
    for (int l = 0; l < (upright ? H : W); l++) for (int w = 1; w < words - 1; w++) for (uint32_t m = held[(l + 1) * words + w]; m; m &= m - 1) {
        int k = (w - 1) * 32 + __builtin_ctz(m), c = upright ? l * W + k : k * W + l, id = grid[c]; g2[n] = g[id]; col2[n] = col[id]; grid[c] = n++;
    }
    grain* a = g; g = g2; g2 = a; uint16_t* b = col; col = col2; col2 = b;
}
INLINE uint32_t beside(const uint32_t* p, int d) { return d > 0 ? p[0] >> 1 | p[1] << 31 : d < 0 ? p[0] << 1 | p[-1] >> 31 : p[0]; }
// Both cores let the grains fall. Core 1 takes the words right of a strip of two; core 0 those left of
// it, and the strip itself LAG lines behind both. A grain reaches 6 cells at most, so what one core
// touches is never what the other does, and the result does not depend on which one is faster.
#define LAG 13
static int cut, dl[5], dk[5]; static volatile int right_at;    // right_at: the lines that core 1 has done
INLINE void line(bool up, int j, int from, int to, uint32_t* sd) {
    const int lines = up ? H : W, l = (up ? gy : gx) > 0 ? lines - 1 - j : j; const bool f = (tick ^ j) & 1; const uint32_t *s = full + (l + 1) * WORDS(up), *a = todo_ + (l + 1) * WORDS(up);
    for (int v = from; v <= to; v++) {
        const int w = f ? v : from + to - v; uint32_t left = a[w], n = 0;
        while (left) {                  // again after each grain: it can make room for the next
            uint32_t m = left & ~(beside(s + w + dl[0], dk[0]) & beside(s + w + dl[1], dk[1]) & beside(s + w + dl[2], dk[2]) & beside(s + w + dl[3], dk[3]) & beside(s + w + dl[4], dk[4]));
            if (!m) break;
            int b = f ? __builtin_ctz(m) : 31 - __builtin_clz(m), k = (w - 1) * 32 + b; left &= f ? ~((2u << b) - 1) : (1u << b) - 1; n++;
            fall(up, up ? k : l, up ? l : k, sd);
        }
        work_[w] += n;
    }
}
INLINE void share(bool up, int core) {
    const int lines = up ? H : W; uint32_t sd = seeds[core];
    if (core) for (int j = 0; j < lines; j++) { line(up, j, cut + 2, WORDS(up) - 2, &sd); __atomic_store_n(&right_at, j + 1, __ATOMIC_RELEASE); }
    else {
        int s = 0; uint32_t sm = seeds[2];    // the strip's own: which core is ahead must not matter
        for (int j = 0; j < lines; j++) { line(up, j, 1, cut - 1, &sd); while (s + LAG <= j + 1 && __atomic_load_n(&right_at, __ATOMIC_ACQUIRE) >= s + LAG) line(up, s++, cut, cut + 1, &sm); }
        for (; s < lines; s++) { int need = s + LAG < lines ? s + LAG : lines; while (__atomic_load_n(&right_at, __ATOMIC_ACQUIRE) < need) {} line(up, s, cut, cut + 1, &sm); }
        seeds[2] = sm;
    }
    seeds[core] = sd;
}
static HOT void share_rows(int core) { share(true, core); }
static HOT void share_columns(int core) { share(false, core); }
static void grains(void) {
    bool up = fabsf(gy) > fabsf(gx); if (up != upright) make_bits(up);
    if (tick % SORT == 0) sort();
    tick = tick % 255 + 1; memcpy(todo_, held, BITS * 4);
    for (int i = 0; i < 5; i++) { const int* d = i ? D.side[(i - 1) >> 1][(i - 1) & 1] : D.down; dl[i] = d[up ? 1 : 0] * words; dk[i] = d[up ? 0 : 1]; }
    uint32_t all = 0, l = 0, best = ~0u; for (int w = 1; w < words - 1; w++) all += work_[w] += 40;    // 40: a word costs something too
    for (int c = 1; c < words - 2; l += work_[c++]) { uint32_t a = l + work_[c] + work_[c + 1], m = a > all - a ? a : all - a; if (m < best) best = m, cut = c; }
    memset(work_, 0, sizeof work_); right_at = 0; plat_both(up ? share_rows : share_columns);
}
static void step(float t) {
    int want = (int)((minf(t, T_HOLE) - T_BREAK) * 60), todo = want - done; if (todo <= 0) return;
    for (; done < want; done++) if (done < STEPS) let_go(done);
    if (t > T_TILT - 2 * BEAT && t < T_TILT + 1) { uint32_t lim = (uint32_t)(minf(1, (t - T_TILT + 2 * BEAT) / (2 * BEAT)) * 0x1000000); for (; gone < nbricks && when(bricks[gone]) < lim; gone++) { int i = bricks[gone]; wall[i] = 0; wins[i / W * RW + (i % W >> 5)] &= ~(1u << (i % W & 31)); if (grid[i] == NONE) take_out(i % W, i / W); } }
    float d = 1.5707963f; if (t > T_TILT) d += smooth(0, 1, (t - T_TILT) / (2.7f * BAR)) * 5.6f;
    sincos_fast(d, &gy, &gx); D.gx = (int)(gx * 41); D.gy = (int)(gy * 41);
    D.down[0] = (int)lroundf(gx); D.down[1] = (int)lroundf(gy);
    for (int f = 0; f < 2; f++) for (int m = 0; m < 2; m++) { float s, c; sincos_fast(d + (f ? 1 : -1) * .785f * (m + 1), &s, &c); D.side[f][m][0] = (int)lroundf(c); D.side[f][m][1] = (int)lroundf(s); }
    if (todo > 3) todo = 3;    // late: the sand falls slower, and the picture comes
    while (todo--) grains();
}
// ---- drawing ----
static HOT void glass(int core) {      // one crack, then all of it, in silence
    (void)core; float b = T - T_HIT, r = b < BEAT ? 46 * smooth(0, .07f, b) : 46 + 460 * smooth(0, .10f, b - BEAT), fl0 = expf(-b * 22) * .9f + (b > BEAT ? expf(-(b - BEAT) * 20) * .5f : 0);
    int r2 = (int)(r * r), k = (int)(31 * clampf(fl0, 0, 1)); uint16_t fl1 = k << 11 | k << 6 | k;
    for (int y; (y = TAKE()) < H;) for (int x = 0, i = y * W; x < W; x++, i++) {
        int d = (x - (int)CX) * (x - (int)CX) + (y - (int)CY) * (y - (int)CY); uint32_t c = pic[i];
        if (d < r2) {
            int q = tint[shard[i]]; if (q > 32) c = add565(c, (c >> 3) & 0x18e3); else c = (((c >> 11) * q >> 5) << 11) | (((c >> 5 & 63) * q >> 5) << 5) | ((c & 31) * q >> 5);
            if ((x < W - 1 && shard[i] != shard[i + 1]) || (y < H - 1 && shard[i] != shard[i + W])) { int e = crack[d >> 8 > 399 ? 399 : d >> 8]; c = add565(c, e << 11 | e << 6 | e); }
        }
        out_[i] = add565(c, fl1);
    }
}
static HOT void shards(int core) {     // depth and colour in one word, so two cores can share the picture
    (void)core; for (int y; (y = TAKE()) < H;) for (int x = 0, i = y * W; x < W; x++, i++) if (rel[i] >= done) {
        const move_t* m = &mv[shard[i]]; float d = 1 / maxf(.25f, m->d0 + m->dx * x + m->dy * y); int X = fl(W / 2 + (m->xx * x + m->xy * y + m->x0) * d), Y = fl(H / 2 + (m->yx * x + m->yy * y + m->y0) * d), n = d > 2 ? d > 3 ? d > 3.9f ? 5 : 4 : 3 : 2;
        if (X >= W || Y >= H || X <= -n || Y <= -n) continue;
        uint32_t c = pic[i]; if (m->glint) c = add565(c, m->glint << 11 | m->glint << 6 | m->glint);
        c |= (uint32_t)(int)(d * 8000) << 16;
        for (int v = Y < 0 ? 0 : Y; v < Y + n && v < H; v++) for (int u = X < 0 ? 0 : X; u < X + n && u < W; u++) if (c > buf[v * W + u]) buf[v * W + u] = c;
    }
}
static HOT void settle(int core) {     // shards, grains and the outline to the picture; and the buffer is clean again
    (void)core; int k = (int)(32 * (.70f + .24f * kick(T))), win = (int)(256 * smooth(0, .8f * BAR, T - T_BREAK - 2 * BAR)), wk = (int)(win * (.62f + .38f * kick(T))) >> 3; uint16_t wc = (31 * wk >> 5) << 11 | (46 * wk >> 5) << 5 | (12 * wk >> 5);
    for (int q; (q = TAKE()) < H / 4;) {
        for (int y = q * 4; y < q * 4 + 4; y++) for (int w = 0; w < RW; w++) {
            int i = y * W + w * 32; const int e = i + (w == RW - 1 ? W - 32 * (RW - 1) : 32);
            if (!(rows_[y * RW + w] | (wc ? wins[y * RW + w] : 0))) {    // no grain and no window in these 32
                if (clean) memset(out_ + i, 0, (size_t)(e - i) * 2); else for (; i < e; i++) { uint32_t c = buf[i]; if (c) buf[i] = 0; out_[i] = c; }
                continue;
            }
            for (; i < e; i++) {
            uint32_t c = 0; if (!clean && buf[i]) { c = buf[i] & 0xffff; buf[i] = 0; }
            if (grid[i] != NONE) { uint32_t p = col[grid[i]]; int r = (p >> 11) * k >> 5, gr = (p >> 5 & 63) * k >> 5, b = (p & 31) * k >> 5; c = add565(c, (r > 31 ? 31 : r) << 11 | (gr > 63 ? 63 : gr) << 5 | (b > 31 ? 31 : b)); }
            else if (wall[i] == 2) c = add565(c, wc);
            out_[i] = c;
            }
        }
        glow_tile(out_ + q * 4 * W, W, 0, q * 4, W, 4);
    }
}
static struct { float pull, hold, p, R, e, n; } O;
INLINE void light(int x, int y, uint32_t c) { if ((unsigned)x >= W || (unsigned)y >= H) return; uint32_t v = buf[y * W + x] + c, o = v & G9; if (o) v = (v | (o - (o >> 9))) & ~G9; buf[y * W + x] = v; }
static HOT void swirl(int core) {      // a disc seen from low: the height counts FLAT times. Turn, and shrink
    (void)core; for (int b; (b = TAKE() * 256) < ng;) for (int i = b; i < b + 256 && i < ng; i++) {
        grain* q = &g[i]; if (q->x < -900) continue;
        float dx = q->x - W / 2, dy = (q->y - H / 2) * FLAT, r = sqrtf(dx * dx + dy * dy) + .01f, h1 = (float)(int)(q->h & 1023) * (1 / 1024.0f), h2 = (float)(int)(q->h >> 10 & 1023) * (1 / 1024.0f);
        float w = O.n * O.pull * minf(.19f, 6.5f / (r + 8)) * (.55f + .9f * h1), k = 1 - O.n * O.pull * (.006f + .9f / (r + 30)) * (.6f + .8f * h2), s, c; if (k < .5f) k = .5f;
        sincos_fast(w, &s, &c); float X = (dx * c - dy * s) * k, Y = (dx * s + dy * c) * k * (1 / FLAT);
        q->x = W / 2 + X + q->vx * O.hold; q->y = H / 2 + Y + q->vy * O.hold;
        if (r < RIN && T - T_HOLE > .5f) { q->x = -1000; continue; }
        dx = q->x - W / 2; dy = q->y - H / 2; float ry = dy * FLAT, r2 = sqrtf(dx * dx + ry * ry) + 1, ir = 1 / r2, hot = minf(46 * ir, 1.3f) * O.p, side = 1 - .55f * O.p * dx * ir, a = 1 - hot * .5f;
        static const float li[32] = {0,.0035f,.0106f,.0204f,.0326f,.0469f,.0632f,.0814f,.1014f,.1233f,.1469f,.1722f,.1992f,.228f,.2584f,.2906f,.3244f,.3599f,.3971f,.436f,.4766f,.519f,.5631f,.609f,.6567f,.7062f,.7577f,.811f,.8662f,.9235f,.9828f,1.0442f};
        uint32_t cc = col[i]; float cr = li[cc >> 11] * a + hot * .95f, cg = li[cc >> 6 & 31] * a + hot * .52f, cb = li[cc & 31] * a + hot * .22f;
        #define L9(m) ((uint32_t)(int)(cr * (m) + .5f) << 20 | (uint32_t)(int)(cg * (m) + .5f) << 10 | (uint32_t)(int)(cb * (m) + .5f))
        if (dy >= 0 || dx * dx + dy * dy >= O.R * O.R) { float m = 128 * O.n * (.30f - .15f * O.p) * side; light(fl(q->x), fl(q->y), L9(m)); }
        if (r2 < 95 && O.R > 5) {      // the far side, its light bent over the top of the hole and under it
            float u = dx * ir, v = sqrtf(maxf(0, 1 - u * u)), f = O.n * O.p * 128;
            if (dy < 0) { float qq = O.R + 1.5f + maxf(0, r2 - RIN) * .20f, m = f * .15f * side * (1 - smooth(60, 95, r2)); light(fl(W / 2 + u * qq), fl(H / 2 - v * qq), L9(m)); }
            else if (r2 < 70) { float qq = O.R + 1 + (r2 - RIN) * .06f, m = f * .07f; light(fl(W / 2 + u * qq), fl(H / 2 + v * qq), L9(m)); }
        }
    }
}
static int fades;
static HOT void fade(int core) {       // the trails, and the hole; not over the disc's near side
    (void)core; for (int y; (y = TAKE()) < H;) {
        uint32_t* p = buf + y * W;
        for (int x = 0; x < W; x++) { uint32_t v = p[x]; if (!v) continue; for (int k = 0; k < fades; k++) v = v - ((v + 0x00300c03u) >> 2 & 0x07f1fc7fu) + (v >> 4 & 0x01f07c1fu); p[x] = v; }
        float dy = y + .5f - H / 2, w2 = O.R * O.R - dy * dy; if (w2 <= 0) continue;
        int w = (int)sqrtf(w2); for (int x = W / 2 - w; x < W / 2 + w; x++) { float dx = x + .5f - W / 2; if (dy < sqrtf(maxf(0, RIN * RIN - dx * dx)) / FLAT - 1) p[x] = 0; }
    }
}
static HOT void show(int core) {
    (void)core; float e = O.e, f = e > 0 ? expf(-(e - .28f) * (e - .28f) * 260) : 0; int dim = e > .30f ? (int)(256 * expf(-(e - .30f) * 9)) : 256;
    for (int q; (q = TAKE()) < H / 4;) {
        for (int y = q * 4; y < q * 4 + 4; y++) {
            uint32_t* p = buf + y * W; uint16_t* o = out_ + y * W; float dy = y - H / 2, fy = f * expf(-dy * dy / 6) * 2; const bool plain = !(fy > .02f); const uint16_t black = tone9[0][0] | tone9[1][0] | tone9[2][0];
            for (int x = 0; x < W; x++) { uint32_t v = p[x]; if (!v && plain) { o[x] = black; continue; } int r = v >> 20 & 511, a = v >> 10 & 511, b = v & 511; if (dim < 256) r = r * dim >> 8, a = a * dim >> 8, b = b * dim >> 8;
                if (fy > .02f) { float dx = x - W / 2, k = fy * expf(-dx * dx / 9000) * 128; r += (int)k; a += (int)(k * .8f); b += (int)(k * .6f); r = r > 511 ? 511 : r; a = a > 511 ? 511 : a; b = b > 511 ? 511 : b; }
                o[x] = tone9[0][r] | tone9[1][a] | tone9[2][b]; }
        }
        glow_tile(out_ + q * 4 * W, W, 0, q * 4, W, 4);
    }
}
void sand_draw(uint16_t* out, float t) {
    int64_t a = plat_us(), b = a; out_ = out; T = t;
    if (t < T_BREAK) both(glass);
    else if (t < T_HOLE) {
        step(t); b = plat_us(); float s = t - T_BREAK;
        if (done < STEPS) { moves(s, true); both(shards); }
        both(settle); clean = done >= STEPS;
    } else {
        if (hole_t == 0) { step(T_HOLE); hole_t = T_HOLE; memset(buf, 0, N * 4); }
        O.n = clampf((t - hole_t) * 60, .25f, 6); hole_t = t; float s = t - T_HOLE; O.pull = smooth(0, 1.6f * BAR, s); O.hold = expf(-s * 2.2f) * O.n / 256;
        O.p = smooth(T_HOLE + BEAT, T_HOLE + 5 * BEAT, t); O.e = t - (T_END - 3 * BEAT); O.R = RHOLE * O.p * (O.e > 0 ? expf(-O.e * 9) : 1); fades = (int)(O.n + .5f); if (fades < 1) fades = 1;
        both(fade); both(swirl); b = plat_us(); both(show);
    }
    if (t >= T_BREAK) glow_blur();
    stats.step = b - a; stats.draw = plat_us() - b; stats.grains = ng;
}
