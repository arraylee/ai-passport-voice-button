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
    vb_state_init(&s, NULL); // Default EN: Mac + Built-in + Hold + Guide OS
    assert(s.cfg.ime == VB_IME_SYSTEM);

    // 1..4: Guide 1-4 waiting
    save_ppm("evidence/en_01_os.ppm", &s, 0);
    s.page = VB_PAGE_GUIDE_IME; s.focus = VB_IME_SYSTEM;
    save_ppm("evidence/en_02_ime.ppm", &s, 0);
    s.page = VB_PAGE_GUIDE_MODE; s.focus = VB_MODE_HOLD;
    save_ppm("evidence/en_03_mode.ppm", &s, 0);
    s.page = VB_PAGE_GUIDE_PAIR; s.connected = false;
    save_ppm("evidence/en_04_pair_wait.ppm", &s, 0);

    // 5..8: Pair ok, Setup Mac Built-in, Setup Win Built-in, Setup Mac AI
    s.connected = true;
    save_ppm("evidence/en_05_pair_ok.ppm", &s, 0);
    s.page = VB_PAGE_GUIDE_SETUP; s.cfg.os = VB_OS_MAC; s.cfg.ime = VB_IME_SYSTEM;
    save_ppm("evidence/en_06_setup_mac_sys.ppm", &s, 0);
    s.cfg.os = VB_OS_WIN; s.cfg.ime = VB_IME_SYSTEM;
    save_ppm("evidence/en_07_setup_win_sys.ppm", &s, 0);
    s.cfg.os = VB_OS_MAC; s.cfg.ime = VB_IME_AI; s.cfg.mode = VB_MODE_HOLD;
    save_ppm("evidence/en_08_setup_mac_ai.ppm", &s, 0);

    // 9..12: Guide Test speaking, Home idle, Home speaking, Home sent
    s.page = VB_PAGE_GUIDE_TEST; s.cfg.os = VB_OS_MAC; s.cfg.ime = VB_IME_SYSTEM; s.speaking = true;
    save_ppm("evidence/en_09_test_talk.ppm", &s, 400);
    s.page = VB_PAGE_HOME; s.speaking = false; s.connected = true;
    save_ppm("evidence/en_10_home_idle.ppm", &s, 1000);
    s.speaking = true;
    save_ppm("evidence/en_11_home_talk.ppm", &s, 400);
    s.speaking = false; s.feedback = VB_FEEDBACK_MSG_SENT; s.feedback_until_ms = 2000;
    save_ppm("evidence/en_12_home_sent.ppm", &s, 1000);

    // 13..16: Home offline, Settings top, Settings brightness, App Switcher
    s.feedback = VB_FEEDBACK_NONE; s.connected = false;
    save_ppm("evidence/en_13_home_offline.ppm", &s, 0);
    s.connected = true; s.page = VB_PAGE_SETTINGS; s.focus = 1; s.cfg.send_key = VB_SEND_MOD_ENTER;
    s.feedback = VB_FEEDBACK_SAVED; s.feedback_until_ms = 2000;
    save_ppm("evidence/en_14_settings_send.ppm", &s, 1000);
    s.focus = 2; s.feedback = VB_FEEDBACK_NONE;
    save_ppm("evidence/en_15_settings_bright.ppm", &s, 1000);
    s.page = VB_PAGE_APP_SWITCH; s.switch_active = true; s.cfg.os = VB_OS_MAC;
    save_ppm("evidence/en_16_app_switch.ppm", &s, 0);

    assert(ui_missing_glyph_count == 0);
    printf("Rendered 16 exact EN 240x320 screens with 0 missing glyphs!\n");
    return 0;
}
