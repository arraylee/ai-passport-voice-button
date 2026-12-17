#include "app_state.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void test_config_crc_and_v3_migration(void) {
    vb_config_t in = {
        .os = VB_OS_WIN, .ime = VB_IME_AI, .mode = VB_MODE_TOGGLE,
        .send_key = VB_SEND_MOD_ENTER, .brightness = VB_BRIGHT_HIGH, .onboarded = 1
    };
    uint8_t blob[VB_CFG_BLOB_SIZE];
    vb_config_encode(&in, blob);

    vb_config_t out;
    assert(vb_config_decode(blob, &out));
    assert(out.os == VB_OS_WIN && out.ime == VB_IME_AI && out.mode == VB_MODE_TOGGLE);
    assert(out.send_key == VB_SEND_MOD_ENTER && out.brightness == VB_BRIGHT_HIGH && out.onboarded == 1);

    // Corrupted byte must fail CRC
    blob[5] ^= 0x01;
    assert(!vb_config_decode(blob, &out));

    // Legacy v3 migration must preserve os/ime/mode/onboarded and fill defaults
    uint8_t v3[VB_CFG_V3_BLOB_SIZE] = {0x56, 0x03, VB_OS_MAC, VB_IME_WETYPE, VB_MODE_HOLD, 1, 0, 0, 0, 0};
    uint16_t crc = vb_crc16(v3, 8);
    v3[8] = (uint8_t)(crc & 0xFF);
    v3[9] = (uint8_t)(crc >> 8);
    assert(vb_config_decode_v3(v3, &out));
    assert(out.os == VB_OS_MAC && out.ime == VB_IME_WETYPE && out.mode == VB_MODE_HOLD);
    assert(out.send_key == VB_SEND_ENTER && out.brightness == VB_BRIGHT_MID && out.onboarded == 1);
}

static void test_send_key_and_brightness(void) {
    vb_config_t c;
    vb_config_default(&c);
    assert(vb_brightness_percent(VB_BRIGHT_LOW) == 20);
    assert(vb_brightness_percent(VB_BRIGHT_MID) == 50);
    assert(vb_brightness_percent(VB_BRIGHT_HIGH) == 85);

    // Default Enter
    vb_hid_spec_t sp = vb_send_key_spec(&c);
    assert(sp.modifier == 0x00 && sp.keycode == 0x28);

    // Mac Cmd+Enter
    c.os = VB_OS_MAC; c.send_key = VB_SEND_MOD_ENTER;
    sp = vb_send_key_spec(&c);
    assert(sp.modifier == 0x08 && sp.keycode == 0x28);

    // Win Ctrl+Enter
    c.os = VB_OS_WIN;
    sp = vb_send_key_spec(&c);
    assert(sp.modifier == 0x01 && sp.keycode == 0x28);

    // Power stages
    assert(vb_power_stage(1000, 5000, false) == VB_PWR_ACTIVE);
    assert(vb_power_stage(1000, 16000, false) == VB_PWR_DIM);
    assert(vb_power_stage(1000, 46000, false) == VB_PWR_SLEEP);
    // Speaking blocks dim/sleep
    assert(vb_power_stage(1000, 99999, true) == VB_PWR_ACTIVE);
}

static void test_home_send_key_and_settings(void) {
    vb_config_t cfg = {
        .os = VB_OS_MAC, .ime = VB_IME_WETYPE, .mode = VB_MODE_HOLD,
        .send_key = VB_SEND_ENTER, .brightness = VB_BRIGHT_MID, .onboarded = 1
    };
    vb_state_t s;
    vb_state_init(&s, &cfg);
    assert(s.page == VB_PAGE_HOME);

    // Offline MID -> NEED_BT, no HID
    vb_result_t r = vb_on_short_press(&s, VB_BTN_MID, 100);
    assert(r.hid == VB_ACT_NONE && vb_active_feedback(&s, 200) == VB_FEEDBACK_NEED_BT);

    // Connect -> MID sends Enter
    vb_on_connection_change(&s, true);
    r = vb_on_short_press(&s, VB_BTN_MID, 300);
    assert(r.hid == VB_ACT_HID_SEND_MSG);
    vb_on_hid_result(&s, r.hid, true, 350);
    assert(vb_active_feedback(&s, 400) == VB_FEEDBACK_MSG_SENT);

    // While speaking, MID is blocked
    r = vb_on_long_start(&s, VB_BTN_UP, 500);
    assert(s.speaking);
    r = vb_on_short_press(&s, VB_BTN_MID, 600);
    assert(r.hid == VB_ACT_NONE);
    r = vb_on_long_release(&s, VB_BTN_UP, 800);
    assert(!s.speaking);

    // DOWN enters Settings directly
    vb_on_short_press(&s, VB_BTN_DOWN, 900);
    assert(s.page == VB_PAGE_SETTINGS && s.focus == 0);

    // Item 1: send_key cycle Enter -> Mod+Enter -> Off
    vb_on_short_press(&s, VB_BTN_MID, 1000);
    assert(s.focus == 1);
    r = vb_on_short_press(&s, VB_BTN_DOWN, 1100);
    assert(r.save_config && s.cfg.send_key == VB_SEND_MOD_ENTER);
    r = vb_on_short_press(&s, VB_BTN_DOWN, 1200);
    assert(r.save_config && s.cfg.send_key == VB_SEND_OFF);

    // Item 2: brightness cycle Mid -> High -> Low
    vb_on_short_press(&s, VB_BTN_MID, 1300);
    assert(s.focus == 2);
    r = vb_on_short_press(&s, VB_BTN_DOWN, 1400);
    assert(r.save_config && r.brightness_changed && s.cfg.brightness == VB_BRIGHT_HIGH);

    // Long press DOWN returns Home
    r = vb_on_long_start(&s, VB_BTN_DOWN, 2000);
    assert(s.page == VB_PAGE_HOME && r.save_config);

    // Disabled send key gives feedback without HID
    r = vb_on_short_press(&s, VB_BTN_MID, 2100);
    assert(r.hid == VB_ACT_NONE && vb_active_feedback(&s, 2200) == VB_FEEDBACK_SEND_DISABLED);
}

