// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
// The badge's own drawing code on a PC. take FPS out.raw [FROM TO]: raw rgb565le, 400x240
#include <pthread.h>
#include <stdio.h>
#include <time.h>
#include "../src/take.h"
void* plat_big(size_t n) { return aligned_alloc(128, (n + 127) & ~127ul) ? calloc(1, n) : NULL; }
void* plat_fast(size_t n) { return calloc(1, n); }
int64_t plat_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000ll + t.tv_nsec / 1000; }
static void* other(void* f) { ((void (*)(int))f)(1); return NULL; }
void plat_both(void (*f)(int)) { pthread_t p; pthread_create(&p, NULL, other, (void*)f); f(0); pthread_join(p, NULL); }
int main(int n, char** a) {
    if (n < 3 || !take_init()) return 1;
    float fps = atof(a[1]), from = n > 4 ? atof(a[3]) : 0, to = n > 4 ? atof(a[4]) : T_END; FILE* f = fopen(a[2], "wb"); static uint16_t p[3][W * H]; take_start(); int tm = 0, k = 0, rm = 0; long ts = 0; int64_t us = 0;
    for (int i = 0; i / fps < to; i++) {
        float t = i / fps; if (t < from && t < T_HIT - .1f) continue;
        int64_t b = plat_us(); take_frame(p[i % 3], t); us += plat_us() - b; k++; if (t < T_HIT) { ts += stats.tris; if (stats.tris > tm) tm = stats.tris; if (stats.refs > rm) rm = stats.refs; }
        if (t >= from) { static uint16_t big[W * H]; if (take_w != W) take_enlarge(p[i % 3], take_w, take_h, big); fwrite(take_w != W ? big : p[i % 3], 2, W * H, f); }
    }
    fclose(f); fprintf(stderr, "%d pictures, %.2f ms each here; triangles at most %d, in tiles %d, dropped %d; grains %d\n", k, us / 1e3 / k, tm, rm, stats.dropped, stats.grains); return 0;
}
