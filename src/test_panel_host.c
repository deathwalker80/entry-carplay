/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 DeathWalkeR
 *
 * Host test of cp_panel.c: CarPlay's part of the screen and its mm, as the factory's CarPlay from the coding, and the
 * table without it. The factory's values: CARPLAY's arithmetic (cp_panel.c) worked out by hand for each coding.
 */
#include "cp_panel.h"

#include <stdio.h>
#include <string.h>

static int g_fail;

static void check(int ok, const char* what)
{
    printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        g_fail = 1;
}

static void plan(const char* coding, int mini, unsigned sw, unsigned sh, int mmw, int mmh, struct panel_plan* p)
{
    struct cid_coding c;
    const int have = coding && !cid_coding_parse(coding, &c);
    panel_plan_make(have ? &c : 0, mini, sw, sh, mmw, mmh, p);
}

static void is(const char* coding, int mini, unsigned sw, unsigned sh, unsigned left, unsigned w, unsigned h, int mw,
               int mh, int factory, const char* what)
{
    struct panel_plan p;
    char line[256];
    plan(coding, mini, sw, sh, 0, 0, &p);
    snprintf(line, sizeof(line), "%s (got left %u %ux%u %dx%d mm%s)", what, p.left, p.width, p.height, p.width_mm,
             p.height_mm, p.factory ? ", factory" : ", table");
    check(p.left == left && p.width == w && p.height == h && p.width_mm == mw && p.height_mm == mh &&
              p.factory == factory, line);
}

