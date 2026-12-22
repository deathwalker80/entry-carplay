/* the volume bar's logic and drawing (src/cp_volume.c); with an argument, the bars as raw ARGB files there
 * SPDX-License-Identifier: GPL-3.0-only */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cp.h"

static int bad;
#define CHECK(c, what) do { if (c) printf("ok   %s\n", what); else { printf("FAIL %s\n", what); ++bad; } } while (0)

int main(int argc, char** argv)
{
    static const int screens[3][2] = {{800, 480}, {1280, 480}, {1440, 540}};
    struct volume_state v;
    struct volume_box b;
    unsigned char m[5] = {1, 0, 20, 0, 60};
    int pct = -1, i, k;
    volume_reset(&v, 0);
    CHECK(!volume_feed(&v, m, 5, 100, &pct), "a level right after the read is its answer: no bar");
    CHECK(!volume_feed(&v, m, 5, 5000, &pct), "the same level again: no bar");
    m[2] = 30;
    CHECK(volume_feed(&v, m, 5, 5040, &pct) && pct == 50, "a step: the bar at 50 %");
    CHECK(!volume_feed(&v, m, 5, 5041, &pct), "the repeat a moment later: nothing");
    m[3] = 15;
    CHECK(volume_feed(&v, m, 5, 6000, &pct), "another source's volume (its minimum): the bar");
    CHECK(volume_mute(&v, &pct) && pct == 0 && v.muted, "the knob pressed: muted, 0 %");
    CHECK(volume_mute(&v, &pct) && pct == 50 && !v.muted, "pressed again: the level back");
    m[0] = 2;
    CHECK(!volume_feed(&v, m, 5, 7000, &pct), "another display's record: ignored");
    m[0] = 1;
    m[2] = 90;
    CHECK(!volume_feed(&v, m, 5, 7000, &pct), "a level above the maximum: ignored");
    CHECK(!volume_feed(&v, m, 4, 7000, &pct), "a short message: ignored");
    volume_reset(&v, 0);
    m[2] = 6;
    m[3] = 0;
    CHECK(volume_feed(&v, m, 5, 2000, &pct) && pct == 10, "the first level after the refused read: the bar");
    for (i = 0; i < 3; ++i) {
        uint32_t* px;
        volume_layout(screens[i][0], screens[i][1], &b);
        printf("     %dx%d: bar %dx%d at %d,%d\n", screens[i][0], screens[i][1], b.w, b.h, b.x, b.y);
        CHECK(b.x >= 0 && b.y >= 0 && b.x + b.w <= screens[i][0] && b.y + b.h <= screens[i][1]
              && screens[i][0] - 2 * b.x - b.w <= 1, "inside the screen and centred");
        px = (uint32_t*)malloc((size_t)b.w * b.h * 4);
        for (k = 0; k < 3; ++k) {
            volume_paint(px, &b, 40 + 20 * k, k, 0);
            CHECK(px[0] == 0 && px[b.h / 2 * b.w + b.w / 2] >> 24 > 200, "round corners, solid panel");
            if (argc > 1) {
                char name[256];
                FILE* f;
                snprintf(name, sizeof(name), "%s/%d_%d_%d_%d_%d.raw", argv[1], screens[i][0], screens[i][1], k, b.w,
                         b.h);
                f = fopen(name, "wb");
                if (f) {
                    fwrite(px, 4, (size_t)b.w * b.h, f);
                    fclose(f);
                }
            }
        }
        free(px);
    }
    printf("%s\n", bad ? "VOLUME TEST FAILED" : "VOLUME TEST OK");
    return bad != 0;
}
