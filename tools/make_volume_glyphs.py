#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 DeathWalkeR
# The three words of the volume bar as 8-bit coverage bitmaps (DejaVu Sans, free licence): src/cp_volume_glyphs.h.
# One size per screen height the EntryNav2 has: scale 0.8 (800x480), 1.0 (1280x480), 1.125 (1440x540).
from PIL import Image, ImageDraw, ImageFont

FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"
WORDS = ["Entertainment", "Navigation", "Phone call"]
SIZES = [18, 22, 25]

out = ["/* Made by tools/make_volume_glyphs.py from DejaVu Sans (Bitstream Vera licence). Do not edit. */",
       "struct vol_word { int px, w, h; const unsigned char* a; };"]
rows = []
for px in SIZES:
    font = ImageFont.truetype(FONT, px)
    asc, desc = font.getmetrics()
    for k, word in enumerate(WORDS):
        w, h = int(font.getlength(word) + 0.999) + 2, asc + desc
        im = Image.new("L", (w, h), 0)
        ImageDraw.Draw(im).text((1, 0), word, font=font, fill=255)
        data = list(im.getdata())
        name = "vw_%d_%d" % (px, k)
        out.append("static const unsigned char %s[%d] = {" % (name, len(data)))
        out += ["    " + ",".join(map(str, data[i:i + 24])) + "," for i in range(0, len(data), 24)]
        out.append("};")
        rows.append("    {%d, %d, %d, %s}," % (px, w, h, name))
out.append("static const struct vol_word VOL_WORDS[%d] = {" % len(rows))
out += rows + ["};", ""]
open("src/cp_volume_glyphs.h", "w").write("\n".join(out))
