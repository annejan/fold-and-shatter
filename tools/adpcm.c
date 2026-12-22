// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
// adpcm < s16le mono > IMA ADPCM, 4 bits a sample, one stream without blocks
#include <stdint.h>
#include <stdio.h>
#include "../src/ima.h"
int main(void) { ima_t s = {0, 0}; int16_t v; int n = 0, b = 0; while (fread(&v, 2, 1, stdin) == 1) { int st = ima_step[s.i], d = v - s.p, c = 0; if (d < 0) c = 8, d = -d; if (d >= st) c |= 4, d -= st; if (d >= st / 2) c |= 2, d -= st / 2; if (d >= st / 4) c |= 1; ima(&s, c); if (n++ & 1) putchar(b | c << 4); else b = c; } return 0; }
