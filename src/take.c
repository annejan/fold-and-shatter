// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
#include "take.h"
stats_t stats;
static const uint16_t* last; static bool broken; static uint16_t* large;
int take_w = W, take_h = H;
static void size(int w, int h) { if (w == take_w) return; take_w = w; take_h = h; city_size(w, h); glow_size(w, h); }
void take_enlarge(const uint16_t* in, int w, int h, uint16_t* out) {
    for (int y = 0; y < H; y++) {
        int fy = (2 * y + 1) * h * 128 / H - 128; if (fy < 0) fy = 0;
        const int wy = fy & 255; const uint16_t *a = in + (fy >> 8) * w, *b = (fy >> 8) + 1 < h ? a + w : a;
        for (int x = 0; x < W; x++) {
            int fx = (2 * x + 1) * w * 128 / W - 128; if (fx < 0) fx = 0;
            const int wx = fx & 255, x0 = fx >> 8, x1 = x0 + 1 < w ? x0 + 1 : x0;
#define MIX1(p, q, k, m) ((((p) & (m)) * (256 - (k)) + ((q) & (m)) * (k)) >> 8 & (m))
#define MIX(p, q, k) (MIX1(p, q, k, 0xf800u) | MIX1(p, q, k, 0x07e0u) | MIX1(p, q, k, 0x001fu))   // each colour alone: the rest of one must not reach the next
            const uint32_t t = MIX(a[x0], a[x1], wx), u = MIX(b[x0], b[x1], wx);
            out[y * W + x] = MIX(t, u, wy);
        }
    }
}
bool take_init(void) { large = plat_big(W * H * 2); return large && glow_init() && city_init() && sand_init(); }
void take_start(void) { last = NULL; broken = false; size(W, H); glow_clear(); stats.dropped = 0; }
void take_frame(uint16_t* out, float t) {
    stats.setup = stats.tiles = stats.step = stats.draw = 0;
    if (t < T_HIT || (!last && !broken)) { if (t < T_TUBE) size(W, H); else size(SW, SH); city_draw(out, minf(t, T_HIT - .01f)); last = out; if (t < T_HIT) return; }
    if (!broken) {      // the sand is made of the last picture, at its full size
        broken = true; if (take_w != W) { take_enlarge(last, take_w, take_h, large); last = large; size(W, H); }
        sand_start(last); glow_clear();
    }
    sand_draw(out, t);
}
