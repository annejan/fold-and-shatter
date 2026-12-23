// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// Fold and Shatter: the film plays once, then the screen shows how fast each part ran.
// The same numbers go to /sd/foldandshatter/log.txt. F1 plays it again; volume keys; Esc leaves.
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "../src/ima.h"
#include "../src/take.h"
#include "bsp/device.h"
#include "bsp/display.h"
#include "bsp/input.h"
#include "bsp/led.h"
#include "bsp/storage.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "tpk_audio.h"
#include "tpk_crashlog.h"
#include "tpk_display.h"
#include "tpk_sdlog.h"

static char const TAG[] = "foldandshatter";
#define DATA_DIR "/sd/foldandshatter"
#define RATE     32000
extern const uint8_t ima_start[] asm("_binary_take_ima_start");
extern const uint8_t ima_end[] asm("_binary_take_ima_end");

// ---- what the drawing code needs ----
void* plat_big(size_t n) { return heap_caps_aligned_calloc(128, 1, (n + 127) & ~(size_t)127, MALLOC_CAP_SPIRAM); }
void* plat_fast(size_t n) {
    void* p = heap_caps_aligned_calloc(64, 1, (n + 63) & ~(size_t)63, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!p) ESP_LOGW(TAG, "%u bytes did not fit in internal RAM: slower", (unsigned)n);
    return p ? p : plat_big(n);
}
int64_t plat_us(void) { return esp_timer_get_time(); }
static TaskHandle_t helper, film;
static void (*volatile job)(int);
static void helper_task(void* arg) {
    (void)arg;
    for (;;) { ulTaskNotifyTake(pdTRUE, portMAX_DELAY); job(1); xTaskNotifyGive(film); }
}
void plat_both(void (*work)(int)) { job = work; xTaskNotifyGive(helper); work(0); ulTaskNotifyTake(pdTRUE, portMAX_DELAY); }

// ---- the sound, which also keeps the time ----
static ima_t             ima_s;
static volatile bool     playing;
static volatile uint32_t pos;           // in the track, samples
static volatile int64_t  pos_us;        // when it was asked for
static uint32_t          sub;           // 16 bits of a sample
static int               s0, s1;
static void IRAM_ATTR fill(int16_t* out, int frames) {
    if (!playing) { memset(out, 0, (size_t)frames * 4); return; }
    const uint32_t end = (uint32_t)(ima_end - ima_start) * 2, step = (uint32_t)((uint64_t)RATE * 65536 / TPK_AUDIO_SAMPLE_RATE);
    pos_us = esp_timer_get_time(); uint32_t p = pos;
    for (int i = 0; i < frames; i++) {
        const int v = s0 + (int)(((int64_t)(s1 - s0) * sub) >> 16); out[i * 2] = out[i * 2 + 1] = (int16_t)v;
        for (sub += step; sub >= 65536; sub -= 65536, p++) { s0 = s1; s1 = p < end ? ima(&ima_s, ima_start[p >> 1] >> ((p & 1) * 4) & 15) : 0; }
    }
    pos = p;
}
static float film_time(void) {          // smooth between two blocks of sound, and never back
    static float was; uint32_t p; int64_t u; do { p = pos; u = pos_us; } while (p != pos);
    if (!playing) return was = 0;
    float ago = (esp_timer_get_time() - u) / 1e6f; if (ago > .012f) ago = .012f;
    float t = p / (float)RATE - .035f + ago; if (t > was || t < was - 1) was = t;
    return was < 0 ? 0 : was;
}

// ---- the results ----
enum { P_CITY, P_FOLD, P_TUBE, P_GLASS, P_SHARDS, P_SAND, P_HOLE, PARTS };
static const char* const names[PARTS] = {"CITY", "FOLD", "TUBE", "GLASS", "SHARDS", "SAND", "HOLE"};
static struct { int n; int64_t us, setup, tiles, step, draw; uint32_t worst; int tris; } part[PARTS];
static int part_at(float t) { return t < T_FOLD ? P_CITY : t < T_TUBE ? P_FOLD : t < T_HIT ? P_TUBE : t < T_BREAK ? P_GLASS : t < T_BREAK + 256 / 60.0f ? P_SHARDS : t < T_HOLE ? P_SAND : P_HOLE; }
// 3x5 letters, a row in 3 bits, the top row first
static const uint16_t font[] = {['0'] = 075557, ['1'] = 026227, ['2'] = 071747, ['3'] = 071717, ['4'] = 055711, ['5'] = 074717, ['6'] = 074757, ['7'] = 071222, ['8'] = 075757, ['9'] = 075717, ['.'] = 000002, [':'] = 002020, ['/'] = 011244, ['-'] = 000700,
    ['A'] = 025755, ['B'] = 065656, ['C'] = 034443, ['D'] = 065556, ['E'] = 074647, ['F'] = 074644, ['G'] = 034553, ['H'] = 055755, ['I'] = 072227, ['J'] = 011152, ['K'] = 055655, ['L'] = 044447, ['M'] = 057755, ['N'] = 065555, ['O'] = 025552, ['P'] = 065644, ['Q'] = 025563, ['R'] = 065655, ['S'] = 034216, ['T'] = 072222, ['U'] = 055557, ['V'] = 055552, ['W'] = 055775, ['X'] = 055255, ['Y'] = 055222, ['Z'] = 071247};
