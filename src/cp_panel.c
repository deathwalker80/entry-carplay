/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 DeathWalkeR
 *
 * The part of the EntryEvo's screen CarPlay gets and its size in mm (cp_panel.h).
 *
 * As read in the unit's CARPLAY (software 202402191339, the function that logs "[Coding] getCidAspectRatioForCalc:"
 * and "cid_diagonal"):
 *   - the diagonal: CID_DISPLAY_SIZE 1 -> 6.45 inch, 4 -> 10.25, any other -> 8.8;
 *   - the pixels: CID_DISPLAY_RES 1 -> 800x480, 2 -> 1280x480, 3 -> 1440x540, any other -> 1280x480;
 *   - the pixels' width to height: CID_DISP_AR 15 -> 1.00, 22 -> 1.07, any other -> 1.00;
 *   - the panel: diagonal D = inch * 2.54 * 10 mm, r = ar * W / H, height = sqrt(D^2 / (1 + r^2)),
 *     width = sqrt(D^2 - height^2);
 *   - CarPlay's picture, by CID_DISPLAY_SIZE (its table at 0x3ea960 + 0xc0, CARPLAY_FULLSCREEN set):
 *     6.5: 800x480, MINI 711x480; 8.8 (and any other): 1280x480, MINI 1180x480; 10.25: 1440x540, MINI 750x480;
 *     MINI: BAUREIHE F54, F55, F56, F57, F60 (0x54..0x57, 0x5a);
 *   - its mm: panel width * picture width / W, panel height * picture height / H, cut to whole mm.
 * Without CARPLAY_FULLSCREEN the factory's picture is narrower (8.8: 800, MINI 750; 10.25: 900): not done here, our
 * picture always as wide as the factory's full screen one. Where it stands on the screen is not in CARPLAY (iDrive
 * puts it): the MINI's in the middle of the round bezel.
 */
#include "cp_panel.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

int cid_coding_parse(const char* s, struct cid_coding* c)
{
    struct cid_coding v;
    int n = -1;
    if (!s || sscanf(s, "size=%d res=%d ar=%d mini=%d full=%d%n", &v.size, &v.res, &v.ar, &v.mini, &v.full, &n) != 5 ||
        n < 0 || s[n] != '\0')
        return -1;
    if (v.size < 0 || v.size > 4 || v.res < 0 || v.res > 5 || (v.ar != 0 && v.ar != 15 && v.ar != 22) ||
        (v.mini != 0 && v.mini != 1) || (v.full != 0 && v.full != 1))
        return -1;
    *c = v;
    return 0;
}

/* the factory's arithmetic, in its order (doubles, then cut to unsigned) */
static void factory_mm(double inch, double ar, unsigned W, unsigned H, unsigned vw, unsigned vh, int* mw, int* mh)
{
    double d = inch * 2.54 * 10.0, r = ar * ((double)W / (double)H), h, w;
    d = d * d;
    h = sqrt(d / (1.0 + r * r));
    w = sqrt(d - h * h);
    *mw = (int)(unsigned)(w * (double)vw / (double)W);
    *mh = (int)(unsigned)(h * (double)vh / (double)H);
}

void panel_plan_make(const struct cid_coding* c, int mini, unsigned sw, unsigned sh, int mm_w, int mm_h,
                     struct panel_plan* p)
{
    memset(p, 0, sizeof(*p));
    p->width = sw;
    p->height = sh;
    if (!c)
        p->note = "the coding not read";
    else if (!c->size || !c->res)
        p->note = c->size ? "CID_DISPLAY_RES not read" : "CID_DISPLAY_SIZE not read";
    else {
        static const struct { unsigned w, h; } res[] = {{1280, 480}, {800, 480}, {1280, 480}, {1440, 540}};
        const unsigned ri = c->res >= 1 && c->res <= 3 ? (unsigned)c->res : 0;
        const unsigned W = res[ri].w, H = res[ri].h;
        /* the picture, by the size: BMW, then MINI */
        unsigned bw = 1280, bh = 480, mw = 1180, mh = 480;
        double inch = 8.8;
        if (c->size == 1) {
            inch = 6.45;
            bw = 800, bh = 480, mw = 711, mh = 480;
        } else if (c->size == 4) {
            inch = 10.25;
            bw = 1440, bh = 540, mw = 750, mh = 480;
        }
        if (W != sw || H != sh)
            p->note = "CID_DISPLAY_RES is not the screen's size";
        else if (bw != sw || bh != sh)
            p->note = "CID_DISPLAY_SIZE and CID_DISPLAY_RES do not match";
        else {
            unsigned vw = bw, vh = bh;
            if (c->mini && mh == sh && mw < sw)
                vw = mw, vh = mh;
            else if (c->mini)
                p->note = "MINI: the factory's picture for this size is not as high as the screen, the whole "
                          "screen kept";
            factory_mm(inch, c->ar == 22 ? 1.07 : 1.0, W, H, vw, vh, &p->width_mm, &p->height_mm);
            p->width = vw;
            p->height = vh;
            p->left = (sw - vw) / 2;
            p->factory = 1;
            return;
        }
    }
    /* without the coding: the panels' table as before (142x85, 209x78, 244x91 mm; 0.163 mm a pixel for another
     * screen), or --mm; a MINI's picture as wide as the factory's for its screen */
    {
        static const struct { unsigned w, h; int mw, mh; unsigned mini_w; } panel[] = {
            {800, 480, 142, 85, 711}, {1280, 480, 209, 78, 1180}, {1440, 540, 244, 91, 0}};
        unsigned k, vw = sw;
        int pw = (int)(sw * 163 / 1000), ph = (int)(sh * 163 / 1000);
        for (k = 0; k < sizeof(panel) / sizeof(panel[0]); ++k)
            if (panel[k].w == sw && panel[k].h == sh) {
                pw = panel[k].mw;
                ph = panel[k].mh;
                if (mini && panel[k].mini_w)
                    vw = panel[k].mini_w;
            }
        if (mm_w > 0 && mm_h > 0)
            pw = mm_w, ph = mm_h;
        p->width = vw;
        p->left = (sw - vw) / 2;
        p->width_mm = (int)((long)pw * (long)vw / (long)sw);
        p->height_mm = ph;
    }
}
