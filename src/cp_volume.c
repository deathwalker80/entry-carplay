/* entry_carplay: the volume bar over CarPlay's picture, which covers iDrive's own (issue #4). This file: when it shows,
 * what it says and how it is drawn. Pure: no clock, no car, no screen (tests/volume).
 * SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 DeathWalkeR
 *
 * The level is the car's: AudioMaster (FBlock 0x20, instance 0) VisibleVolumeIndicator 0xC08, a copy of what it tells
 * iDrive, Status [PosX 0 or 1][PosY 0][level][min][max]. It does not say whose volume it is: the word comes from what
 * CarPlay is doing, as NBT-AAD and Jiraiya43's Android Auto decide it (facts from their notes, no code of theirs).
 * With the reversing camera, park assist or an incoming call popup CarPlay is off the screen and iDrive shows its own. */
#include <string.h>
#include "cp.h"
#include "cp_volume_glyphs.h"

#define ANSWER_MS 1000   /* a level this soon after our read is the answer to it, not a change */

void volume_reset(struct volume_state* v, long long now)
{
    memset(v, 0, sizeof(*v));
    v->asked = now;
}

/* a Status of 20.00.C08; 1: the bar shows, pct 0-100 */
int volume_feed(struct volume_state* v, const unsigned char* p, unsigned n, long long now, int* pct)
{
    int level, min, max, change;
    if (!p || n < 5 || p[0] > 1 || p[1])
        return 0;
    level = p[2];
    min = p[3];
    max = p[4];
    if (!max || level > max || min > max)
        return 0;
    change = !v->known || level != v->level || min != v->min || max != v->max;
    v->known = 1;
    v->level = level;
    v->min = min;
    v->max = max;
    if (!change || now - v->asked < ANSWER_MS)
        return 0;
    v->muted = 0;   /* a step ends the mute, as iDrive's */
    *pct = level * 100 / max;
    return 1;
}

/* the audio knob pressed: mute on or off; 1: the bar shows (the level known) */
int volume_mute(struct volume_state* v, int* pct)
{
    v->muted = !v->muted;
    if (!v->known)
        return 0;
    *pct = v->muted ? 0 : v->level * 100 / v->max;
    return 1;
}

/* ---- the drawing: 400x96 at 1280x480 (NBT-AAD's box), premultiplied ARGB8888 ---- */

void volume_layout(int screen_w, int screen_h, struct volume_box* b)
{
    double s = screen_h / 480.0;
    if (s > screen_w * 0.40 / 400)
        s = screen_w * 0.40 / 400;
    if (s < 0.8)
        s = 0.8;
    if (s > 1.6)
        s = 1.6;
    b->s = s;
    b->w = (int)(400 * s + 0.5);
    b->h = (int)(96 * s + 0.5);
    b->x = (screen_w - b->w) / 2;
    b->y = screen_h - b->h - (int)(26 * s + 0.5);
}