int main(void)
{
    struct cid_coding c;
    struct panel_plan p;
    check(!cid_coding_parse("size=3 res=2 ar=22 mini=1 full=1", &c) && c.size == 3 && c.res == 2 && c.ar == 22 &&
              c.mini == 1 && c.full == 1, "parse: the plugin's line");
    check(!cid_coding_parse("size=0 res=0 ar=0 mini=0 full=0", &c), "parse: nothing read is a valid line");
    check(cid_coding_parse("size=3 res=2 ar=16 mini=1 full=1", &c), "parse: CID_DISP_AR other than 15 / 22 refused");
    check(cid_coding_parse("size=5 res=2 ar=22 mini=0 full=1", &c), "parse: CID_DISPLAY_SIZE 5 refused");
    check(cid_coding_parse("size=3 res=2 ar=22 mini=2 full=1", &c), "parse: mini 2 refused");
    check(cid_coding_parse("size=3 res=2 ar=22 mini=1 full=1 x", &c), "parse: something after it refused");
    check(cid_coding_parse("size=3 res=2 ar=22 mini=1", &c), "parse: a field missing refused");
    check(cid_coding_parse("", &c) && cid_coding_parse(0, &c), "parse: empty and none refused");

    /* the factory's, CARPLAY_FULLSCREEN set */
    is("size=1 res=1 ar=15 mini=0 full=1", 0, 800, 480, 0, 800, 480, 140, 84, 1, "6.5 BMW 1.00: 800x480, 140x84 mm");
    is("size=1 res=1 ar=22 mini=0 full=1", 0, 800, 480, 0, 800, 480, 142, 80, 1, "6.5 BMW 1.07: 800x480, 142x80 mm");
    is("size=1 res=1 ar=15 mini=1 full=1", 1, 800, 480, 44, 711, 480, 124, 84, 1,
       "6.5 MINI 1.00: 711x480 from 44, 124x84 mm");
    is("size=1 res=1 ar=22 mini=1 full=1", 1, 800, 480, 44, 711, 480, 126, 80, 1,
       "6.5 MINI 1.07: 711x480 from 44, 126x80 mm");
    is("size=3 res=2 ar=15 mini=0 full=1", 0, 1280, 480, 0, 1280, 480, 209, 78, 1, "8.8 BMW 1.00: 209x78 mm");
    is("size=3 res=2 ar=22 mini=0 full=1", 0, 1280, 480, 0, 1280, 480, 210, 73, 1, "8.8 BMW 1.07: 210x73 mm");
    is("size=3 res=2 ar=15 mini=1 full=1", 1, 1280, 480, 50, 1180, 480, 192, 78, 1,
       "8.8 MINI 1.00: 1180x480 from 50, 192x78 mm");
    is("size=3 res=2 ar=22 mini=1 full=1", 1, 1280, 480, 50, 1180, 480, 194, 73, 1,
       "8.8 MINI 1.07: 1180x480 from 50, 194x73 mm");
    is("size=4 res=3 ar=15 mini=0 full=1", 0, 1440, 540, 0, 1440, 540, 243, 91, 1, "10.25 BMW 1.00: 243x91 mm");
    is("size=4 res=3 ar=22 mini=0 full=1", 0, 1440, 540, 0, 1440, 540, 245, 86, 1, "10.25 BMW 1.07: 245x86 mm");
    is("size=4 res=3 ar=15 mini=1 full=1", 1, 1440, 540, 0, 1440, 540, 243, 91, 1,
       "10.25 MINI (the factory's 750x480 not as high as the screen): the whole screen");
    /* CARPLAY_FULLSCREEN not set: the full screen picture all the same */
    is("size=3 res=2 ar=15 mini=0 full=0", 0, 1280, 480, 0, 1280, 480, 209, 78, 1,
       "8.8 BMW without CARPLAY_FULLSCREEN: 1280 wide all the same");
    is("size=3 res=2 ar=15 mini=1 full=0", 1, 1280, 480, 50, 1180, 480, 192, 78, 1,
       "8.8 MINI without CARPLAY_FULLSCREEN: 1180 wide all the same");
    /* CID_DISP_AR not read: 1.00, as the factory's for a value it does not know */
    is("size=3 res=2 ar=0 mini=0 full=1", 0, 1280, 480, 0, 1280, 480, 209, 78, 1, "CID_DISP_AR not read: 1.00");
    /* CID_DISPLAY_SIZE 7_0: the factory's 8.8 */
    is("size=2 res=2 ar=15 mini=0 full=1", 0, 1280, 480, 0, 1280, 480, 209, 78, 1, "CID_DISPLAY_SIZE 7_0: as 8.8");
    /* the brand without the series: the coding's series wins */
    is("size=3 res=2 ar=15 mini=0 full=1", 1, 1280, 480, 0, 1280, 480, 209, 78, 1,
       "coded series not a MINI: the whole screen, whatever the oem file says");

    /* the coding not usable: the table */
    plan("size=3 res=2 ar=15 mini=0 full=1", 0, 800, 480, 0, 0, &p);
    check(!p.factory && p.note && strstr(p.note, "not the screen's size") && p.width == 800 && p.width_mm == 142 &&
              p.height_mm == 85, "CID_DISPLAY_RES 1280x480 on an 800x480 screen: the table, said why");
    plan("size=1 res=2 ar=15 mini=0 full=1", 0, 1280, 480, 0, 0, &p);
    check(!p.factory && p.note && strstr(p.note, "do not match") && p.width_mm == 209,
          "CID_DISPLAY_SIZE 6.5 with 1280x480: the table, said why");
    plan("size=0 res=2 ar=15 mini=0 full=1", 0, 1280, 480, 0, 0, &p);
    check(!p.factory && p.note && strstr(p.note, "SIZE not read"), "CID_DISPLAY_SIZE not read: the table, said why");
    is(0, 0, 800, 480, 0, 800, 480, 142, 85, 0, "no coding, 800x480 BMW: 142x85 mm (the table)");
    is(0, 1, 800, 480, 44, 711, 480, 126, 85, 0, "no coding, 800x480 MINI: 711 from 44, 126x85 mm");
    is(0, 1, 1280, 480, 50, 1180, 480, 192, 78, 0, "no coding, 1280x480 MINI: 1180 from 50, 192x78 mm");
    is(0, 0, 1440, 540, 0, 1440, 540, 244, 91, 0, "no coding, 1440x540: 244x91 mm");
    is(0, 1, 1440, 540, 0, 1440, 540, 244, 91, 0, "no coding, 1440x540 MINI: the whole screen");
    is(0, 0, 1024, 600, 0, 1024, 600, 166, 97, 0, "no coding, another screen: 0.163 mm a pixel");
    plan(0, 0, 800, 480, 150, 90, &p);
    check(!p.factory && p.width_mm == 150 && p.height_mm == 90, "no coding, --mm 150 90: used");
    plan("size=1 res=1 ar=22 mini=0 full=1", 0, 800, 480, 150, 90, &p);
    check(p.factory && p.width_mm == 142 && p.height_mm == 80, "the coding read: --mm not used");
    printf(g_fail ? "panel: FAILED\n" : "panel: all passed\n");
    return g_fail;
}
