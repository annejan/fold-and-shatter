// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// The city that folds into a tube. Made for the ESP32-P4: both cores take rows of houses and set up
// triangles, then both take tiles of 80x48 and draw them in their own RAM. A texel is a number of 6
// bits; a palette for each picture turns it into a colour, with the light, the beat and the fog in it.
#include "take.h"
#define R0 60.0f
#define HALF (R0 * 3.14159265f)
#define CANAL 12.0f
#define COLS 8
#define CW ((HALF - CANAL) / COLS)
#define CZ 24.0f
#define FAR 540.0f
#define ROWS 24
#define NEAR 0.5f
#define TW 80
#define TH 48
#define TX (W / TW)
#define TY (H / TH)
#define TILES 25        // at the full size
#define MAX_TRIS 4400   // each core; one can end up with most of the rows
#define MAX_REFS 9000
#define MAX_DOTS 1200
#define FLOOR 3.3f
#define DEPTH 268435456.0f
enum { M_STREET = 16, M_WATER, M_MIRROR, MATS = M_MIRROR + 4 };
enum { X_WALL, X_ROOF, X_STREET, X_WATER, TEXS };
typedef struct { float x, y, z, u, v; } vtx;             // the eye's space
typedef struct { float X, Y, q, u, v; } sv;              // the screen's, u and v over z
typedef struct {
    float m[3], c[3], qx, qy, q0, ux, uy, u0, vx, vy, v0, qm;    // qm: the nearest corner
    int16_t x0, x1, y0, y1; uint8_t mat, tex, left, bias;
} tri_t;
typedef struct { uint16_t tri, next; } ref_t;
typedef struct { int16_t x, y; uint8_t r; uint16_t c, next; float q; } dot_t;
typedef struct {
    tri_t* tris; ref_t* refs; dot_t* dots; int nt, nr, nd, lost;
    uint16_t head[TILES], tail[TILES], dhead[TILES];
    int32_t* zb; uint16_t* cb;
} core_t;
static core_t C[2];
static uint16_t* pal;                 // [mat][fog 16][64]
static uint8_t* tex[TEXS][4]; static uint8_t lu[TEXS], lv[TEXS];
static uint8_t fogt[256], mips_[2][256]; static const uint8_t* mipt = mips_[0];    // the mip for a depth: at the full size, and at the small one
static struct { float t, z, fold, closed, water, level, beat, tube, tws, bends, ex, ey, ax[3], ay[3], az[3], fog[3]; int sky; uint16_t skyt[64]; int c0, rows; } F;
// The size of the pictures now, and its focal length: W and H are these from here on
static int pw = W, ph = H; static float fl_ = 235.0f;
#undef W
#undef H
#define W pw
#define H ph
#define FL fl_
void city_size(int w, int h) { pw = w; ph = h; fl_ = 235.0f * w / 400; mipt = mips_[w != 400]; }
static uint16_t* out_;
static volatile int next_;
#define TAKE() __atomic_fetch_add(&next_, 1, __ATOMIC_RELAXED)

uint16_t tone565(float r, float g, float b) {
    float c[3] = {r, g, b};
    for (int i = 0; i < 3; i++) { float v = c[i]; v = v / (1 + .28f * v) * 1.15f; v = clampf(v, 0, 1); c[i] = powf(v, .62f); }
    return (uint16_t)((int)(c[0] * 31 + .5f) << 11 | (int)(c[1] * 63 + .5f) << 5 | (int)(c[2] * 31 + .5f));
}
static uint8_t curve[1025];           // the same curve for a table index, 0 to 255
INLINE uint16_t tone(float r, float g, float b) {
    int R = curve[(int)(minf(r, 1.999f) * 512)], G = curve[(int)(minf(g, 1.999f) * 512)], B = curve[(int)(minf(b, 1.999f) * 512)];
    return R >> 3 << 11 | G >> 2 << 5 | B >> 3;
}

// ---- the camera's way ----
INLINE float path_x(float z) { float a, b, c; sincos_fast(z * .0072f, &a, &c); sincos_fast(z * .017f + 1, &b, &c); return F.bends * (34 * a + 13 * b); }
INLINE float path_y(float z) { float a, c; sincos_fast(z * .0091f + 2, &a, &c); return F.bends * 20 * a; }
static float dist_at(float t) { float a = maxf(0, t - T_FOLD), b = maxf(0, t - T_TUBE), c = maxf(0, t - (T_HIT - 2 * BAR)); return 46 * t + 1.6f * a * a + 2.4f * b * b + 9 * c * c; }

