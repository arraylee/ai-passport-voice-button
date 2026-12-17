#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "app_state.h"

#define UI_W 240
#define UI_H 320

#define UI_FLOWER_X 60
#define UI_FLOWER_Y 46
#define UI_FLOWER_W 120
#define UI_FLOWER_H 140

typedef struct {
    int  y0;
    int  h;
    uint16_t *buf; // UI_W * h big-endian RGB565 pixels
} ui_band_t;

// Render a horizontal band [y0, y0 + h) of the full 240x320 screen.
void ui_render_band(const vb_state_t *s, uint32_t now_ms,
                    const uint8_t *flower_bin, int y0, int h, uint16_t *buf_be);

// Render only the 120x144 flower animation band [row0, row0 + rows) relative to UI_FLOWER_Y.
void ui_render_flower_band(const vb_state_t *s, uint32_t now_ms,
                           const uint8_t *flower_bin, int row0, int rows, uint16_t *buf_be);

// Helper returning whether the current page shows the animated flower.
bool ui_page_has_flower(const vb_state_t *s);

// Helper returning a concise human-readable shortcut label for the current config.
const char *ui_shortcut_short(const vb_config_t *cfg);

#ifdef UI_HOST_STRICT_GLYPHS
extern int ui_missing_glyph_count;
#endif
