#!/usr/bin/env python3
"""Generate 4-bit antialiased bitmap font tables from SourceHanSansSC-Medium.otf
covering every codepoint referenced in main/ui_render.c plus full printable ASCII.
Supports --lang zh (default -> main/ui_font_data.c) and --lang en (-> main/ui_font_data_en.c)."""
import argparse
from pathlib import Path
import json
import re
from PIL import Image, ImageDraw, ImageFont
from fontTools.ttLib import TTFont

root = Path(__file__).resolve().parents[1]
default_font = root / "assets" / "fonts" / "SourceHanSansSC-Medium.otf"

ap = argparse.ArgumentParser()
ap.add_argument("font", nargs="?", default=str(default_font))
ap.add_argument("--lang", choices=["zh", "en"], default="zh")
args = ap.parse_args()

font_path = Path(args.font)
assert font_path.exists(), f"Font not found: {font_path}"

src = (root / "main" / "ui_render.c").read_text(encoding="utf-8")
strings = re.findall(r'"((?:[^"\\]|\\.)*)"', src)
chars = set(chr(c) for c in range(0x20, 0x7F))
if args.lang == "en":
    # ASCII + UI symbols used in English build (strictly no CJK bloat)
    for sym in "✓○●→←·…":
        chars.add(sym)
else:
    for s in strings:
        for ch in s:
            if ord(ch) >= 0x20:
                chars.add(ch)

tt = TTFont(str(font_path))
cmap = tt.getBestCmap()
missing = sorted(ch for ch in chars if ord(ch) not in cmap)
assert not missing, f"Missing glyphs in {font_path.name}: {[f'{c} (U+{ord(c):04X})' for c in missing]}"

codepoints = sorted(ord(c) for c in chars)
sizes = [14, 16, 22]

out_c = [
    '#include "ui_font.h"',
    '#include <stddef.h>',
    '',
    'const ui_glyph_t *ui_font_find(const ui_font_t *font, uint32_t cp) {',
    '    int lo = 0, hi = (int)font->glyph_count - 1;',
    '    while (lo <= hi) {',
    '        int mid = (lo + hi) >> 1;',
    '        uint32_t v = font->glyphs[mid].cp;',
    '        if (v == cp) return &font->glyphs[mid];',
    '        if (v < cp) lo = mid + 1; else hi = mid - 1;',
    '    }',
    '    return NULL;',
    '}',
    '',
]

total_bitmap_bytes = 0
stats = {}

for px in sizes:
    font = ImageFont.truetype(str(font_path), px)
    ascent, descent = font.getmetrics()
    line_height = px + 4
    glyphs = []
    bitmap = bytearray()
    canvas_w = px * 3
    canvas_h = px * 3
    origin_x = px
    origin_y = px

    for cp in codepoints:
        ch = chr(cp)
        img = Image.new("L", (canvas_w, canvas_h), 0)
        draw = ImageDraw.Draw(img)
        draw.text((origin_x, origin_y + ascent), ch, fill=255, font=font, anchor="ls")
        bbox = img.getbbox()
        adv = max(1, int(round(font.getlength(ch))))
        if bbox is None:
            glyphs.append((cp, 0, 0, 0, 0, adv, len(bitmap)))
            continue
        x0, y0, x1, y1 = bbox
        gw = x1 - x0
        gh = y1 - y0
        x_off = x0 - origin_x
        y_off = y0 - origin_y
        assert -128 <= x_off <= 127 and -128 <= y_off <= 127
        assert gw <= 255 and gh <= 255 and adv <= 255

        offset = len(bitmap)
        crop = img.crop(bbox)
        px_data = crop.tobytes()
        for ry in range(gh):
            row_start = ry * gw
            for rx in range(0, gw, 2):
                p0 = (px_data[row_start + rx] + 8) // 17
                if p0 > 15:
                    p0 = 15
                if rx + 1 < gw:
                    p1 = (px_data[row_start + rx + 1] + 8) // 17
                    if p1 > 15:
                        p1 = 15
                else:
                    p1 = 0
                bitmap.append((p0 << 4) | p1)
        glyphs.append((cp, x_off, y_off, gw, gh, adv, offset))

    total_bitmap_bytes += len(bitmap)
    stats[str(px)] = {
        "glyph_count": len(glyphs),
        "bitmap_bytes": len(bitmap),
        "table_bytes": len(glyphs) * 16,
    }

    out_c.append(f"static const uint8_t ui_font_{px}_bitmap[{len(bitmap)}] = {{")
    for i in range(0, len(bitmap), 16):
        chunk = ", ".join(f"0x{b:02X}" for b in bitmap[i:i+16])
        out_c.append(f"    {chunk},")
    out_c.append("};")
    out_c.append(f"static const ui_glyph_t ui_font_{px}_glyphs[{len(glyphs)}] = {{")
    for cp, x_off, y_off, gw, gh, adv, offset in glyphs:
        out_c.append(f"    {{0x{cp:04X}u, {x_off}, {y_off}, {gw}, {gh}, {adv}, {offset}u}},")
    out_c.append("};")
    out_c.append(f"const ui_font_t ui_font_{px} = {{{line_height}, {ascent}, {len(glyphs)}u, ui_font_{px}_glyphs, ui_font_{px}_bitmap}};")
    out_c.append("")

target_c = root / "main" / ("ui_font_data_en.c" if args.lang == "en" else "ui_font_data.c")
target_c.write_text("\n".join(out_c), encoding="utf-8")
report = {
    "lang": args.lang,
    "font": font_path.name,
    "unique_codepoints": len(codepoints),
    "missing": missing,
    "total_bitmap_bytes": total_bitmap_bytes,
    "sizes": stats,
}
report_name = "font-coverage-en.json" if args.lang == "en" else "font-coverage.json"
(root / "evidence" / report_name).write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
print(json.dumps(report, ensure_ascii=False, indent=2))