typedef struct { float k, r, c, s, px, py, z; } slice_t;       // all that a z has for its points
static void slice(slice_t* s, float dz) {
    float front = mixf(800, -260, smooth(T_FOLD, T_TUBE + BAR, F.t));
    s->k = smooth(front - 60, front + 240, dz) * F.fold / R0; s->r = s->k > 1e-5f ? 1 / s->k : 0;
    sincos_fast(dz * F.tws, &s->s, &s->c);
    s->px = path_x(F.z + dz) * F.tube - F.ex; s->py = R0 + path_y(F.z + dz) * F.tube - F.ey; s->z = dz;
}
typedef struct { const slice_t* s; float sn, cs, x; } post_t;  // an upright line at x in a slice
INLINE void post(post_t* p, const slice_t* s, float x) { p->s = s; p->x = x; p->sn = 0; p->cs = 1; if (s->r > 0) sincos_fast(x * s->k, &p->sn, &p->cs); }
INLINE void point(vtx* v, const post_t* p, float y) {
    const slice_t* s = p->s; float X = p->x, Y = y;
    if (s->r > 0) { X = (s->r - y) * p->sn; Y = s->r - (s->r - y) * p->cs; }
    Y -= R0; float x = X * s->c - Y * s->s + s->px, yy = X * s->s + Y * s->c + s->py, z = s->z;
    v->x = x * F.ax[0] + yy * F.ax[1] + z * F.ax[2]; v->y = x * F.ay[0] + yy * F.ay[1] + z * F.ay[2]; v->z = x * F.az[0] + yy * F.az[1] + z * F.az[2];
}

