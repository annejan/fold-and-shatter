// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// The glow of one picture is added to the next: each tile gives and takes while it is in the core's
// own RAM, so no pass over the finished picture is needed. Three colours in one word: blue from bit 0, red
// from bit 11 and green from bit 21, 10 bits or more each. From there two shifts make a pixel.
#include "take.h"
#define GWMAX (W / 4)
#define GHMAX (H / 4)
static int GW = GWMAX, GH = GHMAX;      // a quarter of the pictures' size now
#define SIX 0x07e1f83fu          // 6 bits of each colour
#define EIGHT 0x1fe7f8ffu        // 8 bits of each
static uint32_t *now, *last, *tmp;
bool glow_init(void) { now = plat_big(4 * GWMAX * GHMAX); last = plat_big(4 * (GWMAX + 1) * (GHMAX + 1)); tmp = plat_big(4 * (GWMAX + 1) * (GHMAX + 1)); return now && last && tmp; }
void glow_clear(void) { memset(last, 0, 4 * (GWMAX + 1) * (GHMAX + 1)); }
void glow_size(int w, int h) {
    const int gw = w / 4, gh = h / 4; if (gw == GW && gh == GH) return;
    for (int y = 0; y <= gh; y++) for (int x = 0; x <= gw; x++) tmp[y * (gw + 1) + x] = last[(y * GH / gh) * (GW + 1) + x * GW / gw];    // the nearest of the old
    memcpy(last, tmp, 4 * (size_t)(gw + 1) * (gh + 1)); GW = gw; GH = gh;
}
INLINE uint32_t bright(uint32_t c) {  // what is over the threshold; green | red | blue, 0 to 31
    int r = (int)(c >> 11) - 9, g = (int)(c >> 6 & 31) - 9, b = (int)(c & 31) - 9;
    return (uint32_t)(g > 0 ? g : 0) << 21 | (uint32_t)(r > 0 ? r : 0) << 11 | (uint32_t)(b > 0 ? b : 0);
}
HOT void glow_tile(uint16_t* px, int stride, int x0, int y0, int w, int h) {
    for (int y = 0; y < h; y += 4) for (int x = 0; x < w; x += 4) {
        uint16_t* p = px + y * stride + x;
        now[((y0 + y) >> 2) * GW + ((x0 + x) >> 2)] = (bright(p[0]) + bright(p[stride + 2]) + bright(p[2 * stride + 1]) + bright(p[3 * stride + 3])) >> 1 & SIX;  // to 36: 16 times that fits 10 bits
        const uint32_t* l = last + ((y0 + y) >> 2) * (GW + 1) + ((x0 + x) >> 2);
        uint32_t a = l[0], b = l[1], c = l[GW + 1], d = l[GW + 2];
        if (!(a | b | c | d)) continue;
        for (int j = 0; j < 4; j++, p += stride) {  // each value to 36
            uint32_t m = (a * (4 - j) + c * j) >> 2 & EIGHT, n = (b * (4 - j) + d * j) >> 2 & EIGHT, v = m * 4, e = n - m;  // v: 0 to 144 each
            for (int i = 0; i < 4; i++, v += e) p[i] = add565(p[i], (v >> 3 & 0xf81f) | (v >> 18 & 0x07e0));
        }
    }
}
HOT void glow_blur(void) {
    // 1 2 3 4 3 2 1 over 16, along and then down
    for (int y = 0; y < GH; y++) {
        const uint32_t* s = now + y * GW; uint32_t* d = tmp + y * GW;
        for (int x = 0; x < GW; x++) {
            uint32_t v = s[x] * 4;
            v += 3 * (s[x > 0 ? x - 1 : 0] + s[x < GW - 1 ? x + 1 : GW - 1]) + 2 * (s[x > 1 ? x - 2 : 0] + s[x < GW - 2 ? x + 2 : GW - 1]) + s[x > 2 ? x - 3 : 0] + s[x < GW - 3 ? x + 3 : GW - 1];
            d[x] = v >> 4 & SIX;
        }
    }
    for (int y = 0; y < GH; y++) {
        const uint32_t* s = tmp + y * GW; uint32_t* d = last + y * (GW + 1);
        int a1 = y > 0 ? -GW : 0, b1 = y < GH - 1 ? GW : 0, a2 = y > 1 ? -2 * GW : a1, b2 = y < GH - 2 ? 2 * GW : b1, a3 = y > 2 ? -3 * GW : a2, b3 = y < GH - 3 ? 3 * GW : b2;
        for (int x = 0; x < GW; x++) {
            const uint32_t* q = s + x; uint32_t v = q[0] * 4 + 3 * (q[a1] + q[b1]) + 2 * (q[a2] + q[b2]) + q[a3] + q[b3];
            d[x] = v >> 4 & SIX;
        }
        d[GW] = d[GW - 1];
    }
    memcpy(last + GH * (GW + 1), last + (GH - 1) * (GW + 1), 4 * (GW + 1));
}
