/* host test of cp_display_evo.c under qemu-arm with fake car libraries and a fake LayerManagerControl */
#include <stdarg.h>
#include <stdio.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "cp.h"
struct cp_options g_opt;
volatile int g_stop;
void say(const char* fmt, ...) { va_list a; va_start(a, fmt); vprintf(fmt, a); va_end(a); putchar('\n'); fflush(stdout); }
long long ms_now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000LL + t.tv_nsec / 1000000; }
void sleep_ms(unsigned ms) { struct timespec t = {ms / 1000, (long)(ms % 1000) * 1000000L}; nanosleep(&t, 0); }
int main(int argc, char** argv)
{
    static unsigned char params[] = {0, 0, 0, 1, 0x67, 1, 2, 3, 0, 0, 0, 1, 0x68, 4};
    static unsigned char key[4000] = {0, 0, 0, 1, 0x65}, other[2000] = {0, 0, 0, 1, 0x41};
    int i, frames = argc > 1 ? atoi(argv[1]) : 90;
    if (argc > 1 && !strcmp(argv[1], "--show-pipe")) {   /* the helper display_child_open starts, its arguments */
        unsigned w = 800, h = 480;
        for (i = 2; i + 1 < argc; i += 2) {
            if (!strcmp(argv[i], "--width")) w = (unsigned)atoi(argv[i + 1]);
            else if (!strcmp(argv[i], "--height")) h = (unsigned)atoi(argv[i + 1]);
            else if (!strcmp(argv[i], "--left")) g_opt.margin_x = atoi(argv[i + 1]);
            else { say("TEST: helper argument %s", argv[i]); return 1; }
        }
        g_opt.width = (int)w;
        g_opt.height = (int)h;
        say("TEST: helper %ux%u from %d", w, h, g_opt.margin_x);
        { const int ended = display_pipe(w, h); return ended < 0 ? 1 : ended; }
    }
    if (argc > 1 && !strcmp(argv[1], "size")) {   /* test_display size: the screen's size, read only */
        unsigned w = 0, h = 0;
        if (display_screen_size(&w, &h)) { say("TEST: no size"); return 1; }
        say("TEST: screen %ux%u", w, h);
        return 0;
    }
    if (argc > 2 && !strcmp(argv[1], "pipe")) {   /* test_display pipe N: the session's way, through the helper */
        frames = atoi(argv[2]);
        if (getenv("MARGIN")) g_opt.margin_x = atoi(getenv("MARGIN"));   /* MINI: passed on to the helper */
        if (display_child_open(getenv("WIDTH") ? (unsigned)atoi(getenv("WIDTH")) : 800, 480)) { say("TEST: display_child_open failed"); return 1; }
        for (i = 0; i < frames; ++i)
            display_child_au(params, sizeof params, i % 30 ? other : key, i % 30 ? sizeof other : sizeof key, i % 30 == 0);
        if (getenv("FAKE_ABORT")) {   /* the decoder gives up: the helper ends by itself and says why */
            for (i = 0; i < 300 && !display_child_gave_up(); ++i)
                usleep(10000);
            if (i == 300) { say("TEST: no give up"); return 1; }
            say("TEST: the decoder gave up");
            if (display_child_open(800, 480)) { say("TEST: no second decoder"); return 1; }
            display_child_au(params, sizeof params, key, sizeof key, 1);
        }
        display_child_close();
        say("TEST: done");
        return 0;
    }
    if (getenv("MARGIN"))   /* MINI: the picture inside the round bezel, from MARGIN, WIDTH wide */
        g_opt.margin_x = atoi(getenv("MARGIN"));
    if (getenv("WIDTH"))
        g_opt.width = atoi(getenv("WIDTH"));
    if (argc > 2)   /* test_display 0 FILE SECONDS: --show */
        return display_file(argv[2], 800, 480, atoi(argv[3]));
    if (display_open(800, 480)) { say("TEST: display_open failed"); return 1; }
    display_au(params, sizeof params, other, sizeof other, 0);   /* before a key frame: dropped */
    for (i = 0; i < frames; ++i)
        display_au(params, sizeof params, i % 30 ? other : key, i % 30 ? sizeof other : sizeof key, i % 30 == 0);
    display_close();
    say("TEST: done");
    return 0;
}
