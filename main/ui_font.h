#pragma once
#include <stdint.h>

typedef struct {
    uint32_t cp;
    int8_t   x_off;
    int8_t   y_off;
    uint8_t  w;
    uint8_t  h;
    uint8_t  advance;
    uint32_t data_offset;
} ui_glyph_t;

typedef struct {
    uint8_t           line_height;
    uint8_t           ascender;
    uint16_t          glyph_count;
    const ui_glyph_t *glyphs;
    const uint8_t    *bitmap;
} ui_font_t;

extern const ui_font_t ui_font_14;
extern const ui_font_t ui_font_16;
extern const ui_font_t ui_font_22;

const ui_glyph_t *ui_font_find(const ui_font_t *font, uint32_t cp);