// ---- triangles ----
INLINE void project(sv* s, const vtx* v) { float q = 1 / v->z; s->X = W / 2 + v->x * FL * q; s->Y = H / 2 - v->y * FL * q; s->q = q; s->u = v->u * q; s->v = v->v * q; }
static HOT void setup(core_t* k, const sv* a, const sv* b, const sv* c, int mat, int texture, int bias) {
    const sv* p[3] = {a, b, c};
    float x0 = minf(a->X, minf(b->X, c->X)), x1 = maxf(a->X, maxf(b->X, c->X)), y0 = minf(a->Y, minf(b->Y, c->Y)), y1 = maxf(a->Y, maxf(b->Y, c->Y));
    if (x1 <= .5f || x0 >= W - .5f || y1 <= .5f || y0 >= H - .5f) return;
    int Y0 = ceili(maxf(y0, 0) - .5f), Y1 = ceili(minf(y1, H) - .5f) - 1, X0 = ceili(maxf(x0, 0) - .5f), X1 = ceili(minf(x1, W) - .5f) - 1;
    if (Y0 < 0) Y0 = 0;
    if (X0 < 0) X0 = 0;
    if (Y0 > Y1 || X0 > X1) return;
    float dx1 = b->X - a->X, dy1 = b->Y - a->Y, dx2 = c->X - a->X, dy2 = c->Y - a->Y, area = dx1 * dy2 - dx2 * dy1;
    if (area < 1e-4f && area > -1e-4f) return;
    if (k->nt >= MAX_TRIS) { k->lost++; return; }
    tri_t* t = &k->tris[k->nt]; float ia = 1 / area;
#define PLANE(f, gx, gy, g0) do { float d1 = b->f - a->f, d2 = c->f - a->f; t->gx = (d1 * dy2 - d2 * dy1) * ia; t->gy = (d2 * dx1 - d1 * dx2) * ia; t->g0 = a->f - t->gx * a->X - t->gy * a->Y; } while (0)
    PLANE(q, qx, qy, q0); PLANE(u, ux, uy, u0); PLANE(v, vx, vy, v0);
    t->left = 0;
    for (int i = 0; i < 3; i++) {
        const sv *s = p[i], *e = p[i == 2 ? 0 : i + 1], *o = p[i == 0 ? 2 : i - 1];
        if (s->Y > e->Y || (s->Y == e->Y && s->X > e->X)) { const sv* w = s; s = e; e = w; }   // the same sums for both sides of an edge
        float dy = e->Y - s->Y;
        if (dy < 1e-5f) { t->m[i] = 0; t->c[i] = 1e6f; continue; }
        float m = (e->X - s->X) / dy; t->m[i] = m; t->c[i] = s->X - m * s->Y;
        if (o->X > m * o->Y + t->c[i]) t->left |= 1 << i;
    }
    t->x0 = X0; t->x1 = X1; t->y0 = Y0; t->y1 = Y1; t->qm = maxf(a->q, maxf(b->q, c->q)); t->mat = mat; t->tex = texture; t->bias = bias;
    int n = k->nt++;
    for (int ty = Y0 / TH; ty <= Y1 / TH; ty++) for (int tx = X0 / TW; tx <= X1 / TW; tx++) {
        if (k->nr >= MAX_REFS) { k->lost++; return; }
        int i = ty * TX + tx, r = k->nr++; k->refs[r] = (ref_t){n, 0xffff};
        if (k->head[i] == 0xffff) k->head[i] = r; else k->refs[k->tail[i]].next = r;
        k->tail[i] = r;
    }
}
// four corners in order; sees: +1 or -1, which way round it looks at us
static HOT void quad(core_t* k, vtx* v, int sees, int mat, int texture, int bias) {
    int in = 0; for (int i = 0; i < 4; i++) in += v[i].z > NEAR;
    if (!in) return;
    sv s[8]; int n = 0;
    if (in == 4) {
        for (int i = 0; i < 4; i++) project(&s[i], &v[i]);
        n = 4;
        float a = (s[2].X - s[0].X) * (s[3].Y - s[1].Y) - (s[3].X - s[1].X) * (s[2].Y - s[0].Y);
        if (a * sees <= 0) return;
    } else {
        float a[3] = {v[1].x - v[0].x, v[1].y - v[0].y, v[1].z - v[0].z}, b[3] = {v[2].x - v[0].x, v[2].y - v[0].y, v[2].z - v[0].z};
        float d = (a[1] * b[2] - a[2] * b[1]) * v[0].x + (a[2] * b[0] - a[0] * b[2]) * v[0].y + (a[0] * b[1] - a[1] * b[0]) * v[0].z;
        if (d * sees >= 0) return;
        for (int i = 0; i < 4; i++) {
            const vtx *p = &v[i], *q = &v[(i + 1) & 3];
            if (p->z > NEAR) project(&s[n++], p);
            if ((p->z > NEAR) != (q->z > NEAR)) { float t = (NEAR - p->z) / (q->z - p->z); vtx w = {mixf(p->x, q->x, t), mixf(p->y, q->y, t), NEAR, mixf(p->u, q->u, t), mixf(p->v, q->v, t)}; project(&s[n++], &w); }
        }
    }
    for (int i = 2; i < n; i++) setup(k, &s[0], &s[i - 1], &s[i], mat, texture, bias);
}
// a wall between two posts, h high: its corners at the ground (g), at the roof (r) and, with floors that are the level
// meter under them, `cut` under the roof (c)
static HOT void wall(core_t* k, const vtx* g0, const vtx* g1, const vtx* r0, const vtx* r1, const vtx* c0_, const vtx* c1_, float h, float cut, float len, int sees, int mat, int shift, int bias) {
    float u0 = shift * 8, u1 = u0 + len * (8 / 2.7f);
    vtx t0 = *r0, t1 = *r1, b0 = *g0, b1 = *g1;
    if ((t0.z < NEAR && t1.z < NEAR && b0.z < NEAR && b1.z < NEAR)) return;
#define UV(p, uu, d) ((p).u = (uu), (p).v = (d) * (8 / FLOOR))
    UV(t0, u0, 0); UV(t1, u1, 0); UV(b0, u0, h); UV(b1, u1, h);
    if (c0_) {
        vtx c0 = *c0_, c1 = *c1_; UV(c0, u0, cut); UV(c1, u1, cut);
        if (cut > 0) { vtx q[4] = {c0, c1, t1, t0}; quad(k, q, sees, mat, X_WALL, bias); }
        vtx q[4] = {b0, b1, c1, c0}; quad(k, q, sees, mat + 1, X_WALL, bias);
    } else { vtx q[4] = {b0, b1, t1, t0}; quad(k, q, sees, mat, X_WALL, bias); }
}
INLINE int outside(const vtx* v) {      // the edges of the picture that it is past, with a pixel to spare; 16: behind us
    const float x = v->x * FL, y = v->y * FL, mx = (W / 2 + 1) * v->z, my = (H / 2 + 1) * v->z;
    return (x < -mx) | (x > mx) << 1 | (y < -my) << 2 | (y > my) << 3 | (v->z <= NEAR) << 4;
}
static void box(core_t* k, const slice_t* s0, const slice_t* s1, float x0, float x1, float y0, float y1, uint32_t seed, int mirror) {
    uint32_t h = hash(seed); int edge = (h >> 5) % 9 < 5 ? 0 : 1 + (h >> 9) % 3, mat = mirror ? M_MIRROR + edge : edge * 4, sgn = mirror ? -1 : 1;
    post_t p[4]; post(&p[0], s0, x0); post(&p[1], s0, x1); post(&p[2], s1, x1); post(&p[3], s1, x0);
    float lit = mirror ? 0 : (y1 - y0) * F.level * (.55f + .75f * unit(hash(seed + 1))), a = y0 * sgn, b = y1 * sgn; if (lit < 1.2f) lit = 0;
    float d = s1->z - s0->z; int side = mirror ? mat : mat + 2, out = 31;
    vtx g[4], r[4], c[4]; for (int i = 0; i < 4; i++) { point(&g[i], &p[i], a); point(&r[i], &p[i], b); out &= outside(&g[i]) & outside(&r[i]); }
    if (out) return;                    // all 8 corners are past the same edge
    float hi = fabsf(b - a), cut = hi; if (lit > 0) cut = maxf(0, FLOOR * (float)(int)((hi - lit) / FLOOR + 1));
    const bool two = cut < hi && !mirror; if (two) for (int i = 0; i < 4; i++) point(&c[i], &p[i], b - cut);
#define C(i) (two ? &c[i] : NULL)
    wall(k, &g[0], &g[1], &r[0], &r[1], C(0), C(1), hi, cut, x1 - x0, -sgn, mat, h & 15, 0);
    wall(k, &g[0], &g[3], &r[0], &r[3], C(0), C(3), hi, cut, d, sgn, side, h >> 12 & 15, 1);
    wall(k, &g[1], &g[2], &r[1], &r[2], C(1), C(2), hi, cut, d, -sgn, side, h >> 16 & 15, 1);
    if (!mirror) {
        vtx v[4]; for (int i = 0; i < 4; i++) { v[i] = r[i]; v[i].u = i == 1 || i == 2 ? 32 : 0; v[i].v = i > 1 ? 32 : 0; }
        quad(k, v, -1, mat, X_ROOF, 0);
    }
}
static void dot(core_t* k, const slice_t* s, float x, float y, uint16_t c, float size) {
    if (k->nd >= MAX_DOTS) return;
    post_t p; vtx v; post(&p, s, x); point(&v, &p, y); if (v.z < 2 || v.z > 330) return;
    float q = 1 / v.z, X = W / 2 + v.x * FL * q, Y = H / 2 - v.y * FL * q, r = clampf(size * FL * q, .8f, 9); 
    if (X < -r || Y < -r || X >= W + r || Y >= H + r) return;
    int R = (int)(r + .5f); if (R < 1) R = 1;
    float dim = 1 - v.z * (1 / 360.0f); c = ((int)((c >> 11) * dim) << 11) | ((int)((c >> 5 & 63) * dim) << 5) | (int)((c & 31) * dim);
    int x0 = (int)X - R, x1 = (int)X + R, y0 = (int)Y - R, y1 = (int)Y + R; if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= W) x1 = W - 1;
    if (y1 >= H) y1 = H - 1;
    for (int ty = y0 / TH; ty <= y1 / TH; ty++) for (int tx = x0 / TW; tx <= x1 / TW; tx++) { if (k->nd >= MAX_DOTS) return; int n = k->nd++; k->dots[n] = (dot_t){(int16_t)X, (int16_t)Y, R, c, k->dhead[ty * TX + tx], 1 / (v.z - 1)}; k->dhead[ty * TX + tx] = n; }
}
static void row(core_t* k, int c) {
    float z0 = c * CZ - F.z; if (z0 + CZ < -20) return;
    slice_t s0, s1, s2, s3, s4; slice(&s0, z0); slice(&s1, z0 + CZ);
    int cross = ((c % 6) + 6) % 6 == 0; bool far = z0 > 330;
    if (F.fold > 0 && s0.k * R0 > .12f) {      // the canal turns to light as the fold comes by
        float v0 = (c & 3) * 32.0f; v0 -= fmodf(F.t * 1.4f * 128, 128); post_t p[4]; vtx v[4];
        post(&p[0], &s0, -CANAL); post(&p[1], &s0, CANAL); post(&p[2], &s1, CANAL); post(&p[3], &s1, -CANAL);
        for (int i = 0; i < 4; i++) { point(&v[i], &p[i], -.4f); v[i].u = i == 1 || i == 2 ? 32 : 0; v[i].v = v0 + (i > 1 ? 32 : 0); }
        quad(k, v, -1, M_WATER, X_WATER, 0);
    }
    if (cross && F.t < T_TUBE + 2 * BAR) { slice(&s2, z0 + 8); slice(&s3, z0 + 14); box(k, &s2, &s3, -CANAL - 3, CANAL + 3, 3.6f, 5.0f, c * 977 + 5, 0); }
    for (int s = -1; s <= 1; s += 2) for (int j = 0; j < COLS; j++) {
        uint32_t h0 = hash3(c, j, s + 5); float a = CANAL + j * CW, g0 = s * a, g1 = s * (a + CW); const float m = 3.2f; if (g0 > g1) { float q = g0; g0 = g1; g1 = q; }
        post_t p[4]; vtx v[4]; post(&p[0], &s0, g0); post(&p[1], &s0, g1); post(&p[2], &s1, g1); post(&p[3], &s1, g0);
        for (int i = 0; i < 4; i++) { point(&v[i], &p[i], 0); v[i].u = i == 1 || i == 2 ? 32 : 0; v[i].v = i > 1 ? 32 : 0; }
        quad(k, v, -1, M_STREET, X_STREET, 0);
        if (cross) continue;
        float hh = 9 + 13 * unit(h0) + (unit(h0 >> 4) > .72f ? 19 : 0) + 1.2f * j; if (j == 0) hh = 8 + 9 * unit(h0);
        float end = CZ - (unit(h0 >> 7) > .6f ? 3 : .6f); slice(&s2, z0 + end);
        box(k, &s0, &s2, g0 + m, g1 - m, 0, hh, h0, 0);
        if (hh > 30 && !far) { slice(&s3, z0 + 4); slice(&s4, z0 + end - 4); box(k, &s3, &s4, g0 + m + 3, g1 - m - 3, hh, hh + 7, h0 + 9, 0); }
        if (j < 2 && z0 < 300 && s0.k * R0 <= .12f) box(k, &s0, &s2, g0 + m, g1 - m, 0, hh, h0, 1);
    }
    if (z0 < 300) for (int s = -1; s <= 1; s += 2) {
        for (int j = 0; j < COLS; j++) for (int i = 0; i < 2; i++) {
            float sp = i ? 34 : -26, z = fmodf(fmodf(sp * F.t + 91 * unit(hash3(c, j, s * 3 + i)), CZ) + CZ, CZ); if (z0 + z < 2) continue;
            slice(&s2, z0 + z); dot(k, &s2, s * (CANAL + j * CW) + (i ? 1.4f : -1.4f), .9f, i ? 0xF9A4 : 0xEF17, .75f);
        }
        slice(&s2, z0 + 12); dot(k, &s2, s * (CANAL + .6f), 4.2f, 0xEC8A, 1.1f);
    }
}
static HOT void setup_core(int core) {
    core_t* k = &C[core]; k->nt = k->nr = k->nd = k->lost = 0; memset(k->head, 0xff, sizeof k->head); memset(k->dhead, 0xff, sizeof k->dhead);
    for (int i; (i = TAKE()) < F.rows;) row(k, F.c0 + i);
}

