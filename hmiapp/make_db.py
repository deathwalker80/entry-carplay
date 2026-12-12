#!/usr/bin/env python3
# Copyright (c) 2026 DeathWalkeR
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The CarPlay plugin's text and image databases, in the format of Jiraiya43's hmiapp/make_db.py (EntryNav2 Android
Auto): EntryCarPlayDW_ALL_Texts.zip holds <lang>.txt ("id=text" lines, UTF-8), EntryCarPlayDW_ALL_Images.zip holds
<imageId>.png; members deflated, fixed date: the same input gives the same bytes.

Usage: make_db.py <res dir> <output dir>
"""
import struct
import sys
import zipfile
import zlib
from pathlib import Path

FIXED_DATE = (2026, 12, 10, 0, 0, 0)
LANGS = {  # code and name (line 100000, as in Jiraiya43's databases)
    "de": "Deutsch", "en-UK": "English (UK)", "en-US": "English (US)", "es-ES": "Español", "es-US": "Español (US)",
    "fr-FR": "Français", "fr-CA": "Français (CA)", "it": "Italiano", "pt": "Português", "ru": "Russian", "pl": "Polski",
}
TEXTS = {
    1: "Apple CarPlay",
    2: "Apple CarPlay: connected",
    10: "Show CarPlay",
    11: "Plug the iPhone in with its cable",
    15: "Start CarPlay with the iPhone",
    17: "MINI icon in CarPlay",
    20: "iPhone not connected",
    21: "CarPlay starting...",
    22: "CarPlay connected",
    23: "CarPlay does not start with the iPhone",
    30: " ",
}
LANG_TEXTS = {
    "it": {
        2: "Apple CarPlay: collegato",
        10: "Mostra CarPlay",
        11: "Collega l'iPhone col suo cavo",
        15: "Avvia CarPlay con l'iPhone",
        17: "Icona MINI in CarPlay",
        20: "iPhone non collegato",
        21: "CarPlay in avvio...",
        22: "CarPlay collegato",
        23: "CarPlay non parte con l'iPhone",
    },
}


def add(archive, name, data):
    info = zipfile.ZipInfo(name, FIXED_DATE)
    info.compress_type = zipfile.ZIP_DEFLATED
    archive.writestr(info, data)


def clear_png(w, h):
    """A transparent picture (the blank page under CarPlay's picture)."""
    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    raw = b"".join(bytes(1 + 4 * w) for _ in range(h))
    return (bytes([0x89]) + b"PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def main():
    res, out = Path(sys.argv[1]), Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(out / "EntryCarPlayDW_ALL_Texts.zip", "w") as z:
        for lang, name in LANGS.items():
            texts = dict(TEXTS)
            texts.update(LANG_TEXTS.get(lang, {}))
            body = "100000=%s\n" % name + "".join("%d=%s\n" % (k, texts[k]) for k in sorted(texts))
            add(z, lang + ".txt", body.encode("utf-8"))
    with zipfile.ZipFile(out / "EntryCarPlayDW_ALL_Images.zip", "w") as z:
        add(z, "59001.png", (res / "carplay_row_icon_63x54.png").read_bytes())
        add(z, "59002.png", (res / "carplay_content_preview_549x484.png").read_bytes())
        add(z, "59003.png", clear_png(549, 484))
    print("wrote EntryCarPlayDW_ALL_Texts.zip, EntryCarPlayDW_ALL_Images.zip in", out)


if __name__ == "__main__":
    main()