static void test_app_switcher(void) {
    vb_config_t cfg = {
        .os = VB_OS_MAC, .ime = VB_IME_WETYPE, .mode = VB_MODE_HOLD,
        .send_key = VB_SEND_ENTER, .brightness = VB_BRIGHT_MID, .onboarded = 1
    };
    assert(vb_switch_modifier(&cfg) == 0x08); // Mac Left Cmd
    cfg.os = VB_OS_WIN;
    assert(vb_switch_modifier(&cfg) == 0x04); // Win Left Alt
    cfg.os = VB_OS_MAC;

    vb_state_t s;
    vb_state_init(&s, &cfg);
    // Offline long-press DOWN -> NEED_BT
    vb_result_t r = vb_on_long_start(&s, VB_BTN_DOWN, 100);
    assert(r.hid == VB_ACT_NONE && s.page == VB_PAGE_HOME && vb_active_feedback(&s, 200) == VB_FEEDBACK_NEED_BT);

    // Connect -> long-press DOWN opens App Switcher
    vb_on_connection_change(&s, true);
    r = vb_on_long_start(&s, VB_BTN_DOWN, 1000);
    assert(r.hid == VB_ACT_HID_SWITCH_OPEN && s.page == VB_PAGE_APP_SWITCH && s.switch_active);
    vb_on_hid_result(&s, r.hid, true, 1020);
    // Releasing initial long-press DOWN keeps switcher open!
    r = vb_on_long_release(&s, VB_BTN_DOWN, 1200);
    assert(r.hid == VB_ACT_NONE && s.page == VB_PAGE_APP_SWITCH && s.switch_active);

    // Short MID -> next, short UP -> prev
    r = vb_on_short_press(&s, VB_BTN_MID, 2000);
    assert(r.hid == VB_ACT_HID_SWITCH_NEXT && s.switch_active);
    r = vb_on_short_press(&s, VB_BTN_UP, 3000);
    assert(r.hid == VB_ACT_HID_SWITCH_PREV && s.switch_active);

    // Short DOWN -> confirm and return home
    r = vb_on_short_press(&s, VB_BTN_DOWN, 4000);
    assert(r.hid == VB_ACT_HID_SWITCH_CONFIRM && s.page == VB_PAGE_HOME && !s.switch_active);
    vb_on_hid_result(&s, r.hid, true, 4050);
    assert(vb_active_feedback(&s, 4100) == VB_FEEDBACK_APP_SWITCHED);

    // Re-open -> long-press DOWN cancels
    r = vb_on_long_start(&s, VB_BTN_DOWN, 5000);
    assert(r.hid == VB_ACT_HID_SWITCH_OPEN && s.switch_active);
    r = vb_on_long_start(&s, VB_BTN_DOWN, 6000);
    assert(r.hid == VB_ACT_HID_SWITCH_CANCEL && s.page == VB_PAGE_HOME && !s.switch_active);
    vb_on_hid_result(&s, r.hid, true, 6050);
    assert(vb_active_feedback(&s, 6100) == VB_FEEDBACK_APP_CANCELED);

    // Re-open -> 12s auto-timeout cancels safely
    r = vb_on_long_start(&s, VB_BTN_DOWN, 10000);
    assert(s.switch_active);
    r = vb_on_tick(&s, 21999);
    assert(r.hid == VB_ACT_NONE && s.switch_active);
    r = vb_on_tick(&s, 22000);
    assert(r.hid == VB_ACT_HID_SWITCH_CANCEL && s.page == VB_PAGE_HOME && !s.switch_active);

    // Re-open -> disconnect cleans up cleanly
    r = vb_on_long_start(&s, VB_BTN_DOWN, 30000);
    assert(s.switch_active);
    vb_on_connection_change(&s, false);
    assert(!s.switch_active && s.page == VB_PAGE_HOME);
}

int main(void) {
    test_config_crc_and_v3_migration();
    test_send_key_and_brightness();
    test_home_send_key_and_settings();
    test_app_switcher();
    printf("All v0.3.1 app_state tests passed!\n");
    return 0;
}