// ---- tiles ----
static const float part8[8] = {0, 65536.0f, 65536.0f / 2, 65536.0f / 3, 65536.0f / 4, 65536.0f / 5, 65536.0f / 6, 65536.0f / 7};
#define FIX(a) ((int)(clampf(a, -9999, 9999) * 65536))
// The farthest depth in each block of 8x8 of a tile. The houses come near ones first, so most of what
// follows is behind them, and goes without a look at its pixels.
#define BW (TW / 8)
#define BH (TH / 8)
typedef struct { int32_t far[BW * BH]; uint8_t old[BW * BH]; } blocks_t;
static HOT int32_t farthest(const int32_t* z) {
    int32_t m = z[0];
    for (int y = 0; y < 8; y++, z += TW) { for (int x = 0; x < 8; x++) if (z[x] < m) m = z[x]; if (!m) break; }
    return m;
}
INLINE bool hidden(const tri_t* t, blocks_t* bl, const int32_t* zb, int tx, int ty, int x0, int x1, int y0, int y1) {
    float q = t->q0 + t->qx * (t->qx > 0 ? x1 + 1 : x0) + t->qy * (t->qy > 0 ? y1 + 1 : y0);
    int32_t zt = (int32_t)(clampf(minf(q, t->qm) * 1.0001f, 0, 7) * DEPTH) + 4096;    // room for the rounding
    for (int j = (y0 - ty) >> 3; j <= (y1 - ty) >> 3; j++) for (int i = (x0 - tx) >> 3; i <= (x1 - tx) >> 3; i++) {
        int b = j * BW + i; if (bl->far[b] >= zt) continue;
        if (!bl->old[b]) return false;
        bl->old[b] = 0; bl->far[b] = farthest(zb + j * 8 * TW + i * 8); if (bl->far[b] < zt) return false;
    }
    return true;
}
static HOT void fill(const tri_t* t, blocks_t* bl, int32_t* zb, uint16_t* cb, int tx, int ty) {
    int y0 = t->y0 > ty ? t->y0 : ty, y1 = t->y1 < ty + TH - 1 ? t->y1 : ty + TH - 1, x0 = t->x0 > tx ? t->x0 : tx, x1 = t->x1 < tx + TW - 1 ? t->x1 : tx + TW - 1;
    if (hidden(t, bl, zb, tx, ty, x0, x1, y0, y1)) return;
    bool drew = false;
    float lm[3] = {0, 0, 0}, lc[3] = {-1e6f, -1e6f, -1e6f}, rm[3] = {0, 0, 0}, rc[3] = {1e6f, 1e6f, 1e6f}; int nl = 0, nr = 0;    // the edges on each side; the others are far away
    for (int i = 0; i < 3; i++) if (t->left >> i & 1) { lm[nl] = t->m[i]; lc[nl++] = t->c[i]; } else { rm[nr] = t->m[i]; rc[nr++] = t->c[i]; }
    const float lm0 = lm[0], lc0 = lc[0], lm1 = lm[1], lc1 = lc[1], lm2 = lm[2], lc2 = lc[2], rm0 = rm[0], rc0 = rc[0], rm1 = rm[1], rc1 = rc[1], rm2 = rm[2], rc2 = rc[2];
    const uint16_t* pl = pal + t->mat * 1024; const int LU = lu[t->tex], LV = lv[t->tex], bias = t->bias, dzi = (int)(clampf(t->qx, -7, 7) * DEPTH); uint8_t* const* tx_ = tex[t->tex];
    for (int y = y0; y <= y1; y++) {
        float yc = y + .5f, l = maxf(maxf(tx, lm2 * yc + lc2), maxf(lm0 * yc + lc0, lm1 * yc + lc1)), r = minf(minf(tx + TW, rm2 * yc + rc2), minf(rm0 * yc + rc0, rm1 * yc + rc1));
        if (l >= r) continue;
        int xs = ceili(l - .5f), xe = ceili(r - .5f); if (xs < tx) xs = tx;
        if (xs >= xe) continue;
        float fx = xs + .5f, q = t->q0 + t->qy * yc + t->qx * fx, uq = t->u0 + t->uy * yc + t->ux * fx, vq = t->v0 + t->vy * yc + t->vx * fx;
        uint32_t zi = (uint32_t)(int32_t)(clampf(q, 0, 7) * DEPTH); int32_t* z = zb + (y - ty) * TW + (xs - tx); uint16_t* c = cb + (y - ty) * TW + (xs - tx);
        float w = 0, u = 0, v = 0; int n = xe - xs, U0 = 0, V0 = 0; bool have = false;    // have: w, u and v are those of this q
        while (n > 0) {
            int m = n > 8 ? 8 : n, i = 0; float mf = m, q1 = q, uq1 = uq, vq1 = vq;
            q += t->qx * mf; uq += t->ux * mf; vq += t->vx * mf;
            while (i < m && (int32_t)zi <= z[i]) { i++; zi += (uint32_t)dzi; }
            if (i == m) { z += m; c += m; n -= m; have = false; continue; }    // all of it hidden: no divisions
            if (!have) { w = 1 / maxf(q1, 1e-4f); u = uq1 * w; v = vq1 * w; U0 = FIX(u); V0 = FIX(v); }
            float w2 = 1 / maxf(q, 1e-4f), u2 = uq * w2, v2 = vq * w2;
            uint32_t U = (uint32_t)U0, V = (uint32_t)V0; int dU, dV; const int U2 = FIX(u2), V2 = FIX(v2);
            if (m == 8) { dU = (U2 - U0) >> 3; dV = (V2 - V0) >> 3; } else { float im = part8[m]; dU = (int)(clampf(u2 - u, -9999, 9999) * im); dV = (int)(clampf(v2 - v, -9999, 9999) * im); }
            int d = (int)(w * .5f); if (d > 255) d = 255;
            const uint16_t* p = pl + fogt[d] * 64; int mip = mipt[d] + bias; if (mip > 3) mip = 3;
            const uint8_t* tt = tx_[mip]; const int su = 16 + mip, a = LU - mip, mu = (1 << a) - 1, mv = ((1 << (LV - mip)) - 1) << a, sv_ = su - a;
            U += (uint32_t)dU * (uint32_t)i; V += (uint32_t)dV * (uint32_t)i; drew = true;
            int32_t* zp = z + i; int32_t* const ze = z + m; uint16_t* cp = c + i;
            do { if ((int32_t)zi > *zp) { *zp = (int32_t)zi; *cp = p[tt[(V >> sv_ & mv) | (U >> su & mu)]]; } zp++; cp++; zi += (uint32_t)dzi; U += (uint32_t)dU; V += (uint32_t)dV; } while (zp != ze);
            z += m; c += m; n -= m; w = w2; u = u2; v = v2; U0 = U2; V0 = V2; have = true;
        }
    }
    if (drew) for (int j = (y0 - ty) >> 3; j <= (y1 - ty) >> 3; j++) for (int i = (x0 - tx) >> 3; i <= (x1 - tx) >> 3; i++) bl->old[j * BW + i] = 1;
}
static HOT void tile(core_t* k, int i) {
    int tx = i % TX * TW, ty = i / TX * TH; uint16_t* cb = k->cb; int32_t* zb = k->zb;
    memset(zb, 0, TW * TH * 4); blocks_t bl; memset(&bl, 0, sizeof bl);
    if (F.sky) {
        int dx = (int)(F.ax[1] / FL * 64 * 65536 * 1.0f), dy = (int)(-F.ay[1] / FL * 64 * 65536 * 1.0f), v = (int)(((W / -2 + tx) * F.ax[1] + (H / 2 - ty) * F.ay[1]) / FL * 64 * 65536 + F.az[1] * 64 * 65536);
        for (int y = 0; y < TH; y++, v += dy) { int w = v; for (int x = 0; x < TW; x++, w += dx) { int e = w >> 16; if (e < 0) e = -e * 3 >> 1; cb[y * TW + x] = F.skyt[e > 63 ? 63 : e]; } }
    } else { uint32_t c = F.skyt[0] * 0x10001u, *p = (uint32_t*)cb; for (int n = 0; n < TW * TH / 2; n++) p[n] = c; }
    for (int j = 0; j < 2; j++) for (uint16_t r = C[j].head[i]; r != 0xffff; r = C[j].refs[r].next) fill(&C[j].tris[C[j].refs[r].tri], &bl, zb, cb, tx, ty);
    for (int j = 0; j < 2; j++) for (uint16_t n = C[j].dhead[i]; n != 0xffff; n = C[j].dots[n].next) {
        const dot_t* d = &C[j].dots[n]; int R = d->r, r2 = R * R + 1, zz = (int)(minf(d->q, 1) * DEPTH), soft = 256 / r2;
        for (int y = d->y - R; y <= d->y + R; y++) for (int x = d->x - R; x <= d->x + R; x++) {
            if (x < tx || y < ty || x >= tx + TW || y >= ty + TH) continue;
            int e = r2 - (x - d->x) * (x - d->x) - (y - d->y) * (y - d->y), o = (y - ty) * TW + x - tx; if (e <= 0 || zb[o] > zz) continue;
            e = e * soft; e = e * e >> 11; if (e > 32) e = 32;   // 0 to 32
            uint32_t c = d->c; cb[o] = add565(cb[o], ((c >> 11) * e >> 5) << 11 | ((c >> 5 & 63) * e >> 5) << 5 | ((c & 31) * e >> 5));
        }
    }
    glow_tile(cb, TW, tx, ty, TW, TH);
    for (int y = 0; y < TH; y++) memcpy(out_ + (ty + y) * W + tx, cb + y * TW, TW * 2);
}
static HOT void tiles_core(int core) { for (int i; (i = TAKE()) < TX * TY;) tile(&C[core], i); }

