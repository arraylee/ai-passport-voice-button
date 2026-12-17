#include "app_state.h"
#include <string.h>

#define VB_CFG_MAGIC      0x56u
#define VB_CFG_VERSION_V3 0x03u
#define VB_CFG_VERSION_V4 0x04u

uint16_t vb_crc16(const uint8_t *data, unsigned len) {
    uint16_t crc = 0xFFFFu;
    for (unsigned i = 0; i < len; i++) {
        crc ^= (uint16_t)data[i] << 8;
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x8000u) ? (uint16_t)((crc << 1) ^ 0x1021u) : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

void vb_config_default(vb_config_t *cfg) {
    cfg->os = VB_OS_MAC;
#ifdef VOICE_BUTTON_LANG_EN
    cfg->ime = VB_IME_SYSTEM;
#else
    cfg->ime = VB_IME_WETYPE;
#endif
    cfg->mode = VB_MODE_HOLD;
    cfg->send_key = VB_SEND_ENTER;
    cfg->brightness = VB_BRIGHT_MID;
    cfg->onboarded = 0;
}

void vb_config_encode(const vb_config_t *cfg, uint8_t out[VB_CFG_BLOB_SIZE]) {
    memset(out, 0, VB_CFG_BLOB_SIZE);
    out[0] = VB_CFG_MAGIC;
    out[1] = VB_CFG_VERSION_V4;
    out[2] = cfg->os < VB_OS_COUNT ? cfg->os : VB_OS_MAC;
    out[3] = cfg->ime < VB_IME_COUNT ? cfg->ime : VB_IME_WETYPE;
    out[4] = cfg->mode < VB_MODE_COUNT ? cfg->mode : VB_MODE_HOLD;
    out[5] = cfg->send_key < VB_SEND_COUNT ? cfg->send_key : VB_SEND_ENTER;
    out[6] = cfg->brightness < VB_BRIGHT_COUNT ? cfg->brightness : VB_BRIGHT_MID;
    out[7] = cfg->onboarded ? 1u : 0u;
    uint16_t crc = vb_crc16(out, 10);
    out[10] = (uint8_t)(crc & 0xFFu);
    out[11] = (uint8_t)(crc >> 8);
}

bool vb_config_decode(const uint8_t in[VB_CFG_BLOB_SIZE], vb_config_t *cfg) {
    if (!in || !cfg) return false;
    if (in[0] != VB_CFG_MAGIC || in[1] != VB_CFG_VERSION_V4) return false;
    uint16_t expected = vb_crc16(in, 10);
    uint16_t got = (uint16_t)in[10] | ((uint16_t)in[11] << 8);
    if (expected != got) return false;
    if (in[2] >= VB_OS_COUNT || in[3] >= VB_IME_COUNT || in[4] >= VB_MODE_COUNT ||
        in[5] >= VB_SEND_COUNT || in[6] >= VB_BRIGHT_COUNT || in[7] > 1u) {
        return false;
    }
    cfg->os = in[2];
    cfg->ime = in[3];
    cfg->mode = in[4];
    cfg->send_key = in[5];
    cfg->brightness = in[6];
    cfg->onboarded = in[7];
    return true;
}

bool vb_config_decode_v3(const uint8_t in[VB_CFG_V3_BLOB_SIZE], vb_config_t *cfg) {
    if (!in || !cfg) return false;
    if (in[0] != VB_CFG_MAGIC || in[1] != VB_CFG_VERSION_V3) return false;
    uint16_t expected = vb_crc16(in, 8);
    uint16_t got = (uint16_t)in[8] | ((uint16_t)in[9] << 8);
    if (expected != got) return false;
    if (in[2] >= VB_OS_COUNT || in[3] >= VB_IME_COUNT || in[4] >= VB_MODE_COUNT || in[5] > 1u) {
        return false;
    }
    cfg->os = in[2];
    cfg->ime = in[3];
    cfg->mode = in[4];
    cfg->send_key = VB_SEND_ENTER;
    cfg->brightness = VB_BRIGHT_MID;
    cfg->onboarded = in[5];
    return true;
}

uint8_t vb_brightness_percent(uint8_t level) {
    if (level == VB_BRIGHT_LOW) return 20u;
    if (level == VB_BRIGHT_HIGH) return 85u;
    return 50u;
}

vb_power_stage_t vb_power_stage(uint32_t last_activity_ms, uint32_t now_ms, bool speaking) {
    if (speaking) return VB_PWR_ACTIVE;
    uint32_t idle = now_ms - last_activity_ms;
    if (idle >= VB_IDLE_SLEEP_MS) return VB_PWR_SLEEP;
    if (idle >= VB_IDLE_DIM_MS) return VB_PWR_DIM;
    return VB_PWR_ACTIVE;
}

static void set_feedback(vb_state_t *s, vb_feedback_t fb, uint32_t now_ms) {
    s->feedback = fb;
    s->feedback_until_ms = fb == VB_FEEDBACK_NONE ? 0 : (now_ms + VB_FEEDBACK_MS);
}

static void reset_speech_flags(vb_state_t *s) {
    s->speaking = false;
    s->hold_active = false;
    s->toggle_active = false;
}

void vb_state_init(vb_state_t *s, const vb_config_t *cfg) {
    memset(s, 0, sizeof(*s));
    if (cfg) {
        s->cfg = *cfg;
    } else {
        vb_config_default(&s->cfg);
    }
    if (s->cfg.os >= VB_OS_COUNT) s->cfg.os = VB_OS_MAC;
    if (s->cfg.ime >= VB_IME_COUNT) s->cfg.ime = VB_IME_WETYPE;
    if (s->cfg.mode >= VB_MODE_COUNT) s->cfg.mode = VB_MODE_HOLD;
    if (s->cfg.send_key >= VB_SEND_COUNT) s->cfg.send_key = VB_SEND_ENTER;
    if (s->cfg.brightness >= VB_BRIGHT_COUNT) s->cfg.brightness = VB_BRIGHT_MID;
    if (s->cfg.onboarded) {
        s->page = VB_PAGE_HOME;
        s->focus = 0;
    } else {
        s->page = VB_PAGE_GUIDE_OS;
        s->focus = s->cfg.os;
    }
}

vb_hid_spec_t vb_hid_spec(const vb_config_t *cfg) {
    bool hold = cfg->mode == VB_MODE_HOLD;
    if (cfg->os == VB_OS_MAC) {
        switch (cfg->ime) {
        case VB_IME_SYSTEM:
            return (vb_hid_spec_t){
                .kind = hold ? VB_HID_KIND_SIM_HOLD_DOUBLE_TAP : VB_HID_KIND_DOUBLE_TAP,
                .modifier = 0x40u,
                .keycode = 0x00u,
            };
        case VB_IME_WETYPE:
            return (vb_hid_spec_t){
                .kind = hold ? VB_HID_KIND_SIM_HOLD_TAP : VB_HID_KIND_TAP,
                .modifier = 0x20u,
                .keycode = 0x00u,
            };
        case VB_IME_AI:
        default:
            return (vb_hid_spec_t){
                .kind = hold ? VB_HID_KIND_NATIVE_HOLD : VB_HID_KIND_TAP,
                .modifier = 0x40u,
                .keycode = 0x00u,
            };
        }
    } else {
        switch (cfg->ime) {
        case VB_IME_SYSTEM:
            return (vb_hid_spec_t){
                .kind = hold ? VB_HID_KIND_SIM_HOLD_TAP : VB_HID_KIND_TAP,
                .modifier = 0x08u,
                .keycode = 0x0Bu,
            };
        case VB_IME_WETYPE:
        case VB_IME_AI:
        default:
            return (vb_hid_spec_t){
                .kind = hold ? VB_HID_KIND_NATIVE_HOLD : VB_HID_KIND_TAP,
                .modifier = 0x09u,
                .keycode = 0x00u,
            };
        }
    }
}

vb_hid_spec_t vb_send_key_spec(const vb_config_t *cfg) {
    if (cfg->send_key == VB_SEND_MOD_ENTER) {
        // Mac: Left Command (0x08) + Enter (0x28); Win: Left Ctrl (0x01) + Enter (0x28)
        uint8_t mod = (cfg->os == VB_OS_MAC) ? 0x08u : 0x01u;
        return (vb_hid_spec_t){.kind = VB_HID_KIND_TAP, .modifier = mod, .keycode = 0x28u};
    }
    // Plain Enter (0x28)
    return (vb_hid_spec_t){.kind = VB_HID_KIND_TAP, .modifier = 0x00u, .keycode = 0x28u};
}

uint8_t vb_switch_modifier(const vb_config_t *cfg) {
    // Mac: Left Command (0x08) for Cmd+Tab; Windows: Left Alt (0x04) for Alt+Tab
    return (cfg->os == VB_OS_MAC) ? 0x08u : 0x04u;
}

bool vb_page_uses_up_hold(const vb_state_t *s) {
    return s->cfg.mode == VB_MODE_HOLD &&
           (s->page == VB_PAGE_HOME || s->page == VB_PAGE_GUIDE_TEST);
}

static vb_hid_action_t toggle_action_for(const vb_config_t *cfg) {
    vb_hid_spec_t spec = vb_hid_spec(cfg);
    if (spec.kind == VB_HID_KIND_DOUBLE_TAP || spec.kind == VB_HID_KIND_SIM_HOLD_DOUBLE_TAP) {
        return VB_ACT_HID_DOUBLE_TAP;
    }
    return VB_ACT_HID_TAP;
}

static vb_result_t trigger_toggle_speech(vb_state_t *s, uint32_t now_ms) {
    vb_result_t r = {0};
    if (!s->connected) {
        set_feedback(s, VB_FEEDBACK_NEED_BT, now_ms);
        return r;
    }
    r.hid = toggle_action_for(&s->cfg);
    return r;
}

static void go_page(vb_state_t *s, vb_page_t p, uint8_t focus) {
    reset_speech_flags(s);
    s->switch_active = false;
    s->page = p;
    s->focus = focus;
    s->feedback = VB_FEEDBACK_NONE;
    s->feedback_until_ms = 0;
}

vb_result_t vb_on_short_press(vb_state_t *s, vb_button_t btn, uint32_t now_ms) {
    vb_result_t r = {0};
    switch (s->page) {
    case VB_PAGE_GUIDE_OS:
        if (btn == VB_BTN_UP || btn == VB_BTN_MID) {
            s->focus = (uint8_t)((s->focus + 1u) % VB_OS_COUNT);
        } else if (btn == VB_BTN_DOWN) {
            s->cfg.os = s->focus;
            go_page(s, VB_PAGE_GUIDE_IME, s->cfg.ime);
            r.save_config = true;
        }
        break;

    case VB_PAGE_GUIDE_IME:
        if (btn == VB_BTN_UP) {
            s->focus = (uint8_t)((s->focus + VB_IME_COUNT - 1u) % VB_IME_COUNT);
        } else if (btn == VB_BTN_MID) {
            s->focus = (uint8_t)((s->focus + 1u) % VB_IME_COUNT);
        } else if (btn == VB_BTN_DOWN) {
            s->cfg.ime = s->focus;
            go_page(s, VB_PAGE_GUIDE_MODE, s->cfg.mode);
            r.save_config = true;
        }
        break;

    case VB_PAGE_GUIDE_MODE:
        if (btn == VB_BTN_UP || btn == VB_BTN_MID) {
            s->focus = (uint8_t)((s->focus + 1u) % VB_MODE_COUNT);
        } else if (btn == VB_BTN_DOWN) {
            s->cfg.mode = s->focus;
            go_page(s, VB_PAGE_GUIDE_PAIR, 0);
            r.save_config = true;
        }
        break;

    case VB_PAGE_GUIDE_PAIR:
        if (btn == VB_BTN_UP) {
            go_page(s, VB_PAGE_GUIDE_MODE, s->cfg.mode);
        } else if (btn == VB_BTN_MID || btn == VB_BTN_DOWN) {
            go_page(s, VB_PAGE_GUIDE_SETUP, 0);
        }
        break;

    case VB_PAGE_GUIDE_SETUP:
        if (btn == VB_BTN_UP) {
            go_page(s, VB_PAGE_GUIDE_PAIR, 0);
        } else if (btn == VB_BTN_MID || btn == VB_BTN_DOWN) {
            s->trial_count = 0;
            go_page(s, VB_PAGE_GUIDE_TEST, 0);
        }
        break;

    case VB_PAGE_GUIDE_TEST:
        if (btn == VB_BTN_UP) {
            if (s->cfg.mode == VB_MODE_TOGGLE) {
                return trigger_toggle_speech(s, now_ms);
            } else {
                go_page(s, VB_PAGE_GUIDE_SETUP, 0);
            }
        } else if (btn == VB_BTN_MID) {
            if (s->cfg.mode == VB_MODE_TOGGLE) {
                go_page(s, VB_PAGE_GUIDE_SETUP, 0);
            } else {
                s->cfg.mode = (uint8_t)((s->cfg.mode + 1u) % VB_MODE_COUNT);
                reset_speech_flags(s);
                s->trial_count = 0;
                r.save_config = true;
            }
        } else if (btn == VB_BTN_DOWN) {
            s->cfg.onboarded = 1;
            go_page(s, VB_PAGE_HOME, 0);
            r.save_config = true;
        }
        break;

    case VB_PAGE_HOME:
        if (btn == VB_BTN_UP) {
            if (s->cfg.mode == VB_MODE_TOGGLE) {
                return trigger_toggle_speech(s, now_ms);
            }
            // In Hold mode, short tap UP is intentionally a safe no-op (prevents accidental triggers)
        } else if (btn == VB_BTN_MID) {
            // Dedicated Send key (blocked while speaking or disabled or offline)
            if (s->speaking) break;
            if (s->cfg.send_key == VB_SEND_OFF) {
                set_feedback(s, VB_FEEDBACK_SEND_DISABLED, now_ms);
                break;
            }
            if (!s->connected) {
                set_feedback(s, VB_FEEDBACK_NEED_BT, now_ms);
                break;
            }
            r.hid = VB_ACT_HID_SEND_MSG;
        } else if (btn == VB_BTN_DOWN) {
            go_page(s, VB_PAGE_SETTINGS, 0);
        }
        break;

    case VB_PAGE_SETTINGS:
        // 0=说话模式, 1=发送按键, 2=屏幕亮度, 3=电脑系统, 4=语音方案, 5=重看连接教程, 6=返回小花主页
        if (btn == VB_BTN_UP) {
            s->focus = (uint8_t)((s->focus + VB_SETTINGS_COUNT - 1u) % VB_SETTINGS_COUNT);
        } else if (btn == VB_BTN_MID) {
            s->focus = (uint8_t)((s->focus + 1u) % VB_SETTINGS_COUNT);
        } else if (btn == VB_BTN_DOWN) {
            if (s->focus == 0) {
                s->cfg.mode = (uint8_t)((s->cfg.mode + 1u) % VB_MODE_COUNT);
                r.save_config = true;
                set_feedback(s, VB_FEEDBACK_SAVED, now_ms);
            } else if (s->focus == 1) {
                s->cfg.send_key = (uint8_t)((s->cfg.send_key + 1u) % VB_SEND_COUNT);
                r.save_config = true;
                set_feedback(s, VB_FEEDBACK_SAVED, now_ms);
            } else if (s->focus == 2) {
                s->cfg.brightness = (uint8_t)((s->cfg.brightness + 1u) % VB_BRIGHT_COUNT);
                r.save_config = true;
                r.brightness_changed = true;
                set_feedback(s, VB_FEEDBACK_SAVED, now_ms);
            } else if (s->focus == 3) {
                s->cfg.os = (uint8_t)((s->cfg.os + 1u) % VB_OS_COUNT);
                r.save_config = true;
                set_feedback(s, VB_FEEDBACK_SAVED, now_ms);
            } else if (s->focus == 4) {
                s->cfg.ime = (uint8_t)((s->cfg.ime + 1u) % VB_IME_COUNT);
                r.save_config = true;
                set_feedback(s, VB_FEEDBACK_SAVED, now_ms);
            } else if (s->focus == 5) {
                go_page(s, VB_PAGE_GUIDE_OS, s->cfg.os);
            } else {
                go_page(s, VB_PAGE_HOME, 0);
            }
        }
        break;

    case VB_PAGE_APP_SWITCH:
        if (!s->connected || !s->switch_active) {
            go_page(s, VB_PAGE_HOME, 0);
            break;
        }
        if (btn == VB_BTN_UP) {
            s->switch_last_ms = now_ms;
            r.hid = VB_ACT_HID_SWITCH_PREV;
        } else if (btn == VB_BTN_MID) {
            s->switch_last_ms = now_ms;
            r.hid = VB_ACT_HID_SWITCH_NEXT;
        } else if (btn == VB_BTN_DOWN) {
            s->switch_active = false;
            s->page = VB_PAGE_HOME;
            s->focus = 0;
            r.hid = VB_ACT_HID_SWITCH_CONFIRM;
        }
        break;
    }
    return r;
}

vb_result_t vb_on_long_start(vb_state_t *s, vb_button_t btn, uint32_t now_ms) {
    vb_result_t r = {0};
    if (btn == VB_BTN_UP && vb_page_uses_up_hold(s)) {
        if (!s->connected) {
            set_feedback(s, VB_FEEDBACK_NEED_BT, now_ms);
            return r;
        }
        if (s->hold_active) return r;
        vb_hid_spec_t spec = vb_hid_spec(&s->cfg);
        s->hold_active = true;
        s->speaking = true;
        s->feedback = VB_FEEDBACK_NONE;
        s->feedback_until_ms = 0;
        if (spec.kind == VB_HID_KIND_NATIVE_HOLD) {
            r.hid = VB_ACT_HID_HOLD_START;
        } else if (spec.kind == VB_HID_KIND_SIM_HOLD_DOUBLE_TAP) {
            r.hid = VB_ACT_HID_DOUBLE_TAP;
        } else {
            r.hid = VB_ACT_HID_TAP;
        }
        return r;
    }
    if (btn == VB_BTN_DOWN && s->page == VB_PAGE_HOME) {
        if (s->speaking) return r;
        if (!s->connected) {
            set_feedback(s, VB_FEEDBACK_NEED_BT, now_ms);
            return r;
        }
        s->page = VB_PAGE_APP_SWITCH;
        s->focus = 0;
        s->switch_active = true;
        s->switch_last_ms = now_ms;
        s->feedback = VB_FEEDBACK_NONE;
        s->feedback_until_ms = 0;
        r.hid = VB_ACT_HID_SWITCH_OPEN;
        return r;
    }
    if (btn == VB_BTN_DOWN && s->page == VB_PAGE_APP_SWITCH) {
        s->switch_active = false;
        s->page = VB_PAGE_HOME;
        s->focus = 0;
        r.hid = VB_ACT_HID_SWITCH_CANCEL;
        return r;
    }
    if (btn == VB_BTN_DOWN && s->page != VB_PAGE_HOME) {
        s->cfg.onboarded = 1;
        go_page(s, VB_PAGE_HOME, 0);
        r.save_config = true;
        return r;
    }
    return r;
}

vb_result_t vb_on_long_release(vb_state_t *s, vb_button_t btn, uint32_t now_ms) {
    vb_result_t r = {0};
    if (btn == VB_BTN_UP && s->hold_active) {
        s->hold_active = false;
        s->speaking = false;
        if (!s->connected) {
            return r;
        }
        vb_hid_spec_t spec = vb_hid_spec(&s->cfg);
        if (spec.kind == VB_HID_KIND_NATIVE_HOLD) {
            r.hid = VB_ACT_HID_HOLD_END;
        } else if (spec.kind == VB_HID_KIND_SIM_HOLD_DOUBLE_TAP) {
            r.hid = VB_ACT_HID_DOUBLE_TAP;
        } else {
            r.hid = VB_ACT_HID_TAP;
        }
        set_feedback(s, VB_FEEDBACK_SENT_STOP, now_ms);
        if (s->page == VB_PAGE_GUIDE_TEST && s->trial_count < 255) {
            s->trial_count++;
        }
    }
    return r;
}

vb_result_t vb_on_tick(vb_state_t *s, uint32_t now_ms) {
    vb_result_t r = {0};
    if (s->page == VB_PAGE_APP_SWITCH && s->switch_active) {
        if ((now_ms - s->switch_last_ms) >= VB_SWITCH_TIMEOUT_MS) {
            s->switch_active = false;
            s->page = VB_PAGE_HOME;
            s->focus = 0;
            r.hid = VB_ACT_HID_SWITCH_CANCEL;
        }
    }
    return r;
}

void vb_on_hid_result(vb_state_t *s, vb_hid_action_t act, bool ok, uint32_t now_ms) {
    if (act == VB_ACT_NONE) return;
    if (!ok) {
        if (act == VB_ACT_HID_SWITCH_OPEN || act == VB_ACT_HID_SWITCH_NEXT || act == VB_ACT_HID_SWITCH_PREV) {
            s->switch_active = false;
            s->page = VB_PAGE_HOME;
            s->focus = 0;
        } else if (act != VB_ACT_HID_SEND_MSG) {
            reset_speech_flags(s);
        }
        set_feedback(s, VB_FEEDBACK_SEND_FAIL, now_ms);
        return;
    }
    if (act == VB_ACT_HID_SEND_MSG) {
        set_feedback(s, VB_FEEDBACK_MSG_SENT, now_ms);
        return;
    }
    if (act == VB_ACT_HID_SWITCH_CONFIRM) {
        set_feedback(s, VB_FEEDBACK_APP_SWITCHED, now_ms);
        return;
    }
    if (act == VB_ACT_HID_SWITCH_CANCEL) {
        set_feedback(s, VB_FEEDBACK_APP_CANCELED, now_ms);
        return;
    }
    if (s->cfg.mode == VB_MODE_TOGGLE &&
        (act == VB_ACT_HID_TAP || act == VB_ACT_HID_DOUBLE_TAP)) {
        s->toggle_active = !s->toggle_active;
        s->speaking = s->toggle_active;
        set_feedback(s, s->toggle_active ? VB_FEEDBACK_SENT_START : VB_FEEDBACK_SENT_STOP, now_ms);
        if (s->page == VB_PAGE_GUIDE_TEST && !s->toggle_active && s->trial_count < 255) {
            s->trial_count++;
        }
    }
}

void vb_on_connection_change(vb_state_t *s, bool connected) {
    s->connected = connected;
    if (!connected) {
        reset_speech_flags(s);
        if (s->page == VB_PAGE_APP_SWITCH || s->switch_active) {
            s->switch_active = false;
            s->page = VB_PAGE_HOME;
            s->focus = 0;
        }
    }
}

vb_feedback_t vb_active_feedback(const vb_state_t *s, uint32_t now_ms) {
    if (s->feedback == VB_FEEDBACK_NONE) return VB_FEEDBACK_NONE;
    if ((int32_t)(now_ms - s->feedback_until_ms) >= 0) return VB_FEEDBACK_NONE;
    return s->feedback;
}
