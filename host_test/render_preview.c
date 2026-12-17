#include "app_state.h"
#include "ui_render.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static uint8_t flower_buf[4 * 120 * 136 * 2];

static void save_ppm(const char *path, const vb_state_t *s, uint32_t now_ms) {
    uint16_t band[UI_W * 16];
    FILE *f = fopen(path, "wb");
    assert(f != NULL);
    fprintf(f, "P6\n%d %d\n255\n", UI_W, UI_H);
    for (int y0 = 0; y0 < UI_H; y0 += 16) {
        ui_render_band(s, now_ms, flower_buf, y0, 16, band);
        for (int i = 0; i < UI_W * 16; i++) {
            uint16_t be = band[i];
            uint16_t v = (uint16_t)((be >> 8) | ((be & 0xFFu) << 8));
            uint8_t rgb[3] = {
                (uint8_t)(((v >> 11) & 31u) * 255u / 31u),
                (uint8_t)(((v >> 5) & 63u) * 255u / 63u),
                (uint8_t)((v & 31u) * 255u / 31u),
            };
            fwrite(rgb, 1, 3, f);
        }
    }
    fclose(f);
}

int main(void) {
    FILE *ff = fopen("assets/flower.bin", "rb");
    assert(ff != NULL);
    assert(fread(flower_buf, 1, sizeof(flower_buf), ff) == sizeof(flower_buf));
    fclose(ff);

    vb_state_t s;
    vb_config_t cfg = {
        .os = VB_OS_MAC, .ime = VB_IME_WETYPE, .mode = VB_MODE_HOLD,
        .send_key = VB_SEND_ENTER, .brightness = VB_BRIGHT_MID, .onboarded = 1
    };
    vb_state_init(&s, &cfg);
    s.connected = true;

    // 1. Home idle with Send button
    save_ppm("evidence/v03_01_home_idle.ppm", &s, 1000);

    // 2. Home speaking
    s.speaking = true;
    save_ppm("evidence/v03_02_home_speaking.ppm", &s, 400);

    // 3. Home message sent feedback
    s.speaking = false; s.feedback = VB_FEEDBACK_MSG_SENT; s.feedback_until_ms = 2000;
    save_ppm("evidence/v03_03_home_sent.ppm", &s, 1000);

    // 4. Home send disabled
    s.feedback = VB_FEEDBACK_NONE; s.cfg.send_key = VB_SEND_OFF;
    save_ppm("evidence/v03_04_home_send_off.ppm", &s, 1000);

    // 5. Settings top (focus=1 send_key Cmd+Enter)
    s.cfg.send_key = VB_SEND_MOD_ENTER;
    s.page = VB_PAGE_SETTINGS; s.focus = 1; s.feedback = VB_FEEDBACK_SAVED; s.feedback_until_ms = 2000;
    save_ppm("evidence/v03_05_settings_send.ppm", &s, 1000);

    // 6. Settings brightness focused (shows power-saving hint!)
    s.focus = 2; s.feedback = VB_FEEDBACK_NONE;
    save_ppm("evidence/v03_06_settings_bright.ppm", &s, 1000);

    // 7. Settings scrolled down (focus=6 back home)
    s.focus = 6; s.cfg.os = VB_OS_WIN; s.cfg.send_key = VB_SEND_MOD_ENTER;
    save_ppm("evidence/v03_07_settings_scroll.ppm", &s, 1000);

    // 8. App Switcher (Mac Cmd+Tab)
    s.page = VB_PAGE_APP_SWITCH; s.connected = true; s.switch_active = true; s.cfg.os = VB_OS_MAC;
    save_ppm("evidence/v03_08_app_switch.ppm", &s, 0);

    assert(ui_missing_glyph_count == 0);
    printf("Rendered 8 v0.3.1 screens with 0 missing glyphs!\n");
    return 0;
}