// ---- the picture's colours ----
static HOT void palette_core(int core) {
    (void)core;
    static const float E[4][3] = {{1.0f, .30f, .06f}, {.10f, .75f, 1.0f}, {1.0f, .08f, .28f}, {.95f, .85f, .65f}};
    for (int m; (m = TAKE()) < MATS;) {
        float base[64][3];
        for (int i = 0; i < 64; i++) {
            float r, g, b;
            if (m == M_STREET) { r = .020f; g = .026f; b = .040f; if (i > 60) { float k = i == 63 ? 1 : i == 62 ? .6f : .3f; r += .08f * k; g += .134f * k; b += .18f * k; } }
            else if (m == M_WATER) { float k = i * (1 / 63.0f); r = .02f + .25f * k * k; g = .07f + .95f * k; b = .12f + 1.25f * k; }
            else {
                int mir = m >= M_MIRROR, e = mir ? m - M_MIRROR : m >> 2; float s = !mir && (m >> 1 & 1) ? 1.7f : 1; int lit = mir ? 0 : m & 1;
                r = .030f * s; g = .038f * s; b = .062f * s;
                if (i > 60) { float k = (i == 63 ? 1 : i == 62 ? .55f : .28f) * (.55f + .9f * F.beat); r += E[e][0] * k; g += E[e][1] * k; b += E[e][2] * k; }
                else { float w = (i & 7) * (.85f / 7), k = lit ? (i >> 3 & 3) * (.95f / 3) : 0; if (i & 32) { r += .35f * w; g += .75f * w; b += w; } else { r += w; g += .62f * w; b += .24f * w; } r += E[e][0] * k; g += E[e][1] * k; b += E[e][2] * k; }
                if (mir) { r *= .42f; g *= .50f; b *= .62f; }
            }
            base[i][0] = r; base[i][1] = g; base[i][2] = b;
        }
        for (int f = 0; f < 16; f++) {
            float k = f * (1 / 15.0f); uint16_t* p = pal + m * 1024 + f * 64; float R = F.fog[0] * k, G = F.fog[1] * k, B = F.fog[2] * k; k = 1 - k;
            for (int i = 0; i < 64; i++) p[i] = tone(base[i][0] * k + R, base[i][1] * k + G, base[i][2] * k + B);
        }
    }
}
static void both(void (*f)(int)) { next_ = 0; plat_both(f); }
void city_draw(uint16_t* out, float t) {
    int64_t a = plat_us(); out_ = out; F.t = t; F.z = dist_at(t); F.fold = t > T_FOLD; F.beat = kick(t);
    F.bends = 1 - smooth(T_HIT - 3 * BAR, T_HIT - .5f * BAR, t);
    float drop = smooth(T_TUBE - .1f, T_TUBE + .1f, t); F.level = (.22f + .45f * drop) * F.beat + .10f * drop;
    F.tube = smooth(T_TUBE - 2 * BAR, T_TUBE + 3 * BAR, t); F.closed = smooth(T_TUBE - 2 * BAR, T_TUBE + BAR, t); F.tws = F.tube * .0042f * sinf(t * .35f);
    float cl = F.closed, h = mixf(9 + 5 * sinf(t * .6f), 30, smooth(T_FOLD, T_FOLD + 3 * BAR, t)), la = 55; h = mixf(h, R0 - 6, cl);
    float sx = mixf(4 * sinf(t * .8f), 9 * sinf(t * 1.1f), cl);
    F.ex = sx + path_x(F.z) * F.tube; F.ey = h + path_y(F.z) * F.tube + 5 * cl * sinf(t * 1.7f);
    float tx = path_x(F.z + la) * F.tube + sx * .3f, ty = mixf(h - 1.5f, R0, cl) + path_y(F.z + la) * F.tube + 9 * smooth(T_FOLD, T_FOLD + 2 * BAR, t) * (1 - cl);
    float d[3] = {tx - F.ex, ty - F.ey, la}, l = 1 / sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]); for (int i = 0; i < 3; i++) F.az[i] = d[i] * l;
    float roll = -.12f * cosf(t * .8f) * (1 - cl) + cl * .6f * sinf((t - T_TUBE) * .45f) + 3.1f * smooth(T_TUBE + 4 * BAR, T_TUBE + 5.5f * BAR, t), ux = sinf(roll), uy = cosf(roll);
    const float* z = F.az; float *x = F.ax, *y = F.ay; x[0] = uy * z[2]; x[1] = -ux * z[2]; x[2] = ux * z[1] - uy * z[0];
    l = 1 / sqrtf(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]); for (int i = 0; i < 3; i++) x[i] *= l;
    y[0] = z[1] * x[2] - z[2] * x[1]; y[1] = z[2] * x[0] - z[0] * x[2]; y[2] = z[0] * x[1] - z[1] * x[0];
    float e = smooth(T_HIT - 2.5f * BAR, T_HIT, t); e *= e;
    F.fog[0] = mixf(.035f, .030f, cl) + 1.1f * e; F.fog[1] = mixf(.060f, .022f, cl) + .74f * e; F.fog[2] = mixf(.120f, .075f, cl) + .46f * e;
    F.sky = cl < .999f; for (int i = 0; i < 64; i++) { float k = expf(-i * (5.0f / 64) * (1 - cl)); F.skyt[i] = tone(F.fog[0] * k, F.fog[1] * k, F.fog[2] * k + .012f); }
    F.c0 = (int)floorf(F.z / CZ) - 1; F.rows = ROWS - (int)(6 * cl);    // in the tube the last rows are in the fog
    both(palette_core); both(setup_core); int64_t b = plat_us(); both(tiles_core); glow_blur(); int64_t c = plat_us();
    stats.setup = b - a; stats.tiles = c - b; stats.tris = C[0].nt + C[1].nt; stats.refs = C[0].nr + C[1].nr; stats.dropped += C[0].lost + C[1].lost;
}

