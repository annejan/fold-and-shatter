// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
#include "take.h"
stats_t stats;
static const uint16_t* last; static bool broken;
bool take_init(void) { return glow_init() && city_init() && sand_init(); }
void take_start(void) { last = NULL; broken = false; glow_clear(); stats.dropped = 0; }
void take_frame(uint16_t* out, float t) {
    stats.setup = stats.tiles = stats.step = stats.draw = 0;
    if (t < T_HIT || (!last && !broken)) { city_draw(out, minf(t, T_HIT - .01f)); last = out; if (t < T_HIT) return; }
    if (!broken) { broken = true; sand_start(last); glow_clear(); }
    sand_draw(out, t);
}
