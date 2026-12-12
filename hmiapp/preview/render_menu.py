"""Indicative preview of the "Apple CarPlay" plugin menu (iDrive draws the real one)."""
import sys
from PIL import Image, ImageDraw, ImageFont, ImageFilter

W, H = 1280, 480
F = "/usr/share/fonts/truetype/dejavu/DejaVuSansCondensed.ttf"
FB = "/usr/share/fonts/truetype/dejavu/DejaVuSansCondensed-Bold.ttf"
ICON = "../res/carplay_row_icon_63x54.png"


def font(size, bold=False):
    return ImageFont.truetype(FB if bold else F, size)


def render(path, rows, focus, status, clock="10:33"):
    img = Image.new("RGB", (W, H + 44), (245, 245, 245))
    d = ImageDraw.Draw(img)
    for y in range(H):  # iDrive's dark background
        c = int(18 + 14 * (y / H))
        d.line([(0, y), (W, y)], fill=(c, c + 2, c + 6))
    d.text((150, 22), "Apple CarPlay", font=font(24), fill=(150, 156, 165))
    d.line([(150, 58), (930, 58)], fill=(70, 74, 82), width=1)
    d.polygon([(940, 18), (1010, 18), (1025, 58), (930, 58)], outline=(90, 94, 102))
    d.text((955, 26), clock, font=font(22), fill=(200, 204, 210))
    # the back arrow on the left
    d.line([(118, 210), (104, 232), (118, 254)], fill=(200, 30, 30), width=5)
    y = 66
    icon = Image.open(ICON).convert("RGBA").resize((40, 34))
    for i, (kind, text, value) in enumerate(rows):
        if kind == "sep":
            d.line([(150, y + 5), (930, y + 5)], fill=(60, 64, 72), width=1)
            y += 10
            continue
        rh = 42
        if i == focus:
            bar = Image.new("RGB", (790, rh - 4), (150, 10, 18))
            bd = ImageDraw.Draw(bar)
            for x in range(790):
                k = x / 790
                bd.line([(x, 0), (x, rh - 4)], fill=(int(185 - 60 * k), int(18 - 8 * k), int(26 - 10 * k)))
            img.paste(bar, (146, y + 1))
            d.rectangle([146, y + 1, 935, y + rh - 3], outline=(230, 60, 60), width=2)
        x = 160
        if kind == "button" and value == "icon":
            img.paste(icon, (x, y + 4), icon)
            x += 52
        if kind == "check":
            d.rectangle([x, y + 12, x + 18, y + 30], outline=(200, 204, 210), width=2)
            if value:
                d.line([(x + 3, y + 21), (x + 8, y + 26), (x + 16, y + 15)], fill=(235, 238, 242), width=3)
            x += 30
        color = (240, 242, 245) if kind != "label" else (150, 156, 165)
        d.text((x, y + 6), text, font=font(25 if kind != "label" else 21), fill=color)
        y += rh
    if status:
        d.text((16, H + 10), status, font=font(20), fill=(40, 40, 40))
    img.save(path)


IT = dict(open="Apri Apple CarPlay", stop="Ferma Apple CarPlay", auto="Avvio automatico",
          usb="Cavo USB invece del wireless", keep="Conserva i registri", copy="Copia i registri su chiavetta USB",
          mini="Icona MINI in CarPlay", state="CarPlay collegato")
EN = dict(open="Open Apple CarPlay", stop="Stop Apple CarPlay", auto="Start automatically",
          usb="USB cable instead of wireless", keep="Keep logs", copy="Copy logs to USB stick",
          mini="MINI icon in CarPlay", state="CarPlay connected")


def rows(t, wireless):
    r = [("button", t["open"], "icon"), ("button", t["stop"], None), ("sep", "", None),
         ("check", t["auto"], True)]
    if wireless:
        r.append(("check", t["usb"], True))
    r += [("check", t["keep"], True), ("button", t["copy"], None),
          ("sep", "", None), ("label", t["state"], None)]
    return r


out = sys.argv[1]
render(out + "/1-entryevo-senza-wifi-IT.png", rows(IT, False), 1,
       "EntryEvo senza Wi-Fi: la riga del cavo USB non c'è")
render(out + "/2-entryevo-con-wifi-IT.png", rows(IT, True), 1,
       "EntryEvo con Wi-Fi (versione wireless): compare la riga del cavo USB")
render(out + "/3-entryevo-con-wifi-EN.png", rows(EN, True), 1,
       "Same menu in English (iDrive set to English)")