// ---- once ----
static void mips(int t, int LU, int LV) {
    lu[t] = LU; lv[t] = LV;
    for (int m = 1; m < 4; m++) {
        int w = 1 << (LU - m), h = 1 << (LV - m); const uint8_t* s = tex[t][m - 1];
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
            int q[4] = {s[(2 * y) * 2 * w + 2 * x], s[(2 * y) * 2 * w + 2 * x + 1], s[(2 * y + 1) * 2 * w + 2 * x], s[(2 * y + 1) * 2 * w + 2 * x + 1]}, warm = 0, mask = 0, cool = 0, line = 0, sum = 0;
            for (int i = 0; i < 4; i++) { sum += q[i]; if (q[i] > 60) { line += q[i] - 60; continue; } warm += q[i] & 7; mask += q[i] >> 3 & 3; cool += (q[i] >> 5) * (1 + (q[i] & 7)); }
            int v; if (t == X_WATER) v = (sum + 2) >> 2;
            else if (line) v = 60 + (line >= 9 ? 3 : line >= 4 ? 2 : 1);
            else { warm = (warm + 2) >> 2; mask = (mask + 2) >> 2; v = (cool > 4) << 5 | mask << 3 | warm; if (v > 60) v = 60; }
            tex[t][m][y * w + x] = v;
        }
    }
}
bool city_init(void) {
    static const uint8_t L[TEXS][2] = {{7, 7}, {5, 5}, {5, 5}, {5, 7}};
    for (int t = 0; t < TEXS; t++) for (int m = 0; m < 4; m++) if (!(tex[t][m] = plat_big((size_t)1 << (L[t][0] + L[t][1] - 2 * m)))) return false;
    for (int y = 0; y < 128; y++) for (int x = 0; x < 128; x++) {  // windows, and the roof's edge as the first line
        int iu = x >> 3, iv = y >> 3, fu = x & 7, fv = y & 7; uint32_t h = hash3(iu, iv, 11); int in = fu > 0 && fu < 7 && fv > 1 && fv < 6, on = unit(h) < .36f, v = 0;
        if (in) { int w = on ? 3 + (int)(unit(h >> 3) * 4.99f) : 0, cool = on && (h >> 25) % 7 == 0; if (cool && w > 4) w = 4; v = cool << 5 | 3 << 3 | w; }
        tex[X_WALL][0][y * 128 + x] = y == 0 ? 63 : v;
    }
    for (int y = 0; y < 32; y++) for (int x = 0; x < 32; x++) {
        tex[X_ROOF][0][y * 32 + x] = x == 0 || y == 0 || x == 31 || y == 31 ? 63 : 0;
        tex[X_STREET][0][y * 32 + x] = x == 0 || x == 31 ? 63 : 0;
    }
    for (int y = 0; y < 128; y++) for (int x = 0; x < 32; x++) {
        float q = powf(y / 128.0f, 7), e = x < 2 || x > 29 ? .42f : 0, r = .5f + .5f * sinf(y * .59f + sinf(x * .6f) * 2);
        tex[X_WATER][0][y * 32 + x] = (int)(63 * minf(1, q * (.6f + .4f * r) + e));
    }
    mips(X_WALL, 7, 7); mips(X_ROOF, 5, 5); mips(X_STREET, 5, 5); mips(X_WATER, 5, 7);
    for (int i = 0; i < 256; i++) { float z = i * 2 + 1; fogt[i] = (int)(15 * (1 - expf(-z * z * 1.15e-5f)) + .5f); for (int s = 0; s < 2; s++) { float m = log2f(maxf(z / (s ? 235.0f * SW / 400 : 235.0f) / .36f, .01f)) + .15f; mips_[s][i] = m < 0 ? 0 : m > 3 ? 3 : (int)(m + .5f); } }
    for (int i = 0; i < 1025; i++) { float v = i / 512.0f; v = v / (1 + .28f * v) * 1.15f; curve[i] = (int)(255 * powf(clampf(v, 0, 1), .62f) + .5f); }
    pal = plat_fast(MATS * 1024 * 2);
    for (int i = 0; i < 2; i++) { C[i].tris = plat_big(MAX_TRIS * sizeof(tri_t)); C[i].refs = plat_big(MAX_REFS * sizeof(ref_t)); C[i].dots = plat_big(MAX_DOTS * sizeof(dot_t)); C[i].zb = plat_fast(TW * TH * 4); C[i].cb = plat_fast(TW * TH * 2); if (!C[i].tris || !C[i].refs || !C[i].dots || !C[i].zb || !C[i].cb) return false; }
    return pal != NULL;
}
