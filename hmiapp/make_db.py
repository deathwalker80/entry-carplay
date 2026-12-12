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
    10: "Open Apple CarPlay",
    11: "Plug the iPhone in with its cable",
    12: "Stop Apple CarPlay",
    15: "Start automatically",
    16: "USB cable instead of wireless",
    18: "Keep logs",
    19: "Copy logs to USB stick",
    20: "iPhone not connected",
    21: "CarPlay starting...",
    22: "CarPlay connected",
    23: "CarPlay does not start by itself",
    24: "CarPlay stopped: plug the iPhone in again or choose Open",
    25: "Logs copied to the USB stick",
    26: "No USB stick found",
    27: "The logs could not be copied",
    28: "Copying the logs...",
    30: " ",
}
# No accented letters: Jiraiya43's databases (EntryAad) write the French ones without them too.
LANG_TEXTS = {
    "it": {
        2: "Apple CarPlay: collegato",
        10: "Apri Apple CarPlay",
        11: "Collega l'iPhone col suo cavo",
        12: "Ferma Apple CarPlay",
        15: "Avvio automatico",
        16: "Cavo USB invece del wireless",
        18: "Conserva i registri",
        19: "Copia i registri su chiavetta USB",
        20: "iPhone non collegato",
        21: "CarPlay in avvio...",
        22: "CarPlay collegato",
        23: "CarPlay non parte da solo",
        24: "CarPlay fermato: ricollega l'iPhone o scegli Apri",
        25: "Registri copiati sulla chiavetta",
        26: "Nessuna chiavetta USB trovata",
        27: "Copia dei registri non riuscita",
        28: "Copia dei registri in corso...",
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