static void text(uint16_t* pic, int x, int y, uint16_t c, const char* s) {
    for (; *s; s++, x += 8) { unsigned g = (unsigned char)*s < sizeof font / sizeof font[0] ? font[(unsigned char)*s] : 0; for (int r = 0; r < 5; r++) for (int q = 0; q < 3; q++) if (g >> ((4 - r) * 3 + 2 - q) & 1) for (int j = 0; j < 4; j++) if (x + q * 2 + (j & 1) < W && y + r * 2 + (j >> 1) < H) pic[(y + r * 2 + (j >> 1)) * W + x + q * 2 + (j & 1)] = c; }
}
static void results(uint16_t* pic, float secs) {
    char l[64]; memset(pic, 0, W * H * 2); int all = 0;
    text(pic, 8, 8, 0xffff, "FOLD AND SHATTER"); text(pic, 8, 34, 0x867f, "PART     FPS WORST SETUP TILES  STEP  DRAW");
    ESP_LOGI(TAG, "RESULT part fps worst_ms setup_ms tiles_ms step_ms draw_ms triangles");
    for (int i = 0; i < PARTS; i++) {
        if (!part[i].n) continue;
        float n = part[i].n * 1e3f; all += part[i].n;
        snprintf(l, sizeof l, "%-6s %5.1f %5.1f %5.1f %5.1f %5.1f %5.1f", names[i], part[i].n * 1e6f / part[i].us, part[i].worst / 1e3f, part[i].setup / n, part[i].tiles / n, part[i].step / n, part[i].draw / n);
        text(pic, 8, 52 + i * 16, 0xffff, l); ESP_LOGI(TAG, "RESULT %s %d", l, part[i].tris / part[i].n);
    }
    snprintf(l, sizeof l, "ALL    %5.1f   THE REST IS MS", all / secs); text(pic, 8, 176, 0xfd20, l); ESP_LOGI(TAG, "RESULT ALL %.1f fps, %d pictures, dropped %d", all / secs, all, stats.dropped);
    text(pic, 8, 204, 0x867f, "F1: AGAIN   ESC: LAUNCHER"); text(pic, 8, 220, 0x867f, "LOG: SD /FOLDANDSHATTER/LOG.TXT"); tpk_sdlog_sync();
}
static void lights(float t) {           // six LEDs on the beat; out in the silence and in the hole
    static uint32_t was = 1; float k = t < T_HIT || (t > T_BREAK + 2 * BAR && t < T_HOLE) ? kick(t) : 0; int v = (int)(k * 60); uint32_t c = (uint32_t)v << 16 | (uint32_t)(v / 4) << 8 | (uint32_t)(v / 3);
    if (t >= T_TUBE && t < T_HIT) c = (uint32_t)(v / 6) << 16 | (uint32_t)(v * 3 / 4) << 8 | (uint32_t)v;
    if (c == was) return;
    was = c; for (int i = 0; i < 6; i++) bsp_led_set_pixel((uint32_t)i, c);
    bsp_led_send();
}
static void leave(void) {
    tpk_crashlog_pause(true); ESP_LOGI(TAG, "Leaving"); playing = false; tpk_audio_stop(); lights(T_HOLE + 1);
    tpk_display_present_wait_ms(500); tpk_sdlog_flush(); tpk_sdlog_stop(); bsp_device_restart_to_launcher();
}
static uint16_t* pics[3];
static uint16_t* free_picture(const uint16_t* last) {
    for (;;) { for (int i = 0; i < 3; i++) if (pics[i] != last && !tpk_display_picture_busy(pics[i])) return pics[i]; vTaskDelay(1); }
}
static bool again;
static void keys(QueueHandle_t q) {
    bsp_input_event_t e;
    while (q && xQueueReceive(q, &e, 0) == pdTRUE) {
        if (e.type == INPUT_EVENT_TYPE_ACTION && e.args_action.type == BSP_INPUT_ACTION_TYPE_POWER_BUTTON && e.args_action.state) leave();
        if (e.type != INPUT_EVENT_TYPE_NAVIGATION || !e.args_navigation.state) continue;
        switch (e.args_navigation.key) {
            case BSP_INPUT_NAVIGATION_KEY_ESC: leave(); break;
            case BSP_INPUT_NAVIGATION_KEY_F1: again = true; break;
            case BSP_INPUT_NAVIGATION_KEY_VOLUME_UP: tpk_audio_set_volume(tpk_audio_get_volume() + 5); break;
            case BSP_INPUT_NAVIGATION_KEY_VOLUME_DOWN: tpk_audio_set_volume(tpk_audio_get_volume() - 5); break;
            default: break;
        }
    }
    tpk_crashlog_progress();
}
static void film_task(void* arg) {
    (void)arg; QueueHandle_t q = NULL; bsp_input_get_queue(&q); uint16_t* last = NULL; int64_t a = esp_timer_get_time();
    for (int i = 0; i < 3; i++) if (!(pics[i] = tpk_display_alloc_buffer(W, H))) { ESP_LOGE(TAG, "No memory for the pictures"); leave(); }
    if (tpk_display_init(W, H) != ESP_OK || !take_init()) { ESP_LOGE(TAG, "The screen or the memory failed"); leave(); }
    ESP_LOGI(TAG, "Ready in %d ms; internal %u free, largest %u; PSRAM %u free", (int)((esp_timer_get_time() - a) / 1000), (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    if (tpk_audio_start(fill) != ESP_OK) { ESP_LOGE(TAG, "The sound did not start"); leave(); }
    tpk_audio_set_volume(40);
    for (;;) {
        memset(part, 0, sizeof part); take_start(); film_time(); vTaskDelay(pdMS_TO_TICKS(100));
        ima_s = (ima_t){0, 0}; sub = 0; s0 = s1 = 0; pos = 0; pos_us = esp_timer_get_time(); playing = true; again = false;
        int64_t start = esp_timer_get_time(), beat = start; int made = 0; float t = 0, drawn = -1;
        while ((t = film_time()) < T_END && !again) {
            keys(q); const float early = 1 / 62.0f - (t - drawn);    // a tick is 10 ms: sleep while that fits, then wait in short steps
            if (early > 0) { if (early > .010f) vTaskDelay(1); else esp_rom_delay_us(250); continue; }
            int64_t b = esp_timer_get_time(); uint16_t* p = free_picture(last); take_frame(p, t); if (take_w == W) tpk_display_present_async(p); else tpk_display_present_async_sized(p, take_w, take_h, take_w);
            last = p; lights(t);
            int64_t c = esp_timer_get_time(); int i = part_at(t); uint32_t us = c - b; made++;
            part[i].n++; part[i].us += drawn < 0 ? us : (int64_t)((t - drawn) * 1e6f); part[i].setup += stats.setup; part[i].tiles += stats.tiles; part[i].step += stats.step; part[i].draw += stats.draw; part[i].tris += stats.tris; if (us > part[i].worst) part[i].worst = us;
            drawn = t;
            if (c - beat >= 1000000) { ESP_LOGI(TAG, "t %.1f: %.1f fps, setup %.1f tiles %.1f step %.1f draw %.1f ms, %d triangles, %d in tiles, %d grains", t, made * 1e6f / (c - beat), stats.setup / 1e3f, stats.tiles / 1e3f, stats.step / 1e3f, stats.draw / 1e3f, stats.tris, stats.refs, stats.grains); beat = c; made = 0; }
        }
        float secs = (esp_timer_get_time() - start) / 1e6f; tpk_display_stats_t shown; tpk_display_get_stats(&shown); ESP_LOGI(TAG, "%.1f s of film took %.1f s; on the panel since the start: %u pictures, %u replaced by a newer one", t, secs, (unsigned)shown.presented, (unsigned)shown.replaced);
        playing = false; lights(T_HOLE + 1);
        if (!again) { uint16_t* p = free_picture(last); results(p, secs); tpk_display_present_async(p); last = p; }
        while (!again) { keys(q); vTaskDelay(pdMS_TO_TICKS(20)); }
    }
}
void app_main(void) {
    const bool crashed = tpk_crashlog_pending(); esp_err_t r = nvs_flash_init();
    if (r == ESP_ERR_NVS_NO_FREE_PAGES || r == ESP_ERR_NVS_NEW_VERSION_FOUND) ESP_LOGW(TAG, "NVS: %s", esp_err_to_name(r));
    const bsp_configuration_t cfg = {.display = {.requested_color_format = BSP_DISPLAY_COLOR_FORMAT_16_565RGB, .num_fbs = 2}};
    if ((r = bsp_device_initialize(&cfg)) != ESP_OK) { ESP_LOGE(TAG, "BSP: %s", esp_err_to_name(r)); return; }
    bool card = false; for (int i = 0; i < 3 && !card; i++) { card = bsp_storage_mount(BSP_STORAGE_TYPE_SDCARD, "/sd") == ESP_OK; if (!card) vTaskDelay(pdMS_TO_TICKS(300)); }
    if (card) { mkdir(DATA_DIR, 0777); tpk_sdlog_start(DATA_DIR "/log.txt", DATA_DIR "/log.old.txt"); }
    char elf[17]; esp_app_get_elf_sha256(elf, sizeof elf); ESP_LOGI(TAG, "Fold and Shatter %s, ELF %s, card %d", esp_app_get_description()->version, elf, card);
    tpk_crashlog_report(); tpk_sdlog_flush();
    if (crashed) { tpk_sdlog_stop(); bsp_device_restart_to_launcher(); return; }
    tpk_crashlog_watch();
    if (xTaskCreatePinnedToCore(helper_task, "helper", 12288, NULL, 5, &helper, 1) != pdPASS || xTaskCreatePinnedToCore(film_task, "film", 16384, NULL, 5, &film, 0) != pdPASS) ESP_LOGE(TAG, "No memory for the tasks");
}
