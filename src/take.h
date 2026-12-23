// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
#pragma once
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_attr.h"
#define HOT IRAM_ATTR __attribute__((noinline))
#else
#define HOT __attribute__((noinline))
#endif
#define INLINE static inline __attribute__((always_inline))
#define W 400
#define H 240
#define BPM 140.0f
#define BEAT (60.0f / BPM)
#define BAR (4 * BEAT)
#define T_FOLD (4 * BAR)
#define T_TUBE (10 * BAR)
#define T_HIT (18 * BAR)
#define T_BREAK (T_HIT + 2 * BEAT)
#define T_TILT (22 * BAR)
#define T_HOLE (25 * BAR)
#define T_END (28 * BAR)
// what the PC and the badge each bring along
void*   plat_big(size_t size);               // zeroed; PSRAM on the badge
void*   plat_fast(size_t size);              // internal RAM on the badge
void    plat_both(void (*work)(int core));   // on both cores, and waits
int64_t plat_us(void);
// the film: init once, then a picture for a time that only goes forward
bool take_init(void);
void take_start(void);
void take_frame(uint16_t* out, float t);
// The tube is the most work, so its pictures are smaller: take_frame() says what it made, with lines take_w apart
#define SW 320
#define SH 192
extern int take_w, take_h;
void take_enlarge(const uint16_t* in, int w, int h, uint16_t* out);   // to W x H, each pixel from the four around it
typedef struct { uint32_t setup, tiles, step, draw, glow; int tris, refs, grains, dropped; } stats_t;
extern stats_t stats;
// city.c
bool city_init(void);
void city_draw(uint16_t* out, float t);
void city_size(int w, int h);        // W x H or SW x SH
// sand.c
bool sand_init(void);
void sand_start(const uint16_t* last);
void sand_draw(uint16_t* out, float t);
// glow.c: what was bright in the last picture, a quarter of the size
bool glow_init(void);
void glow_clear(void);
void glow_size(int w, int h);        // of the pictures from now on; the glow of the last one goes along
void glow_tile(uint16_t* px, int stride, int x0, int y0, int w, int h);  // x0, y0, w, h: multiples of 4
void glow_blur(void);

#ifdef __riscv                  // one instruction each; the compiler's own comparisons save and restore the FPU's flags
INLINE float maxf(float a, float b) { __asm__("fmax.s %0, %1, %2" : "=f"(a) : "f"(a), "f"(b)); return a; }
INLINE float minf(float a, float b) { __asm__("fmin.s %0, %1, %2" : "=f"(a) : "f"(a), "f"(b)); return a; }
INLINE int ceili(float x) { int i; __asm__("fcvt.w.s %0, %1, rup" : "=r"(i) : "f"(x)); return i; }
#else
INLINE int ceili(float x) { int i = (int)x; return i + (x > (float)i); }
INLINE float maxf(float a, float b) { return a > b ? a : b; }
INLINE float minf(float a, float b) { return a < b ? a : b; }
#endif
INLINE float clampf(float x, float a, float b) { return minf(maxf(x, a), b); }
INLINE float smooth(float a, float b, float x) { x = clampf((x - a) / (b - a), 0, 1); return x * x * (3 - 2 * x); }
INLINE float mixf(float a, float b, float t) { return a + (b - a) * t; }
INLINE uint32_t hash(uint32_t a) { a ^= a >> 16; a *= 0x7feb352d; a ^= a >> 15; a *= 0x846ca68b; a ^= a >> 16; return a; }
INLINE uint32_t hash3(int a, int b, int c) { return hash((uint32_t)a * 73856093u ^ hash((uint32_t)b * 19349663u ^ hash((uint32_t)c * 83492791u + 7))); }
INLINE float unit(uint32_t h) { return (float)(int)(h & 0xffffff) * (1 / 16777216.0f); }
INLINE float kick(float t) { return expf(-5 * fmodf(t, BEAT) / BEAT); }
INLINE void sincos_fast(float a, float* s, float* c) {  // any angle; within 0.0002
    float n = a * 0.15915494f; n -= (float)(int)(n + (n < 0 ? -.5f : .5f)); a = n * 6.2831853f;
    float x = a > 1.5707963f ? 3.1415927f - a : a < -1.5707963f ? -3.1415927f - a : a, x2 = x * x;
    *s = x * (1 + x2 * (-.16666667f + x2 * (.0083333f - x2 * .000195f)));
    float k = 1 + x2 * (-.5f + x2 * (.04166667f + x2 * (-.00138889f + x2 * .0000245f))); *c = x == a ? k : -k;
}
INLINE uint16_t add565(uint16_t a, uint16_t b) {  // stops at white
    uint32_t s = (uint32_t)a + b, x = (a ^ b ^ s) & 0x10820; s -= x; x -= x >> 5; 
    return s | x;
}
uint16_t tone565(float r, float g, float b);  // light to the screen's colour