static double clamp01(double v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

static double absd(double v) { return v < 0 ? -v : v; }

static double root(double v)
{
    double r = v > 1 ? v : 1;
    int i;
    if (v <= 0)
        return 0;
    for (i = 0; i < 20; ++i)
        r = 0.5 * (r + v / r);
    return r;
}

/* distance to a rounded box (centre, half sizes, radius): below 0 inside */
static double box(double x, double y, double cx, double cy, double hx, double hy, double r)
{
    const double qx = absd(x - cx) - (hx - r), qy = absd(y - cy) - (hy - r);
    const double ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0, in = qx > qy ? qx : qy;
    return root(ox * ox + oy * oy) + (in < 0 ? in : 0) - r;
}

static double segment(double x, double y, double ax, double ay, double bx, double by)
{
    const double dx = bx - ax, dy = by - ay;
    const double t = clamp01(((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy));
    const double ex = x - ax - t * dx, ey = y - ay - t * dy;
    return root(ex * ex + ey * ey);
}

static void over(uint32_t* d, int r, int g, int b, double a)
{
    const int sa = (int)(clamp01(a) * 255 + 0.5);
    const uint32_t o = *d;
    int na, nr, ng, nb;
    if (!sa)
        return;
    na = sa + (int)(o >> 24) * (255 - sa) / 255;
    nr = r * sa / 255 + (int)((o >> 16) & 255) * (255 - sa) / 255;
    ng = g * sa / 255 + (int)((o >> 8) & 255) * (255 - sa) / 255;
    nb = b * sa / 255 + (int)(o & 255) * (255 - sa) / 255;
    *d = (uint32_t)na << 24 | (uint32_t)nr << 16 | (uint32_t)ng << 8 | (uint32_t)nb;
}

/* the icons in a 32x32 field: how far the point is from the shape (below 0 inside) */
static double icon(int word, int muted, double x, double y)
{
    double d, e;
    if (word == VOL_NAVIGATION) {   /* an arrowhead pointing up */
        const double a = segment(x, y, 16, 3, 27, 28), b = segment(x, y, 27, 28, 16, 22);
        const double c = segment(x, y, 16, 22, 5, 28), f = segment(x, y, 5, 28, 16, 3);
        const int left = x <= 16;
        const double edge = left ? (x - 5) * (-25) - (y - 28) * 11 : (x - 16) * 25 - (y - 3) * 11;
        const double notch = left ? (y - 28) * 11 - (x - 5) * (-6) : (y - 22) * 11 - (x - 16) * 6;
        d = a < b ? a : b;
        d = c < d ? c : d;
        d = f < d ? f : d;
        return edge <= 0 && notch <= 0 ? -d : d;
    }
    if (word == VOL_PHONE) {   /* a handset */
        d = segment(x, y, 7, 8, 11, 17) - 2.2;
        e = segment(x, y, 11, 17, 15, 21) - 2.2;
        d = e < d ? e : d;
        e = segment(x, y, 15, 21, 24, 25) - 2.2;
        d = e < d ? e : d;
        e = segment(x, y, 7, 7, 11, 6) - 3.2;
        d = e < d ? e : d;
        e = segment(x, y, 25, 21, 26, 25) - 3.2;
        return e < d ? e : d;
    }
    d = box(x, y, 6.5, 16, 3.5, 5, 0.5);   /* the speaker: body and cone */
    {
        const double cone = absd(y - 16) - (5 + (x - 10) * 0.9);
        const double side = x < 10 ? 10 - x : x - 18;
        e = cone > side ? cone : side;
        d = e < d ? e : d;
    }
    if (muted) {
        e = segment(x, y, 21, 11, 30, 21) - 1.3;
        d = e < d ? e : d;
        e = segment(x, y, 30, 11, 21, 21) - 1.3;
        return e < d ? e : d;
    }
    {   /* two waves */
        const double r = root((x - 17) * (x - 17) + (y - 16) * (y - 16));
        if (x > 20 && absd(y - 16) < (x - 17) * 1.2) {
            e = absd(r - 7) - 1.3;
            d = e < d ? e : d;
            e = absd(r - 12.5) - 1.3;
            d = e < d ? e : d;
        }
    }
    return d;
}

/* px: b->w * b->h pixels */
void volume_paint(uint32_t* px, const struct volume_box* b, int pct, int word, int muted)
{
    const double s = b->s;
    const int want = s < 0.9 ? 18 : s < 1.06 ? 22 : 25;
    const struct vol_word* w = 0;
    int x, y, i;
    if (pct < 0)
        pct = 0;
    if (pct > 100)
        pct = 100;
    if (word < 0 || word > 2)
        word = 0;
    memset(px, 0, (size_t)b->w * (size_t)b->h * 4);
    for (y = 0; y < b->h; ++y) {
        for (x = 0; x < b->w; ++x) {
            uint32_t* d = px + y * b->w + x;
            const double X = (x + 0.5) / s, Y = (y + 0.5) / s;   /* in the 400x96 design */
            const double panel = box(X, Y, 200, 48, 200, 48, 8) * s;
            const double track = box(X, Y, 200, 35.5, 130, 5, 2) * s;
            over(d, 18, 22, 27, 0.90 * clamp01(0.5 - panel));
            over(d, 255, 255, 255, 0.16 * clamp01(1 - absd(panel + 0.5)));
            if (track < 1) {
                over(d, 104, 112, 120, clamp01(0.5 - track));
                if (Y > 31.5 && Y < 39.5 && X > 71 && X < 329)
                    over(d, 11, 13, 15, 1);
                if (X < 70 + 260 * pct / 100.0) {
                    const int g = 246 - (int)(clamp01((Y - 30.5) / 10) * 44);
                    over(d, g - 2, g, g + 2 > 255 ? 255 : g + 2, clamp01(0.5 - track));
                }
            }
            if (X < 64 && Y > 14 && Y < 58) {
                const double ic = icon(word, muted, X - 22, Y - 20) * s;
                over(d, 230, 237, 243, clamp01(0.5 - ic));
            }
        }
    }
    for (i = 0; i < (int)(sizeof(VOL_WORDS) / sizeof(VOL_WORDS[0])); ++i)
        if (VOL_WORDS[i].px == want) {
            w = &VOL_WORDS[i + word];
            break;
        }
    if (w) {
        const int lx = (b->w - w->w) / 2, ly = (int)(52 * s + 0.5);
        for (y = 0; y < w->h; ++y)
            for (x = 0; x < w->w; ++x)
                if (ly + y < b->h && lx + x >= 0 && lx + x < b->w)
                    over(px + (ly + y) * b->w + lx + x, 211, 228, 242, w->a[y * w->w + x] / 255.0);
    }
}
