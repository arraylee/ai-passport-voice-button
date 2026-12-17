#include "ui_render.h"
#include "ui_font.h"
#include "flower.h"
#include <string.h>

#ifdef UI_HOST_STRICT_GLYPHS
int ui_missing_glyph_count = 0;
#endif

// Warm botanical palette (RGB888 -> big-endian RGB565)
static inline uint16_t rgb_be(uint8_t r, uint8_t g, uint8_t b) {
    uint16_t v = (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
    return (uint16_t)((v >> 8) | ((v & 0xFFu) << 8));
}

static inline uint16_t be_to_native(uint16_t be) {
    return (uint16_t)((be >> 8) | ((be & 0xFFu) << 8));
}

static inline uint16_t native_to_be(uint16_t v) {
    return (uint16_t)((v >> 8) | ((v & 0xFFu) << 8));
}

static inline uint16_t blend_be(uint16_t bg_be, uint16_t fg_be, uint8_t a4) {
    if (a4 == 0) return bg_be;
    if (a4 >= 15) return fg_be;
    uint16_t bg = be_to_native(bg_be);
    uint16_t fg = be_to_native(fg_be);
    unsigned br = (bg >> 11) & 31u, bgc = (bg >> 5) & 63u, bb = bg & 31u;
    unsigned fr = (fg >> 11) & 31u, fgc = (fg >> 5) & 63u, fb = fg & 31u;
    unsigned inv = 15u - a4;
    unsigned r = (br * inv + fr * a4 + 7u) / 15u;
    unsigned g = (bgc * inv + fgc * a4 + 7u) / 15u;
    unsigned b = (bb * inv + fb * a4 + 7u) / 15u;
    return native_to_be((uint16_t)((r << 11) | (g << 5) | b));
}

#define COL_BG          rgb_be(0xF5, 0xF3, 0xEE)
#define COL_CARD        rgb_be(0xEB, 0xE7, 0xDD)
#define COL_CARD_LIGHT  rgb_be(0xDC, 0xEB, 0xE3)
#define COL_CARD_SEL    rgb_be(0x24, 0x7A, 0x63)
#define COL_CARD_OK     rgb_be(0x27, 0x85, 0x66)
#define COL_CARD_WARN   rgb_be(0xF7, 0xE8, 0xD0)
#define COL_CARD_TALK   rgb_be(0xE2, 0x64, 0x3D)
#define COL_BORDER      rgb_be(0xD4, 0xD0, 0xC5)
#define COL_TEXT        rgb_be(0x23, 0x38, 0x3A)
#define COL_TEXT_SUB    rgb_be(0x5F, 0x6F, 0x68)
#define COL_TEXT_ACCENT rgb_be(0x1C, 0x69, 0x54)
#define COL_TEXT_WARN   rgb_be(0x99, 0x4E, 0x10)
#define COL_TEXT_WHITE  rgb_be(0xFF, 0xFF, 0xFF)
#define COL_BAR_TRACK   rgb_be(0xDC, 0xE4, 0xDF)

static void fill_rect(const ui_band_t *b, int x, int y, int w, int h, uint16_t col) {
    int x0 = x < 0 ? 0 : x;
    int x1 = (x + w) > UI_W ? UI_W : (x + w);
    int y0 = y < b->y0 ? b->y0 : y;
    int y1 = (y + h) > (b->y0 + b->h) ? (b->y0 + b->h) : (y + h);
    if (x0 >= x1 || y0 >= y1) return;
    for (int py = y0; py < y1; py++) {
        uint16_t *row = b->buf + (py - b->y0) * UI_W;
        for (int px = x0; px < x1; px++) {
            row[px] = col;
        }
    }
}

static void fill_rrect(const ui_band_t *b, int x, int y, int w, int h, int r, uint16_t col) {
    if (r <= 0) { fill_rect(b, x, y, w, h, col); return; }
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    int y0 = y < b->y0 ? b->y0 : y;
    int y1 = (y + h) > (b->y0 + b->h) ? (b->y0 + b->h) : (y + h);
    if (y0 >= y1) return;
    int r2 = r * r;
    for (int py = y0; py < y1; py++) {
        int dy = 0;
        if (py < y + r) dy = (y + r) - py;
        else if (py >= y + h - r) dy = py - (y + h - r - 1);
        int inset = 0;
        if (dy > 0) {
            int dx = r;
            while (dx > 0 && dx * dx + dy * dy > r2) dx--;
            inset = r - dx;
        }
        int lx = x + inset;
        int rx = x + w - inset;
        if (lx < 0) lx = 0;
        if (rx > UI_W) rx = UI_W;
        uint16_t *row = b->buf + (py - b->y0) * UI_W;
        for (int px = lx; px < rx; px++) row[px] = col;
    }
}

static uint32_t utf8_next(const char **p) {
    const uint8_t *s = (const uint8_t *)*p;
    if (!*s) return 0;
    uint32_t cp;
    if (s[0] < 0x80u) {
        cp = s[0]; *p += 1;
    } else if ((s[0] & 0xE0u) == 0xC0u && s[1]) {
        cp = ((uint32_t)(s[0] & 0x1Fu) << 6) | (s[1] & 0x3Fu); *p += 2;
    } else if ((s[0] & 0xF0u) == 0xE0u && s[1] && s[2]) {
        cp = ((uint32_t)(s[0] & 0x0Fu) << 12) | ((uint32_t)(s[1] & 0x3Fu) << 6) | (s[2] & 0x3Fu); *p += 3;
    } else if ((s[0] & 0xF8u) == 0xF0u && s[1] && s[2] && s[3]) {
        cp = ((uint32_t)(s[0] & 0x07u) << 18) | ((uint32_t)(s[1] & 0x3Fu) << 12) |
             ((uint32_t)(s[2] & 0x3Fu) << 6) | (s[3] & 0x3Fu); *p += 4;
    } else {
        cp = '?'; *p += 1;
    }
    return cp;
}

static int measure_text(const ui_font_t *font, const char *text) {
    int width = 0;
    const char *p = text;
    uint32_t cp;
    while ((cp = utf8_next(&p)) != 0) {
        const ui_glyph_t *g = ui_font_find(font, cp);
        if (!g) {
#ifdef UI_HOST_STRICT_GLYPHS
            ui_missing_glyph_count++;
#endif
            width += font->line_height / 2;
            continue;
        }
        width += g->advance;
    }
    return width;
}

static void draw_text_xy(const ui_band_t *b, const ui_font_t *font, int x, int y,
                         const char *text, uint16_t col) {
    // Quick vertical reject
    if (y + (int)font->line_height + 4 <= b->y0 || y - 4 >= b->y0 + b->h) {
#ifdef UI_HOST_STRICT_GLYPHS
        (void)measure_text(font, text);
#endif
        return;
    }
    int cx = x;
    const char *p = text;
    uint32_t cp;
    while ((cp = utf8_next(&p)) != 0) {
        const ui_glyph_t *g = ui_font_find(font, cp);
        if (!g) {
#ifdef UI_HOST_STRICT_GLYPHS
            ui_missing_glyph_count++;
#endif
            cx += font->line_height / 2;
            continue;
        }
        int gx = cx + g->x_off;
        int gy = y + g->y_off;
        int gw = g->w;
        int gh = g->h;
        const uint8_t *bm = font->bitmap + g->data_offset;
        int row_stride = (gw + 1) / 2;
        int py0 = gy < b->y0 ? b->y0 : gy;
        int py1 = (gy + gh) > (b->y0 + b->h) ? (b->y0 + b->h) : (gy + gh);
        for (int py = py0; py < py1; py++) {
            const uint8_t *src = bm + (py - gy) * row_stride;
            uint16_t *dst = b->buf + (py - b->y0) * UI_W;
            for (int ix = 0; ix < gw; ix++) {
                int px = gx + ix;
                if (px < 0 || px >= UI_W) continue;
                uint8_t byte = src[ix >> 1];
                uint8_t a4 = (ix & 1) ? (byte & 0x0Fu) : (byte >> 4);
                if (a4) dst[px] = blend_be(dst[px], col, a4);
            }
        }
        cx += g->advance;
    }
}

static void draw_text_center(const ui_band_t *b, const ui_font_t *font, int cx, int y,
                             const char *text, uint16_t col) {
    int w = measure_text(font, text);
    draw_text_xy(b, font, cx - w / 2, y, text, col);
}

static void draw_text_right(const ui_band_t *b, const ui_font_t *font, int rx, int y,
                            const char *text, uint16_t col) {
    int w = measure_text(font, text);
    draw_text_xy(b, font, rx - w, y, text, col);
}

static void draw_flower_in_band(const ui_band_t *b, const vb_state_t *s,
                                uint32_t now_ms, const uint8_t *flower_bin) {
    if (!flower_bin) return;
    int fy0 = UI_FLOWER_Y;
    int fy1 = UI_FLOWER_Y + UI_FLOWER_H;
    int y0 = fy0 < b->y0 ? b->y0 : fy0;
    int y1 = fy1 > (b->y0 + b->h) ? (b->y0 + b->h) : fy1;
    if (y0 >= y1) return;

    vb_feedback_t fb = vb_active_feedback(s, now_ms);
    bool response = s->speaking || fb == VB_FEEDBACK_SENT_START ||
                    fb == VB_FEEDBACK_SENT_STOP || fb == VB_FEEDBACK_MSG_SENT;
    bool offline = !s->connected;
    flower_pose_t pose = flower_pose(now_ms, response, offline);
    const uint8_t *sprite = flower_bin + pose.frame * 120u * 136u * 2u;
    int top = 2 + pose.dy;

    for (int py = y0; py < y1; py++) {
        int row = py - fy0;
        uint16_t *dst = b->buf + (py - b->y0) * UI_W + UI_FLOWER_X;
        if (row >= top && row < top + 136) {
            memcpy(dst, sprite + (row - top) * 240, 240);
        } else {
            for (int x = 0; x < UI_FLOWER_W; x++) dst[x] = COL_BG;
        }
    }
}

bool ui_page_has_flower(const vb_state_t *s) {
    return s->page == VB_PAGE_HOME;
}

const char *ui_shortcut_short(const vb_config_t *cfg) {
#ifdef VOICE_BUTTON_LANG_EN
    if (cfg->os == VB_OS_MAC) {
        if (cfg->ime == VB_IME_SYSTEM) return "2x R-Opt";
        if (cfg->ime == VB_IME_WETYPE) return "R-Shift";
        return "R-Option";
    }
    if (cfg->ime == VB_IME_SYSTEM) return "Win + H";
    return "Ctrl + Win";
#else
    if (cfg->os == VB_OS_MAC) {
        if (cfg->ime == VB_IME_SYSTEM) return "双击右Opt";
        if (cfg->ime == VB_IME_WETYPE) return "右Shift";
        return "右Option";
    }
    if (cfg->ime == VB_IME_SYSTEM) return "Win + H";
    return "Ctrl + Win";
#endif
}

static const char *os_name_short(uint8_t os) {
    return os == VB_OS_WIN ? "Win" : "Mac";
}

static const char *ime_name_short(uint8_t ime) {
#ifdef VOICE_BUTTON_LANG_EN
    if (ime == VB_IME_SYSTEM) return "Built-in";
    if (ime == VB_IME_WETYPE) return "WeType";
    return "AI Voice";
#else
    if (ime == VB_IME_SYSTEM) return "系统自带";
    if (ime == VB_IME_WETYPE) return "微信输入法";
    return "AI语音";
#endif
}

static void draw_guide_header(const ui_band_t *b, int step, const char *title) {
#ifdef VOICE_BUTTON_LANG_EN
    static const char *steps[] = {
        "Step 1 / 6", "Step 2 / 6", "Step 3 / 6",
        "Step 4 / 6", "Step 5 / 6", "Step 6 / 6"
    };
    const char *label = (step >= 1 && step <= 6) ? steps[step - 1] : "Guide";
#else
    static const char *steps[] = {
        "引导 1 / 6", "引导 2 / 6", "引导 3 / 6",
        "引导 4 / 6", "引导 5 / 6", "引导 6 / 6"
    };
    const char *label = (step >= 1 && step <= 6) ? steps[step - 1] : "使用引导";
#endif
    draw_text_center(b, &ui_font_14, 120, 15, label, COL_TEXT_ACCENT);
    fill_rrect(b, 36, 36, 168, 5, 2, COL_BAR_TRACK);
    if (step >= 1 && step <= 6) {
        fill_rrect(b, 36, 36, (168 * step) / 6, 5, 2, COL_CARD_OK);
    }
    draw_text_center(b, &ui_font_22, 120, 48, title, COL_TEXT);
}

static void draw_choice_card(const ui_band_t *b, int x, int y, int w, int h,
                             bool selected, const char *title, const char *sub) {
    uint16_t bg = selected ? COL_CARD_SEL : COL_CARD;
    uint16_t fg = selected ? COL_TEXT_WHITE : COL_TEXT;
    uint16_t sfg = selected ? COL_CARD_LIGHT : COL_TEXT_SUB;
    fill_rrect(b, x, y, w, h, 10, bg);
    draw_text_xy(b, &ui_font_16, x + 14, y + (sub ? 7 : (h - 20) / 2),
                 selected ? "●" : "○", fg);
    draw_text_xy(b, &ui_font_16, x + 36, y + (sub ? 7 : (h - 20) / 2), title, fg);
    if (sub) {
        draw_text_xy(b, &ui_font_14, x + 36, y + h - 24, sub, sfg);
    }
}

static const char *send_key_name(const vb_config_t *cfg) {
#ifdef VOICE_BUTTON_LANG_EN
    if (cfg->send_key == VB_SEND_OFF) return "Off";
    if (cfg->send_key == VB_SEND_MOD_ENTER) return cfg->os == VB_OS_MAC ? "Cmd+Ent" : "Ctrl+Ent";
    return "Enter";
#else
    if (cfg->send_key == VB_SEND_OFF) return "关闭";
    if (cfg->send_key == VB_SEND_MOD_ENTER) return cfg->os == VB_OS_MAC ? "Cmd+Enter" : "Ctrl+Enter";
    return "Enter";
#endif
}

static const char *bright_name(uint8_t level) {
#ifdef VOICE_BUTTON_LANG_EN
    if (level == VB_BRIGHT_LOW) return "Low 20%";
    if (level == VB_BRIGHT_HIGH) return "High 85%";
    return "Mid 50%";
#else
    if (level == VB_BRIGHT_LOW) return "低 20%";
    if (level == VB_BRIGHT_HIGH) return "高 85%";
    return "中 50%";
#endif
}

static void draw_key_tile(const ui_band_t *b, int x, int y, int w, int h,
                          uint16_t bg, uint16_t kcol, uint16_t acol,
                          const char *key_lbl, const char *act_lbl) {
    fill_rrect(b, x, y, w, h, 10, bg);
    draw_text_center(b, &ui_font_14, x + w / 2, y + 6, key_lbl, kcol);
    draw_text_center(b, &ui_font_16, x + w / 2, y + 24, act_lbl, acol);
}

static void render_home(const ui_band_t *b, const vb_state_t *s,
                        uint32_t now_ms, const uint8_t *flower_bin) {
    vb_feedback_t fb = vb_active_feedback(s, now_ms);

    uint16_t pill_bg = COL_CARD_OK;
    uint16_t pill_fg = COL_TEXT_WHITE;
#ifdef VOICE_BUTTON_LANG_EN
    const char *pill_text = "Connected";
    if (!s->connected) {
        pill_bg = COL_CARD_WARN;
        pill_fg = COL_TEXT_WARN;
        pill_text = "Waiting for Bluetooth";
    } else if (fb == VB_FEEDBACK_SEND_FAIL) {
        pill_bg = COL_CARD_WARN;
        pill_fg = COL_TEXT_WARN;
        pill_text = "Send failed · Check BT";
    } else if (fb == VB_FEEDBACK_SEND_DISABLED) {
        pill_bg = COL_CARD_WARN;
        pill_fg = COL_TEXT_WARN;
        pill_text = "Send Off · Tap Down";
    } else if (s->speaking) {
        pill_bg = COL_CARD_TALK;
        pill_fg = COL_TEXT_WHITE;
        pill_text = (s->cfg.mode == VB_MODE_HOLD) ? "● Speaking · Release" : "● Listening · Tap Up";
    } else if (fb == VB_FEEDBACK_MSG_SENT) {
        pill_bg = COL_CARD_OK;
        pill_fg = COL_TEXT_WHITE;
        pill_text = "✓ Message Sent";
    } else if (fb == VB_FEEDBACK_APP_SWITCHED) {
        pill_bg = COL_CARD_OK;
        pill_fg = COL_TEXT_WHITE;
        pill_text = "✓ App Switched";
    } else if (fb == VB_FEEDBACK_APP_CANCELED) {
        pill_bg = COL_CARD_LIGHT;
        pill_fg = COL_TEXT_ACCENT;
        pill_text = "Switch Canceled";
    } else if (fb == VB_FEEDBACK_SENT_STOP) {
        pill_bg = COL_CARD_OK;
        pill_fg = COL_TEXT_WHITE;
        pill_text = "✓ Voice Stopped";
    } else {
        if (s->cfg.os == VB_OS_MAC) {
            pill_text = (s->cfg.ime == VB_IME_SYSTEM) ? "● Mac · Built-in Voice" :
                        (s->cfg.ime == VB_IME_WETYPE) ? "● Mac · WeType Voice" :
                                                        "● Mac · AI Voice App";
        } else {
            pill_text = (s->cfg.ime == VB_IME_SYSTEM) ? "● Win · Built-in Win+H" :
                        (s->cfg.ime == VB_IME_WETYPE) ? "● Win · WeType Voice" :
                                                        "● Win · AI Voice App";
        }
    }
    fill_rrect(b, 22, 14, 196, 28, 14, pill_bg);
    draw_text_center(b, &ui_font_14, 120, 18, pill_text, pill_fg);

    draw_flower_in_band(b, s, now_ms, flower_bin);

    bool online = s->connected;
    bool hold_mode = (s->cfg.mode == VB_MODE_HOLD);

    uint16_t t1_bg = s->speaking ? COL_CARD_TALK : (online ? COL_CARD_LIGHT : COL_CARD);
    uint16_t t1_k  = s->speaking ? COL_TEXT_WHITE : (online ? COL_TEXT_ACCENT : COL_TEXT_SUB);
    uint16_t t1_a  = s->speaking ? COL_TEXT_WHITE : (online ? COL_TEXT : COL_TEXT_SUB);
    const char *t1_kl = s->speaking ? (hold_mode ? "Release Up" : "Tap Up")
                                    : (hold_mode ? "Hold Up" : "Tap Up");
    const char *t1_al = s->speaking ? "Stop" : (hold_mode ? "Talk" : "Voice");
    draw_key_tile(b, 20, 192, 96, 48, t1_bg, t1_k, t1_a, t1_kl, t1_al);

    bool send_enabled = (s->cfg.send_key != VB_SEND_OFF);
    bool msg_flash = (fb == VB_FEEDBACK_MSG_SENT);
    bool t2_active = online && send_enabled && !s->speaking;
    uint16_t t2_bg = msg_flash ? COL_CARD_OK : (t2_active ? COL_CARD_LIGHT : COL_CARD);
    uint16_t t2_k  = msg_flash ? COL_TEXT_WHITE : (t2_active ? COL_TEXT_ACCENT : COL_TEXT_SUB);
    uint16_t t2_a  = msg_flash ? COL_TEXT_WHITE : (t2_active ? COL_TEXT : COL_TEXT_SUB);
    const char *t2_al = msg_flash ? "✓ Sent" : (send_enabled ? "Send" : "Off");
    draw_key_tile(b, 124, 192, 96, 48, t2_bg, t2_k, t2_a, "Tap Mid", t2_al);

    bool sw_flash = (fb == VB_FEEDBACK_APP_SWITCHED);
    bool t3_active = online && !s->speaking;
    uint16_t t3_bg = sw_flash ? COL_CARD_OK : (t3_active ? COL_CARD_LIGHT : COL_CARD);
    uint16_t t3_k  = sw_flash ? COL_TEXT_WHITE : (t3_active ? COL_TEXT_ACCENT : COL_TEXT_SUB);
    uint16_t t3_a  = sw_flash ? COL_TEXT_WHITE : (t3_active ? COL_TEXT : COL_TEXT_SUB);
    draw_key_tile(b, 20, 248, 96, 48, t3_bg, t3_k, t3_a, "Hold Down", "Switch");

    draw_key_tile(b, 124, 248, 96, 48, COL_CARD_LIGHT, COL_TEXT_ACCENT, COL_TEXT,
                  "Tap Down", "Settings");
#else
    const char *pill_text = "已连接";
    if (!s->connected) {
        pill_bg = COL_CARD_WARN;
        pill_fg = COL_TEXT_WARN;
        pill_text = "未连接 · 蓝牙连 AI Passport Voice";
    } else if (fb == VB_FEEDBACK_SEND_FAIL) {
        pill_bg = COL_CARD_WARN;
        pill_fg = COL_TEXT_WARN;
        pill_text = "发送失败 · 请检查蓝牙";
    } else if (fb == VB_FEEDBACK_SEND_DISABLED) {
        pill_bg = COL_CARD_WARN;
        pill_fg = COL_TEXT_WARN;
        pill_text = "发送键已关闭 · 短按下设置";
    } else if (s->speaking) {
        pill_bg = COL_CARD_TALK;
        pill_fg = COL_TEXT_WHITE;
        pill_text = (s->cfg.mode == VB_MODE_HOLD) ? "● 正在说话 · 松开结束" : "● 语音已开 · 再按结束";
    } else if (fb == VB_FEEDBACK_MSG_SENT) {
        pill_bg = COL_CARD_OK;
        pill_fg = COL_TEXT_WHITE;
        pill_text = "✓ 已发送消息";
    } else if (fb == VB_FEEDBACK_APP_SWITCHED) {
        pill_bg = COL_CARD_OK;
        pill_fg = COL_TEXT_WHITE;
        pill_text = "✓ 已切换应用";
    } else if (fb == VB_FEEDBACK_APP_CANCELED) {
        pill_bg = COL_CARD_LIGHT;
        pill_fg = COL_TEXT_ACCENT;
        pill_text = "已取消切换应用";
    } else if (fb == VB_FEEDBACK_SENT_STOP) {
        pill_bg = COL_CARD_OK;
        pill_fg = COL_TEXT_WHITE;
        pill_text = "✓ 已结束说话";
    } else {
        if (s->cfg.os == VB_OS_MAC) {
            pill_text = (s->cfg.ime == VB_IME_SYSTEM) ? "● 已连接 · Mac 系统听写" :
                        (s->cfg.ime == VB_IME_WETYPE) ? "● 已连接 · Mac 微信输入" :
                                                        "● 已连接 · Mac AI语音";
        } else {
            pill_text = (s->cfg.ime == VB_IME_SYSTEM) ? "● 已连接 · Win 系统语音" :
                        (s->cfg.ime == VB_IME_WETYPE) ? "● 已连接 · Win 微信输入" :
                                                        "● 已连接 · Win AI语音";
        }
    }
    if (!s->connected) {
        fill_rrect(b, 20, 14, 200, 28, 14, pill_bg);
        draw_text_center(b, &ui_font_14, 120, 18, "未连接 · 等待电脑蓝牙", pill_fg);
    } else {
        fill_rrect(b, 24, 14, 192, 28, 14, pill_bg);
        draw_text_center(b, &ui_font_14, 120, 18, pill_text, pill_fg);
    }

    draw_flower_in_band(b, s, now_ms, flower_bin);

    bool online = s->connected;
    bool hold_mode = (s->cfg.mode == VB_MODE_HOLD);

    uint16_t t1_bg = s->speaking ? COL_CARD_TALK : (online ? COL_CARD_LIGHT : COL_CARD);
    uint16_t t1_k  = s->speaking ? COL_TEXT_WHITE : (online ? COL_TEXT_ACCENT : COL_TEXT_SUB);
    uint16_t t1_a  = s->speaking ? COL_TEXT_WHITE : (online ? COL_TEXT : COL_TEXT_SUB);
    const char *t1_kl = s->speaking ? (hold_mode ? "松开上键" : "再按上键")
                                    : (hold_mode ? "长按上键" : "短按上键");
    const char *t1_al = s->speaking ? "结束说话" : (hold_mode ? "语音说话" : "语音开关");
    draw_key_tile(b, 20, 192, 96, 48, t1_bg, t1_k, t1_a, t1_kl, t1_al);

    bool send_enabled = (s->cfg.send_key != VB_SEND_OFF);
    bool msg_flash = (fb == VB_FEEDBACK_MSG_SENT);
    bool t2_active = online && send_enabled && !s->speaking;
    uint16_t t2_bg = msg_flash ? COL_CARD_OK : (t2_active ? COL_CARD_LIGHT : COL_CARD);
    uint16_t t2_k  = msg_flash ? COL_TEXT_WHITE : (t2_active ? COL_TEXT_ACCENT : COL_TEXT_SUB);
    uint16_t t2_a  = msg_flash ? COL_TEXT_WHITE : (t2_active ? COL_TEXT : COL_TEXT_SUB);
    const char *t2_al = msg_flash ? "✓ 已发送" : (send_enabled ? "发送消息" : "发送已关");
    draw_key_tile(b, 124, 192, 96, 48, t2_bg, t2_k, t2_a, "短按中键", t2_al);

    bool sw_flash = (fb == VB_FEEDBACK_APP_SWITCHED);
    bool t3_active = online && !s->speaking;
    uint16_t t3_bg = sw_flash ? COL_CARD_OK : (t3_active ? COL_CARD_LIGHT : COL_CARD);
    uint16_t t3_k  = sw_flash ? COL_TEXT_WHITE : (t3_active ? COL_TEXT_ACCENT : COL_TEXT_SUB);
    uint16_t t3_a  = sw_flash ? COL_TEXT_WHITE : (t3_active ? COL_TEXT : COL_TEXT_SUB);
    draw_key_tile(b, 20, 248, 96, 48, t3_bg, t3_k, t3_a, "长按下键", "切换应用");

    draw_key_tile(b, 124, 248, 96, 48, COL_CARD_LIGHT, COL_TEXT_ACCENT, COL_TEXT,
                  "短按下键", "模式设置");
#endif
}

static void render_settings(const ui_band_t *b, const vb_state_t *s, uint32_t now_ms) {
    vb_feedback_t fb = vb_active_feedback(s, now_ms);
#ifdef VOICE_BUTTON_LANG_EN
    draw_text_center(b, &ui_font_16, 120, 16, "Mode & Power Settings", COL_TEXT_ACCENT);
    fill_rect(b, 26, 40, 188, 1, COL_BORDER);

    const char *labels[VB_SETTINGS_COUNT] = {
        "Talk Mode", "Send Key", "Brightness", "Computer", "Voice App", "Setup Guide", "Back Home"
    };
    const char *values[VB_SETTINGS_COUNT] = {
        s->cfg.mode == VB_MODE_HOLD ? "Hold Up" : "Tap Up",
        send_key_name(&s->cfg),
        bright_name(s->cfg.brightness),
        os_name_short(s->cfg.os),
        ime_name_short(s->cfg.ime),
        "→",
        "→"
    };
#else
    draw_text_center(b, &ui_font_16, 120, 16, "模式与省电设置", COL_TEXT_ACCENT);
    fill_rect(b, 26, 40, 188, 1, COL_BORDER);

    const char *labels[VB_SETTINGS_COUNT] = {
        "说话模式", "发送按键", "屏幕亮度", "电脑系统", "语音方案", "重看连接教程", "返回小花主页"
    };
    const char *values[VB_SETTINGS_COUNT] = {
        s->cfg.mode == VB_MODE_HOLD ? "长按上键" : "按上开关",
        send_key_name(&s->cfg),
        bright_name(s->cfg.brightness),
        os_name_short(s->cfg.os),
        ime_name_short(s->cfg.ime),
        "→",
        "→"
    };
#endif

    int visible = 5;
    int scroll = 0;
    if (s->focus >= visible) {
        scroll = (int)s->focus - visible + 1;
    }
    if (scroll > (int)VB_SETTINGS_COUNT - visible) {
        scroll = (int)VB_SETTINGS_COUNT - visible;
    }

    for (int row = 0; row < visible; row++) {
        int i = scroll + row;
        int y = 48 + row * 39;
        bool sel = (s->focus == (uint8_t)i);
        fill_rrect(b, 14, y, 204, 33, 8, sel ? COL_CARD_SEL : COL_CARD);
        draw_text_xy(b, &ui_font_16, 24, y + 5, labels[i], sel ? COL_TEXT_WHITE : COL_TEXT);
        draw_text_right(b, &ui_font_16, 208, y + 5, values[i],
                        sel ? COL_TEXT_WHITE : COL_TEXT_ACCENT);
    }

    int track_y = 50, track_h = 186;
    fill_rrect(b, 223, track_y, 4, track_h, 2, COL_BAR_TRACK);
    int thumb_h = (track_h * visible) / (int)VB_SETTINGS_COUNT;
    int thumb_y = track_y + ((track_h - thumb_h) * scroll) / ((int)VB_SETTINGS_COUNT - visible);
    fill_rrect(b, 223, thumb_y, 4, thumb_h, 2, COL_CARD_OK);

    fill_rrect(b, 14, 246, 212, 26, 8, fb == VB_FEEDBACK_SAVED ? COL_CARD_LIGHT : COL_CARD);
#ifdef VOICE_BUTTON_LANG_EN
    if (s->focus == 2) {
        draw_text_center(b, &ui_font_14, 120, 249, "Dim 15s · Sleep 45s (BT On)", COL_TEXT_ACCENT);
    } else if (fb == VB_FEEDBACK_SAVED) {
        draw_text_xy(b, &ui_font_14, 24, 249, "✓ Saved · Key:", COL_TEXT_ACCENT);
        draw_text_right(b, &ui_font_14, 216, 249, ui_shortcut_short(&s->cfg), COL_TEXT_ACCENT);
    } else {
        draw_text_xy(b, &ui_font_14, 24, 249, "Active Key:", COL_TEXT_SUB);
        draw_text_right(b, &ui_font_14, 216, 249, ui_shortcut_short(&s->cfg), COL_TEXT);
    }
    draw_text_center(b, &ui_font_14, 120, 282, "Up/Mid Move · Down OK", COL_TEXT_SUB);
#else
    if (s->focus == 2) {
        draw_text_center(b, &ui_font_14, 120, 249, "15秒变暗 · 45秒息屏不断连", COL_TEXT_ACCENT);
    } else if (fb == VB_FEEDBACK_SAVED) {
        draw_text_xy(b, &ui_font_14, 24, 249, "✓ 已保存 · 发键：", COL_TEXT_ACCENT);
        draw_text_right(b, &ui_font_14, 216, 249, ui_shortcut_short(&s->cfg), COL_TEXT_ACCENT);
    } else {
        draw_text_xy(b, &ui_font_14, 24, 249, "当前发键：", COL_TEXT_SUB);
        draw_text_right(b, &ui_font_14, 216, 249, ui_shortcut_short(&s->cfg), COL_TEXT);
    }
    draw_text_center(b, &ui_font_14, 120, 282, "上中切换 · 下键确认", COL_TEXT_SUB);
#endif
}

static void render_guide_os(const ui_band_t *b, const vb_state_t *s) {
#ifdef VOICE_BUTTON_LANG_EN
    draw_guide_header(b, 1, "Select Computer");
    draw_text_center(b, &ui_font_14, 120, 82, "Works on Mac & Windows", COL_TEXT_SUB);
    draw_choice_card(b, 20, 110, 200, 62, s->focus == VB_OS_MAC,
                     "Mac", "macOS Bluetooth");
    draw_choice_card(b, 20, 184, 200, 62, s->focus == VB_OS_WIN,
                     "Windows PC", "Win 10 / 11 Bluetooth");
    draw_text_center(b, &ui_font_14, 120, 280, "Up/Mid Move · Down OK", COL_TEXT_SUB);
#else
    draw_guide_header(b, 1, "选择你的电脑");
    draw_text_center(b, &ui_font_14, 120, 82, "Mac 和 Windows 都支持", COL_TEXT_SUB);
    draw_choice_card(b, 20, 110, 200, 62, s->focus == VB_OS_MAC,
                     "Mac 电脑", "macOS 蓝牙键盘直连");
    draw_choice_card(b, 20, 184, 200, 62, s->focus == VB_OS_WIN,
                     "Windows 电脑", "Win10 / Win11 蓝牙直连");
    draw_text_center(b, &ui_font_14, 120, 280, "上中切换 · 下键确认", COL_TEXT_SUB);
#endif
}

static void render_guide_ime(const ui_band_t *b, const vb_state_t *s) {
#ifdef VOICE_BUTTON_LANG_EN
    draw_guide_header(b, 2, "Voice Input App");
    draw_choice_card(b, 18, 86, 204, 54, s->focus == VB_IME_SYSTEM,
                     "Built-in (No App)",
                     s->cfg.os == VB_OS_MAC ? "Dictation · 2x R-Opt" : "Win Voice · Win+H");
    draw_choice_card(b, 18, 148, 204, 54, s->focus == VB_IME_WETYPE,
                     "WeType / Custom",
                     s->cfg.os == VB_OS_MAC ? "Toggle · Right Shift" : "Shortcut · Ctrl+Win");
    draw_choice_card(b, 18, 210, 204, 54, s->focus == VB_IME_AI,
                     "AI Voice App",
                     "Wispr / Typeless / AI");
    draw_text_center(b, &ui_font_14, 120, 280, "Up/Mid Move · Down OK", COL_TEXT_SUB);
#else
    draw_guide_header(b, 2, "选择语音方案");
    draw_choice_card(b, 18, 86, 204, 54, s->focus == VB_IME_SYSTEM,
                     "系统自带 (免安装)",
                     s->cfg.os == VB_OS_MAC ? "Mac 听写 · 双击右Opt" : "Win 自带 · Win + H");
    draw_choice_card(b, 18, 148, 204, 54, s->focus == VB_IME_WETYPE,
                     "微信输入法",
                     s->cfg.os == VB_OS_MAC ? "免费好用 · 右Shift触发" : "免费好用 · Ctrl+Win");
    draw_choice_card(b, 18, 210, 204, 54, s->focus == VB_IME_AI,
                     "AI 语音工具",
                     "豆包 / 闪电说 / Typeless");
    draw_text_center(b, &ui_font_14, 120, 280, "上中切换 · 下键确认", COL_TEXT_SUB);
#endif
}

static void render_guide_mode(const ui_band_t *b, const vb_state_t *s) {
#ifdef VOICE_BUTTON_LANG_EN
    draw_guide_header(b, 3, "Talk Mode");
    draw_text_center(b, &ui_font_14, 120, 82, "Change anytime in Settings", COL_TEXT_SUB);
    draw_choice_card(b, 18, 108, 204, 66, s->focus == VB_MODE_HOLD,
                     "Hold to Talk", "Hold Up to talk, release");
    draw_choice_card(b, 18, 186, 204, 66, s->focus == VB_MODE_TOGGLE,
                     "Tap to Toggle", "Tap Up: start & stop");
    draw_text_center(b, &ui_font_14, 120, 280, "Up/Mid Move · Down OK", COL_TEXT_SUB);
#else
    draw_guide_header(b, 3, "选择说话模式");
    draw_text_center(b, &ui_font_14, 120, 82, "之后随时可在设置里修改", COL_TEXT_SUB);
    draw_choice_card(b, 18, 108, 204, 66, s->focus == VB_MODE_HOLD,
                     "长按说话模式", "长按上键说，松开即停");
    draw_choice_card(b, 18, 186, 204, 66, s->focus == VB_MODE_TOGGLE,
                     "点按开关模式", "按上键开始，再按结束");
    draw_text_center(b, &ui_font_14, 120, 280, "上中切换 · 下键确认", COL_TEXT_SUB);
#endif
}

static void render_guide_pair(const ui_band_t *b, const vb_state_t *s) {
#ifdef VOICE_BUTTON_LANG_EN
    draw_guide_header(b, 4, "Pair Bluetooth");
    if (s->connected) {
        fill_rrect(b, 20, 84, 200, 34, 10, COL_CARD_OK);
        draw_text_center(b, &ui_font_16, 120, 90, "✓ Connected!", COL_TEXT_WHITE);
        fill_rrect(b, 18, 130, 204, 114, 12, COL_CARD);
        draw_text_center(b, &ui_font_16, 120, 146,
                         s->cfg.os == VB_OS_MAC ? "Paired with your Mac" : "Paired with Windows",
                         COL_TEXT);
        draw_text_center(b, &ui_font_14, 120, 178, "Next: set voice shortcut", COL_TEXT_SUB);
        draw_text_center(b, &ui_font_14, 120, 204, "(Uses computer microphone)", COL_TEXT_SUB);
        fill_rrect(b, 30, 260, 180, 34, 10, COL_CARD_SEL);
        draw_text_center(b, &ui_font_16, 120, 266, "Down: Next Step", COL_TEXT_WHITE);
    } else {
        fill_rrect(b, 20, 84, 200, 32, 10, COL_CARD_WARN);
        draw_text_center(b, &ui_font_14, 120, 90, "○ Waiting for Bluetooth...", COL_TEXT_WARN);
        fill_rrect(b, 18, 126, 204, 130, 12, COL_CARD);
        if (s->cfg.os == VB_OS_MAC) {
            draw_text_xy(b, &ui_font_14, 26, 138, "1. System Settings -> BT", COL_TEXT);
            draw_text_xy(b, &ui_font_14, 26, 162, "2. Pair keyboard device:", COL_TEXT);
        } else {
            draw_text_xy(b, &ui_font_14, 26, 138, "1. Settings -> Bluetooth", COL_TEXT);
            draw_text_xy(b, &ui_font_14, 26, 162, "2. Add device & connect:", COL_TEXT);
        }
        fill_rrect(b, 28, 188, 184, 30, 8, COL_CARD_LIGHT);
        draw_text_center(b, &ui_font_16, 120, 192, "AI Passport Voice", COL_TEXT_ACCENT);
        draw_text_center(b, &ui_font_14, 120, 228, "Turns green when paired", COL_TEXT_SUB);
        draw_text_center(b, &ui_font_14, 120, 280, "Up: Back · Down: Skip", COL_TEXT_SUB);
    }
#else
    draw_guide_header(b, 4, "连接电脑蓝牙");
    if (s->connected) {
        fill_rrect(b, 20, 84, 200, 34, 10, COL_CARD_OK);
        draw_text_center(b, &ui_font_16, 120, 90, "✓ 蓝牙已连接！", COL_TEXT_WHITE);
        fill_rrect(b, 18, 130, 204, 114, 12, COL_CARD);
        draw_text_center(b, &ui_font_16, 120, 146,
                         s->cfg.os == VB_OS_MAC ? "已连上你的 Mac" : "已连上你的 Windows",
                         COL_TEXT);
        draw_text_center(b, &ui_font_14, 120, 178, "下一步查看电脑语音设置", COL_TEXT_SUB);
        draw_text_center(b, &ui_font_14, 120, 204, "声音由电脑麦克风采集", COL_TEXT_SUB);
        fill_rrect(b, 30, 260, 180, 34, 10, COL_CARD_SEL);
        draw_text_center(b, &ui_font_16, 120, 266, "按下键：继续设置", COL_TEXT_WHITE);
    } else {
        fill_rrect(b, 20, 84, 200, 32, 10, COL_CARD_WARN);
        draw_text_center(b, &ui_font_14, 120, 90, "○ 等待电脑连接蓝牙…", COL_TEXT_WARN);
        fill_rrect(b, 18, 126, 204, 130, 12, COL_CARD);
        if (s->cfg.os == VB_OS_MAC) {
            draw_text_xy(b, &ui_font_14, 28, 138, "1. 打开 系统设置 → 蓝牙", COL_TEXT);
            draw_text_xy(b, &ui_font_14, 28, 162, "2. 找到并点击连接：", COL_TEXT);
        } else {
            draw_text_xy(b, &ui_font_14, 28, 138, "1. 打开 设置 → 蓝牙和设备", COL_TEXT);
            draw_text_xy(b, &ui_font_14, 28, 162, "2. 添加蓝牙设备，连接：", COL_TEXT);
        }
        fill_rrect(b, 28, 188, 184, 30, 8, COL_CARD_LIGHT);
        draw_text_center(b, &ui_font_16, 120, 192, "AI Passport Voice", COL_TEXT_ACCENT);
        draw_text_center(b, &ui_font_14, 120, 228, "连上后会自动显示已连接", COL_TEXT_SUB);
        draw_text_center(b, &ui_font_14, 120, 280, "上键返回 · 下键先看后面", COL_TEXT_SUB);
    }
#endif
}

static void render_guide_setup(const ui_band_t *b, const vb_state_t *s) {
#ifdef VOICE_BUTTON_LANG_EN
    draw_guide_header(b, 5, "Computer Setup");
    fill_rrect(b, 14, 82, 212, 166, 12, COL_CARD);

    const char *l1 = "", *l2 = "", *l3 = "", *l4 = "";
    if (s->cfg.os == VB_OS_MAC) {
        if (s->cfg.ime == VB_IME_SYSTEM) {
            l1 = "1. Settings -> Keyboard";
            l2 = "2. Enable Dictation";
            l3 = "3. Key: Press R-Opt Twice";
            l4 = "4. No extra app needed";
        } else if (s->cfg.ime == VB_IME_WETYPE) {
            l1 = "1. Open WeType settings";
            l2 = "2. Voice -> Pick Mac mic";
            l3 = "3. Toggle key: Right Shift";
            l4 = "4. Turn on global hotkey";
        } else {
            l1 = "1. Open Wispr / Typeless";
            l2 = "2. Hotkey: Right Option";
            l3 = s->cfg.mode == VB_MODE_HOLD ? "3. Mode: Hold to Talk" : "3. Mode: Tap to Toggle";
            l4 = "4. Allow Mic permission";
        }
    } else {
        if (s->cfg.ime == VB_IME_SYSTEM) {
            l1 = "1. No extra app needed";
            l2 = "2. Keep Windows online";
            l3 = "3. Click any text input";
            l4 = "4. Device sends Win + H";
        } else if (s->cfg.ime == VB_IME_WETYPE) {
            l1 = "1. Open WeType settings";
            l2 = "2. Voice key: Ctrl + Win";
            l3 = s->cfg.mode == VB_MODE_HOLD ? "3. Mode: Hold to Talk" : "3. Mode: Tap Start/Stop";
            l4 = "4. Select PC microphone";
        } else {
            l1 = "1. Open Wispr / Typeless";
            l2 = "2. Hotkey: Ctrl + Win";
            l3 = s->cfg.mode == VB_MODE_HOLD ? "3. Mode: Hold to Talk" : "3. Mode: Tap to Toggle";
            l4 = "4. Allow PC microphone";
        }
    }

    draw_text_xy(b, &ui_font_14, 24, 94,  l1, COL_TEXT);
    draw_text_xy(b, &ui_font_14, 24, 122, l2, COL_TEXT);
    draw_text_xy(b, &ui_font_14, 24, 150, l3, COL_TEXT);
    draw_text_xy(b, &ui_font_14, 24, 178, l4, COL_TEXT);

    fill_rrect(b, 22, 210, 196, 28, 8, COL_CARD_LIGHT);
    draw_text_xy(b, &ui_font_14, 32, 214, "Sends Key:", COL_TEXT_ACCENT);
    draw_text_right(b, &ui_font_14, 208, 214, ui_shortcut_short(&s->cfg), COL_TEXT_ACCENT);

    fill_rrect(b, 30, 260, 180, 34, 10, COL_CARD_SEL);
    draw_text_center(b, &ui_font_16, 120, 266, "Down: Try Talking", COL_TEXT_WHITE);
#else
    draw_guide_header(b, 5, "电脑端设置");
    fill_rrect(b, 14, 82, 212, 166, 12, COL_CARD);

    const char *l1 = "", *l2 = "", *l3 = "", *l4 = "";
    if (s->cfg.os == VB_OS_MAC) {
        if (s->cfg.ime == VB_IME_SYSTEM) {
            l1 = "1. 系统设置 → 键盘 → 听写";
            l2 = "2. 打开「听写」开关";
            l3 = "3. 快捷键选 连按两下右Option";
            l4 = "4. 无需安装任何第三方软件";
        } else if (s->cfg.ime == VB_IME_WETYPE) {
            l1 = "1. 安装微信输入法并启用";
            l2 = "2. 设置 → 语音输入 → 选麦克风";
            l3 = "3. 「启动语音输入」设 右Shift";
            l4 = "4. 开启「快捷键全局生效」";
        } else {
            l1 = "1. 打开豆包/闪电说/Typeless";
            l2 = "2. 语音快捷键设为「右Option」";
            l3 = s->cfg.mode == VB_MODE_HOLD ? "3. 触发选「按住说话」" : "3. 触发选「点按开关」";
            l4 = "4. 允许麦克风与辅助功能权限";
        }
    } else {
        if (s->cfg.ime == VB_IME_SYSTEM) {
            l1 = "1. 无需安装任何第三方软件";
            l2 = "2. 确保电脑已连接网络";
            l3 = "3. 点击任意输入框出现光标";
            l4 = "4. 本设备会自动发送 Win + H";
        } else if (s->cfg.ime == VB_IME_WETYPE) {
            l1 = "1. 安装 Win 版微信输入法";
            l2 = "2. 语音输入设「左Ctrl+左Win」";
            l3 = s->cfg.mode == VB_MODE_HOLD ? "3. 选「按住说话」模式" : "3. 选「点按开启/结束」";
            l4 = "4. 在语音设置里选好电脑麦克风";
        } else {
            l1 = "1. 打开豆包/闪电说/Typeless";
            l2 = "2. 语音热键设「左Ctrl+左Win」";
            l3 = s->cfg.mode == VB_MODE_HOLD ? "3. 触发选「按住说话」" : "3. 触发选「点按开关」";
            l4 = "4. 授权电脑麦克风即可使用";
        }
    }

    draw_text_xy(b, &ui_font_14, 22, 94,  l1, COL_TEXT);
    draw_text_xy(b, &ui_font_14, 22, 122, l2, COL_TEXT);
    draw_text_xy(b, &ui_font_14, 22, 150, l3, COL_TEXT);
    draw_text_xy(b, &ui_font_14, 22, 178, l4, COL_TEXT);

    fill_rrect(b, 22, 210, 196, 28, 8, COL_CARD_LIGHT);
    draw_text_xy(b, &ui_font_14, 32, 214, "设备发键：", COL_TEXT_ACCENT);
    draw_text_right(b, &ui_font_14, 208, 214, ui_shortcut_short(&s->cfg), COL_TEXT_ACCENT);

    fill_rrect(b, 30, 260, 180, 34, 10, COL_CARD_SEL);
    draw_text_center(b, &ui_font_16, 120, 266, "按下键：去试说", COL_TEXT_WHITE);
#endif
}

static void render_guide_test(const ui_band_t *b, const vb_state_t *s, uint32_t now_ms) {
    vb_feedback_t fb = vb_active_feedback(s, now_ms);
#ifdef VOICE_BUTTON_LANG_EN
    draw_guide_header(b, 6, "Try Speaking");

    uint16_t badge_bg = COL_CARD_LIGHT;
    uint16_t badge_fg = COL_TEXT_ACCENT;
    const char *badge = "● Ready · Click any box";
    if (!s->connected) {
        badge_bg = COL_CARD_WARN;
        badge_fg = COL_TEXT_WARN;
        badge = "○ Not Paired · Go Home";
    } else if (fb == VB_FEEDBACK_SEND_FAIL) {
        badge_bg = COL_CARD_WARN;
        badge_fg = COL_TEXT_WARN;
        badge = "Send failed · Check BT";
    } else if (s->speaking) {
        badge_bg = COL_CARD_TALK;
        badge_fg = COL_TEXT_WHITE;
        badge = (s->cfg.mode == VB_MODE_HOLD) ? "● Speaking · Release Up" : "● Listening · Tap Up";
    } else if (s->trial_count > 0) {
        badge_bg = COL_CARD_OK;
        badge_fg = COL_TEXT_WHITE;
        badge = "✓ Done! Ready for Home";
    }
    fill_rrect(b, 18, 82, 204, 30, 10, badge_bg);
    draw_text_center(b, &ui_font_14, 120, 87, badge, badge_fg);

    fill_rrect(b, 16, 120, 208, 128, 12, COL_CARD);
    if (s->cfg.mode == VB_MODE_HOLD) {
        draw_text_xy(b, &ui_font_16, 26, 130, "Mode: Hold to Talk", COL_TEXT_ACCENT);
        draw_text_xy(b, &ui_font_14, 26, 160, "Hold Up: Speak & release", COL_TEXT);
        draw_text_xy(b, &ui_font_14, 26, 186, "Tap Mid: Switch to Tap", COL_TEXT_SUB);
        draw_text_xy(b, &ui_font_14, 26, 212, "Tap Up: Previous step", COL_TEXT_SUB);
    } else {
        draw_text_xy(b, &ui_font_16, 26, 130, "Mode: Tap to Toggle", COL_TEXT_ACCENT);
        draw_text_xy(b, &ui_font_14, 26, 160, "Tap Up: Start / Stop", COL_TEXT);
        draw_text_xy(b, &ui_font_14, 26, 186, "Tap Mid: Previous step", COL_TEXT_SUB);
        draw_text_xy(b, &ui_font_14, 26, 212, "Change mode in Settings", COL_TEXT_SUB);
    }

    fill_rrect(b, 28, 260, 184, 34, 10, COL_CARD_SEL);
    draw_text_center(b, &ui_font_16, 120, 266, "Down: Go to Home", COL_TEXT_WHITE);
#else
    draw_guide_header(b, 6, "按键试说体验");

    uint16_t badge_bg = COL_CARD_LIGHT;
    uint16_t badge_fg = COL_TEXT_ACCENT;
    const char *badge = "● 已连接 · 点击输入框试说";
    if (!s->connected) {
        badge_bg = COL_CARD_WARN;
        badge_fg = COL_TEXT_WARN;
        badge = "○ 未连蓝牙 · 可直接进主页";
    } else if (fb == VB_FEEDBACK_SEND_FAIL) {
        badge_bg = COL_CARD_WARN;
        badge_fg = COL_TEXT_WARN;
        badge = "发送失败 · 请重连蓝牙";
    } else if (s->speaking) {
        badge_bg = COL_CARD_TALK;
        badge_fg = COL_TEXT_WHITE;
        badge = (s->cfg.mode == VB_MODE_HOLD) ? "● 正在说话 · 松开上键停" : "● 语音已开 · 再按上键停";
    } else if (s->trial_count > 0) {
        badge_bg = COL_CARD_OK;
        badge_fg = COL_TEXT_WHITE;
        badge = "✓ 试说完成！可进入主页";
    }
    fill_rrect(b, 18, 82, 204, 30, 10, badge_bg);
    draw_text_center(b, &ui_font_14, 120, 87, badge, badge_fg);

    fill_rrect(b, 16, 120, 208, 128, 12, COL_CARD);
    if (s->cfg.mode == VB_MODE_HOLD) {
        draw_text_xy(b, &ui_font_16, 26, 130, "当前：长按说话模式", COL_TEXT_ACCENT);
        draw_text_xy(b, &ui_font_14, 26, 160, "长按上键：说话，松开即停", COL_TEXT);
        draw_text_xy(b, &ui_font_14, 26, 186, "短按中键：切为点按模式", COL_TEXT_SUB);
        draw_text_xy(b, &ui_font_14, 26, 212, "短按上键：返回上一步", COL_TEXT_SUB);
    } else {
        draw_text_xy(b, &ui_font_16, 26, 130, "当前：点按开关模式", COL_TEXT_ACCENT);
        draw_text_xy(b, &ui_font_14, 26, 160, "短按上键：开始 / 再按结束", COL_TEXT);
        draw_text_xy(b, &ui_font_14, 26, 186, "短按中键：返回上一步", COL_TEXT_SUB);
        draw_text_xy(b, &ui_font_14, 26, 212, "进主页后可在设置改模式", COL_TEXT_SUB);
    }

    fill_rrect(b, 28, 260, 184, 34, 10, COL_CARD_SEL);
    draw_text_center(b, &ui_font_16, 120, 266, "按下键：进入小花主页", COL_TEXT_WHITE);
#endif
}

static void render_app_switch(const ui_band_t *b, const vb_state_t *s) {
#ifdef VOICE_BUTTON_LANG_EN
    fill_rrect(b, 24, 14, 192, 28, 14, COL_CARD_TALK);
    draw_text_center(b, &ui_font_14, 120, 18, "● Switching Apps", COL_TEXT_WHITE);

    draw_text_center(b, &ui_font_22, 120, 54, "Pick an App", COL_TEXT);
    draw_text_center(b, &ui_font_14, 120, 86,
                     s->cfg.os == VB_OS_MAC ? "Check screen (Cmd+Tab)" : "Check screen (Alt+Tab)",
                     COL_TEXT_SUB);

    fill_rrect(b, 16, 114, 208, 128, 12, COL_CARD);
    draw_text_xy(b, &ui_font_14, 26, 126, "Tap Up:   ← Previous", COL_TEXT);
    draw_text_xy(b, &ui_font_14, 26, 154, "Tap Mid:  → Next", COL_TEXT);
    draw_text_xy(b, &ui_font_14, 26, 182, "Tap Down: Confirm Switch", COL_TEXT_ACCENT);
    draw_text_xy(b, &ui_font_14, 26, 210, "Hold Down: Cancel (12s)", COL_TEXT_SUB);

    fill_rrect(b, 28, 258, 184, 34, 10, COL_CARD_SEL);
    draw_text_center(b, &ui_font_16, 120, 264, "Down: Switch Here", COL_TEXT_WHITE);
#else
    fill_rrect(b, 24, 14, 192, 28, 14, COL_CARD_TALK);
    draw_text_center(b, &ui_font_14, 120, 18, "● 正在切换电脑应用", COL_TEXT_WHITE);

    draw_text_center(b, &ui_font_22, 120, 54, "选择目标应用", COL_TEXT);
    draw_text_center(b, &ui_font_14, 120, 86,
                     s->cfg.os == VB_OS_MAC ? "请看电脑屏幕 (Cmd+Tab)" : "请看电脑屏幕 (Alt+Tab)",
                     COL_TEXT_SUB);

    fill_rrect(b, 16, 114, 208, 128, 12, COL_CARD);
    draw_text_xy(b, &ui_font_14, 28, 126, "短按上键：← 上一个应用", COL_TEXT);
    draw_text_xy(b, &ui_font_14, 28, 154, "短按中键：→ 下一个应用", COL_TEXT);
    draw_text_xy(b, &ui_font_14, 28, 182, "短按下键：确认切换到它", COL_TEXT_ACCENT);
    draw_text_xy(b, &ui_font_14, 28, 210, "长按下键：取消 (12秒自动退)", COL_TEXT_SUB);

    fill_rrect(b, 28, 258, 184, 34, 10, COL_CARD_SEL);
    draw_text_center(b, &ui_font_16, 120, 264, "按下键：确认切换", COL_TEXT_WHITE);
#endif
}

void ui_render_band(const vb_state_t *s, uint32_t now_ms,
                    const uint8_t *flower_bin, int y0, int h, uint16_t *buf_be) {
    ui_band_t band = {.y0 = y0, .h = h, .buf = buf_be};
    fill_rect(&band, 0, y0, UI_W, h, COL_BG);

    switch (s->page) {
    case VB_PAGE_HOME:        render_home(&band, s, now_ms, flower_bin); break;
    case VB_PAGE_SETTINGS:    render_settings(&band, s, now_ms); break;
    case VB_PAGE_APP_SWITCH:  render_app_switch(&band, s); break;
    case VB_PAGE_GUIDE_OS:    render_guide_os(&band, s); break;
    case VB_PAGE_GUIDE_IME:   render_guide_ime(&band, s); break;
    case VB_PAGE_GUIDE_MODE:  render_guide_mode(&band, s); break;
    case VB_PAGE_GUIDE_PAIR:  render_guide_pair(&band, s); break;
    case VB_PAGE_GUIDE_SETUP: render_guide_setup(&band, s); break;
    case VB_PAGE_GUIDE_TEST:  render_guide_test(&band, s, now_ms); break;
    }
}

void ui_render_flower_band(const vb_state_t *s, uint32_t now_ms,
                           const uint8_t *flower_bin, int row0, int rows, uint16_t *buf_be) {
    if (!flower_bin) return;
    vb_feedback_t fb = vb_active_feedback(s, now_ms);
    bool response = s->speaking || fb == VB_FEEDBACK_SENT_START ||
                    fb == VB_FEEDBACK_SENT_STOP || fb == VB_FEEDBACK_MSG_SENT;
    bool offline = !s->connected;
    flower_pose_t pose = flower_pose(now_ms, response, offline);
    const uint8_t *sprite = flower_bin + pose.frame * 120u * 136u * 2u;
    int top = 2 + pose.dy;

    for (int i = 0; i < rows; i++) {
        int row = row0 + i;
        uint16_t *dst = buf_be + i * UI_FLOWER_W;
        if (row >= top && row < top + 136) {
            memcpy(dst, sprite + (row - top) * 240, 240);
        } else {
            for (int x = 0; x < UI_FLOWER_W; x++) dst[x] = COL_BG;
        }
    }
}
