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
/* the car's routing, faked: registered or not, each route granted 300 ms after it is wanted (or never) */
static int f_on, f_ready, f_grant = 1, f_stops;
static long long f_want_at[3];
int car_audio_start(void) { f_on = 1; return 0; }
int car_audio_ready(void) { return f_on && f_ready; }
void car_audio_stop(void) { f_on = 0; ++f_stops; }
void source_want(int w, int on) { f_want_at[w] = on ? ms_now() : 0; }
int source_held(int w) { return f_grant && f_want_at[w] && ms_now() - f_want_at[w] > 300; }
static int mic_on(void) { return 1; }
static int mic_off(void) { return 0; }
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
    check(r == -1 && strstr(logbuf, "held") == 0 && strstr(logbuf, "another program may hold it") != 0
          && strstr(logbuf, "never opened") != 0, "busy output: reported once, retried, the test says it never opened");
    logbuf[0] = 0;
    t0 = ms_now();
    {
        void* in = alsa_in_open("busy_twice", 16000, 1, mic_on);
        check(in && ms_now() - t0 >= 900 && strstr(logbuf, "open at try 3") != 0, "busy input: open at the third try");
        if (in)
            alsa_in_close(in);
    }
    logbuf[0] = 0;
    t0 = ms_now();
    check(!alsa_in_open("busy", 16000, 1, mic_on) && ms_now() - t0 >= 1900 && ms_now() - t0 < 3000
          && strstr(logbuf, "not open after 5 tries") != 0, "busy input: given up after five tries");
    t0 = ms_now();
    check(!alsa_in_open("busy", 16000, 1, mic_off) && ms_now() - t0 < 100, "busy input no longer wanted: not tried again");
    t0 = ms_now();
    check(!alsa_in_open("busy", 16000, 1, 0) && ms_now() - t0 < 100, "one try only when not asked for more");
    {
        int peak;
        short s[4] = {32767, -32768, 32767, -32768};
        const double db = level_db(s, 4, &peak);
        check(db > -0.01 && db < 0.01 && peak == 32768, "full scale: 0 dBFS");
        check(mean_square_db(0.01) > -20.01 && mean_square_db(0.01) < -19.99 && mean_square_db(0) == -99, "dB without libm");
    }
    /* --audio-route-test: not registered: nothing asked, the test fails */
    logbuf[0] = 0;
    r = audio_route_test("entertainment", 1);
    check(r == -1 && strstr(logbuf, "not registered") && f_stops == 1 && !f_want_at[0], "route test, not registered: nothing asked");
    /* registered: 0x315 granted, 1 s of 1 kHz at 44.1 kHz stereo, then 0x31A with 2 s on carplay_alt, all given back */
    f_ready = 1;
    logbuf[0] = 0;
    *played = 0;
    t0 = ms_now();
    r = audio_route_test("entertainment", 1);
    check(r == 0 && strstr(logbuf, "0x315 granted") && strstr(logbuf, "output entertainment open (44100 Hz, 2 channel")
          && strstr(logbuf, "output carplay_alt open (44100 Hz, 1 channel") && strstr(logbuf, "1000 Hz on entertainment")
          && strstr(logbuf, "660 Hz on carplay_alt"), "route test: the tone under 0x315 (stereo), then under 0x31A (mono), at 44.1 kHz");
    check(*played >= (44100 + 44100 * 2) * 9 / 10 && *played <= (44100 + 44100 * 2) * 11 / 10,
          "route test: 1 s and 2 s of frames played at their pace");
    check(f_stops == 2 && !f_want_at[0] && !f_want_at[1], "route test: the routes given back, the source stopped");
    /* the car never grants: told, nothing played */
    f_grant = 0;
    logbuf[0] = 0;
    r = audio_route_test("entertainment", 1);
    check(r == -1 && strstr(logbuf, "not granted within 20 s") && f_stops == 3, "route test, never granted: said after 20 s");
    if (!fails)
        printf("ALSA LIVE TEST OK\n");
    return fails ? 1 : 0;
}
