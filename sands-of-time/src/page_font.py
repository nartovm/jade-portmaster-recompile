#!/usr/bin/env python3
"""page_font.py FONT.ttf SIZE > page_font.h: the letters of the settings page (page.h).

ASCII 32..126 of DejaVu Sans Condensed as four bits of coverage a pixel, rows
of a glyph after one another. Needs Pillow; run by hand when the size changes."""
import sys
from PIL import Image, ImageDraw, ImageFont

font = ImageFont.truetype(sys.argv[1], int(sys.argv[2]))
ascent, descent = font.getmetrics()
height = ascent + descent
glyphs, nibbles = [], []
for code in range(32, 127):
    width = round(font.getlength(chr(code)))
    image = Image.new('L', (width, height), 0)
    ImageDraw.Draw(image).text((0, 0), chr(code), font=font, fill=255)
    glyphs.append((width, len(nibbles)))
    nibbles += [(p * 15 + 127) // 255 for p in image.tobytes()]
nibbles += [0] * (len(nibbles) & 1)
data = [nibbles[i] | nibbles[i + 1] << 4 for i in range(0, len(nibbles), 2)]
print(f'''/* The letters of the settings page (page.h): DejaVu Sans Condensed, {sys.argv[2]} pixels,
 * ASCII 32..126, four bits of coverage a pixel (page_font.py). */
enum {{ PAGE_FONT_H = {height} }};
static const struct {{ uint8_t w; uint16_t at; }} page_font[95] = {{''')
row = ''
for w, at in glyphs:
    item = f'{{{w}, {at}}}, '
    if len(row) + len(item) > 112:
        print('    ' + row.rstrip()); row = ''
    row += item
print('    ' + row.rstrip() + '\n};\nstatic const uint8_t page_font_bits[] = {')
row = ''
for value in data:
    item = f'{value}, '
    if len(row) + len(item) > 112:
        print('    ' + row.rstrip()); row = ''
    row += item
print('    ' + row.rstrip() + '\n};')
