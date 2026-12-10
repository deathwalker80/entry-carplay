/* cp_alsa_evo.c with a fake libasound.so.2 (fake_asound.c): the tone test plays at its pace, a busy output is retried
 * and reported, the level of a capture is logged in dBFS */
#include <dlfcn.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "cp.h"
struct cp_options g_opt;
volatile int g_stop;
static int fails;
static char logbuf[1 << 16];
void say(const char* fmt, ...)
{
    char l[256];
    va_list a;
    va_start(a, fmt);
    vsnprintf(l, sizeof(l), fmt, a);
    va_end(a);
    printf("      %s\n", l);
    fflush(stdout);
    strncat(logbuf, l, sizeof(logbuf) - strlen(logbuf) - 2);
    strcat(logbuf, "\n");
}
long long ms_now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000LL + t.tv_nsec / 1000000; }
void sleep_ms(unsigned ms) { usleep(ms * 1000); }
static void check(int ok, const char* what) { printf("%s: %s\n", ok ? "ok  " : "FAIL", what); if (!ok) ++fails; }
int main(void)
{
    void* lib = dlopen("libasound.so.2", RTLD_NOW | RTLD_GLOBAL);
    unsigned long long* played;
    long long t0;
    int r;
    if (!lib) { printf("%s\n", dlerror()); return 1; }
    played = dlsym(lib, "fake_played");
    t0 = ms_now();
    r = audio_tone_test("entertainment", "ref_signal", 2);
    check(r == 0 && *played >= 48000 * 2 * 9 / 10 && *played <= 48000 * 2 * 11 / 10, "tone: 2 s played at 48 kHz pace");
    check(ms_now() - t0 < 3000, "tone: ended on time");
    check(strstr(logbuf, "level: ref_signal -20.") != 0 || strstr(logbuf, "level: ref_signal -19.") != 0, "level: -20 dBFS read");
    check(strstr(logbuf, "level: ref_signal closed") != 0, "level: closed at the end");
    logbuf[0] = 0;
    r = audio_tone_test("busy", "", 2);
    check(r == -1 && strstr(logbuf, "held") == 0 && strstr(logbuf, "the car's player holds it") != 0
          && strstr(logbuf, "never opened") != 0, "busy output: reported once, retried, the test says it never opened");
    {
        int peak;
        short s[4] = {32767, -32768, 32767, -32768};
        const double db = level_db(s, 4, &peak);
        check(db > -0.01 && db < 0.01 && peak == 32768, "full scale: 0 dBFS");
        check(mean_square_db(0.01) > -20.01 && mean_square_db(0.01) < -19.99 && mean_square_db(0) == -99, "dB without libm");
    }
    if (!fails)
        printf("ALSA LIVE TEST OK\n");
    return fails ? 1 : 0;
}
