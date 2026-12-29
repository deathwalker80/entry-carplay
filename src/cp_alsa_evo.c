/* entry_carplay: the EntryEvo's sound through its own ALSA (libasound.so.2, opened at run time).
 * SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 DeathWalkeR
 *
 * The head unit's /etc/asound.conf (bench 2026-12-09) puts its outputs on the 8 TDM channels of the Dirana DSP
 * (hw:0,0, 44.1 kHz S32, dshare: one writer per channel): "entertainment" channels 0-1 (stereo), "navi" 2, "tel_out1"
 * 3, "voiceprompt" 4, "tts" 5, "carplay_alt" 6; and its inputs on the same device's capture (dsnoop, shared by every
 * reader): "mic1" channel 0, "mic2" channel 1, "ref_signal" channel 2 (the DSP's reference for echo cancelling: what it
 * plays, as far as the name says; not verified). The plugs convert rate, format and channels.
 *
 * What is written to an output is heard only while the car's audio routing has that channel on the speakers: the source
 * the driver picked in iDrive (for "entertainment": the USB / iPhone player, vmostAuxInUSB, which writes there itself
 * while it plays). Nothing is asked of the car's routing here.
 *   alsa_out_*  an output, opened only while there is sound (the player of the car may need it otherwise: dshare keeps
 *               a channel to one writer); a busy output is retried each second.
 *   alsa_in_*   an input (the microphone).
 *   level_*     --audio-level PCM: a capture read on its own thread while the session runs, its level logged each second
 *               while it moves: whether our sound reaches the DSP's output with no speaker on the bench.
 */
#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cp.h"

#define SND_PCM_STREAM_PLAYBACK 0
#define SND_PCM_STREAM_CAPTURE 1
#define SND_PCM_NONBLOCK 1
#define SND_PCM_FORMAT_S16_LE 2
#define SND_PCM_ACCESS_RW_INTERLEAVED 3

static struct {
    void* lib;
    int (*open)(void**, const char*, int, int);
    int (*set_params)(void*, int, int, unsigned, unsigned, int, unsigned);
    long (*writei)(void*, const void*, unsigned long);
    long (*readi)(void*, void*, unsigned long);
    int (*wait)(void*, int);
    int (*recover)(void*, int, int);
    int (*close)(void*);
    const char* (*strerror)(int);
} A;
static pthread_mutex_t g_load = PTHREAD_MUTEX_INITIALIZER;

static int fn(const char* name, void* f)
{
    void* p = dlsym(A.lib, name);
    memcpy(f, &p, sizeof(p));
    return p != 0;
}

int alsa_load(void)
{
    int ok = 1;
    pthread_mutex_lock(&g_load);
    if (!A.lib) {
        void* lib = dlopen("libasound.so.2", RTLD_NOW | RTLD_GLOBAL);
        if (!lib) {
            say("alsa: libasound.so.2: %s", dlerror());
            pthread_mutex_unlock(&g_load);
            return -1;
        }
        A.lib = lib;
        ok &= fn("snd_pcm_open", &A.open);
        ok &= fn("snd_pcm_set_params", &A.set_params);
        ok &= fn("snd_pcm_writei", &A.writei);
        ok &= fn("snd_pcm_readi", &A.readi);
        ok &= fn("snd_pcm_wait", &A.wait);
        ok &= fn("snd_pcm_recover", &A.recover);
        ok &= fn("snd_pcm_close", &A.close);
        ok &= fn("snd_strerror", &A.strerror);
        if (!ok) {
            say("alsa: libasound.so.2 lacks a function");
            A.lib = 0;   /* kept loaded: never unloaded */
        }
    }
    ok = A.lib != 0;
    pthread_mutex_unlock(&g_load);
    return ok ? 0 : -1;
}

static const char* err(int e)
{
    return A.strerror ? A.strerror(e) : "?";
}

static void* pcm_open(const char* name, int stream, unsigned rate, unsigned channels, unsigned latency_us, int* e)
{
    void* p = 0;
    int r = A.open(&p, name, stream, SND_PCM_NONBLOCK);
    if (r < 0) {
        *e = r;
        return 0;
    }
    r = A.set_params(p, SND_PCM_FORMAT_S16_LE, SND_PCM_ACCESS_RW_INTERLEAVED, channels, rate, 1, latency_us);
    if (r < 0) {
        A.close(p);
        *e = r;
        return 0;
    }
    *e = 0;
    return p;
}

/* ---- an output ---- */

void alsa_out_init(struct alsa_out* o, const char* name, unsigned rate, unsigned channels)
{
    memset(o, 0, sizeof(*o));
    o->name = name;
    o->rate = rate;
    o->channels = channels;
}

int alsa_out_open(struct alsa_out* o)
{
    int e;
    const long long now = ms_now();
    if (o->pcm)
        return 0;
    if (alsa_load() || now < o->retry_at)
        return -1;
    o->pcm = pcm_open(o->name, SND_PCM_STREAM_PLAYBACK, o->rate, o->channels, 100000, &e);
    if (!o->pcm) {
        o->retry_at = now + 1000;
        if (o->fails++ % 30 == 0)   /* once, then every 30 s */
            say("alsa: output %s: %s (%d)%s", o->name, err(e), e,
                e == -EBUSY || e == -EINVAL ? ": another program may hold it; tried again each second" : "");
        return -1;
    }
    o->fails = 0;
    ++o->opens;
    say("alsa: output %s open (%u Hz, %u channel(s), s16)", o->name, o->rate, o->channels);
    return 0;
}

/* frames written, waiting up to 200 ms for room; -1 on an error that closed the output */
int alsa_out_write(struct alsa_out* o, const short* pcm, unsigned frames)
{
    unsigned done = 0;
    int waits = 0;
    while (o->pcm && done < frames) {
        const long n = A.writei(o->pcm, pcm + done * o->channels, frames - done);
        if (n > 0) {
            done += (unsigned)n;
            o->frames += (unsigned long long)n;
            continue;
        }
        if (n == -EAGAIN) {
            if (++waits > 2)
                break;
            A.wait(o->pcm, 100);
            continue;
        }
        if (A.recover(o->pcm, (int)n, 1) < 0) {
            say("alsa: output %s: %s: closed", o->name, err((int)n));
            alsa_out_close(o);
            return -1;
        }
        ++o->underruns;
    }
    return (int)done;
}

void alsa_out_close(struct alsa_out* o)
{
    if (!o->pcm)
        return;
    A.close(o->pcm);
    o->pcm = 0;
    say("alsa: output %s closed (%llu frames written in all, %u underruns)", o->name, o->frames, o->underruns);
}

/* ---- an input ---- */

/* A busy capture is tried up to four more times, 500 ms apart: one failed open was the whole Siri request or call
 * without a microphone (the oguzkarcan project's #32). A failed open is harmless here: cp_alsa_sem.c. */
#define IN_TRIES 5

volatile int g_mic_busy;

void* alsa_in_open(const char* name, unsigned rate, unsigned channels, int (*wanted)(void))
{
    int e = 0, tries, i;
    void* p;
    if (alsa_load())
        return 0;
    for (tries = 1; ; ++tries) {
        p = pcm_open(name, SND_PCM_STREAM_CAPTURE, rate, channels, 100000, &e);
        if (p) {
            if (tries > 1)
                say("alsa: input %s: open at try %d", name, tries);
            g_mic_busy = 0;
            return p;
        }
        if (tries == 1)
            say("alsa: input %s: %s (%d)", name, err(e), e);
        g_mic_busy = e == -EBUSY;   /* cp_audio.c: Siri's route given back early */
        if (e != -EBUSY || !wanted || tries == IN_TRIES)
            break;
        for (i = 0; i < 5 && wanted(); ++i)
            sleep_ms(100);
        if (!wanted())
            break;
    }
    if (tries > 1)
        say("alsa: input %s: not open after %d tries", name, tries);
    g_mic_busy = 0;
    return 0;
}

/* frames read, waiting up to 200 ms; 0 when none came, -1 on an error that could not be recovered */
int alsa_in_read(void* pcm, short* buf, unsigned frames)
{
    long n;
    A.wait(pcm, 200);   /* an error shows in the read */
    n = A.readi(pcm, buf, frames);
    if (n >= 0)
        return (int)n;
    if (n == -EAGAIN)
        return 0;
    return A.recover(pcm, (int)n, 1) < 0 ? -1 : 0;
}

void alsa_in_close(void* pcm)
{
    if (pcm)
        A.close(pcm);
}

/* ---- the level of a capture ---- */

static pthread_t g_level_thread;
static volatile int g_level_run;
static int g_level_on;
static const char* g_level_name;

/* 10 log10 of a mean square of full scale 1, without libm: -99 for silence (error under 0.01 dB) */
double mean_square_db(double ms)
{
    double t, t2, ln;
    int e = 0;
    if (ms <= 1e-12)
        return -99;
    while (ms < 0.5) {
        ms *= 2;
        --e;
    }
    while (ms >= 1) {
        ms /= 2;
        ++e;
    }
    t = (ms - 1) / (ms + 1);   /* ln x = 2 (t + t^3/3 + t^5/5 + ...), |t| <= 1/3 */
    t2 = t * t;
    ln = 2 * t * (1 + t2 / 3 + t2 * t2 / 5 + t2 * t2 * t2 / 7 + t2 * t2 * t2 * t2 / 9) + e * 0.69314718055994531;
    return 10 * ln / 2.30258509299404568;
}

/* dBFS of a block, -99 for silence */
double level_db(const short* s, unsigned n, int* peak)
{
    double sum = 0;
    unsigned i;
    int p = 0;
    for (i = 0; i < n; ++i) {
        const int v = s[i] < 0 ? -s[i] : s[i];
        if (v > p)
            p = v;
        sum += (double)s[i] * s[i];
    }
    if (peak)
        *peak = p;
    return n ? mean_square_db(sum / n / (32768.0 * 32768.0)) : -99;
}

static void* level_thread(void* arg)
{
    static short buf[1600];
    void* pcm;
    double sum = 0;
    unsigned got = 0, logged = 0;
    int peak = 0, last_loud = 0;
    long long next = ms_now() + 1000;
    (void)arg;
    pcm = alsa_in_open(g_level_name, 16000, 1, 0);
    if (!pcm)
        return 0;
    say("level: reading %s (16 kHz mono): its level each second while it is not silent", g_level_name);
    while (g_level_run && !g_stop) {
        const int n = alsa_in_read(pcm, buf, sizeof(buf) / sizeof(buf[0]));
        int p, i;
        if (n < 0) {
            say("level: %s: read failed: stopped", g_level_name);
            break;
        }
        for (i = 0; i < n; ++i)
            sum += (double)buf[i] * buf[i];
        got += (unsigned)(n > 0 ? n : 0);
        if (n > 0) {
            level_db(buf, (unsigned)n, &p);
            if (p > peak)
                peak = p;
        }
        if (ms_now() >= next) {
            const double db = got ? mean_square_db(sum / got / (32768.0 * 32768.0)) : -99;
            const int loud = db > -70;
            if ((loud || last_loud) && logged < 600) {   /* while it moves, and the second it goes quiet */
                say("level: %s %.1f dBFS (peak %d)", g_level_name, db, peak);
                ++logged;
            }
            last_loud = loud;
            sum = 0;
            got = 0;
            peak = 0;
            next += 1000;
        }
    }
    alsa_in_close(pcm);
    say("level: %s closed", g_level_name);
    return 0;
}

void level_start(const char* name)
{
    if (g_level_on || !name || !name[0])
        return;
    g_level_name = name;
    g_level_run = 1;
    g_level_on = !pthread_create(&g_level_thread, 0, level_thread, 0);
}

void level_stop(void)
{
    if (!g_level_on)
        return;
    g_level_run = 0;
    pthread_join(g_level_thread, 0);
    g_level_on = 0;
}

/* ---- --audio-test SECONDS: a tone to the output, the level of --audio-level meanwhile ---- */

/* cos x by its series, for the small step of a tone (no libm) */
static double small_cos(double x)
{
    const double x2 = x * x;
    return 1 - x2 / 2 + x2 * x2 / 24 - x2 * x2 * x2 / 720 + x2 * x2 * x2 * x2 / 40320;
}

int audio_tone_test(const char* out_name, const char* level_name, int seconds)
{
    static short b[2 * 480];
    struct alsa_out o;
    const double w = 2 * 3.14159265358979 * 440.0 / 48000.0, c2 = 2 * small_cos(w);
    double y1 = 0, y2 = -0.1 * 32768 * (w - w * w * w / 6);   /* sin(-w) at -20 dBFS */
    long long end, opened = 0;
    unsigned long long frames = 0;
    if (alsa_load())
        return -1;
    level_start(level_name);
    alsa_out_init(&o, out_name, 48000, 2);
    say("tone: 440 Hz at -20 dBFS to %s for %d s", out_name, seconds);
    end = ms_now() + seconds * 1000LL;
    while (!g_stop && ms_now() < end) {
        unsigned i;
        if (!o.pcm) {
            if (alsa_out_open(&o)) {
                sleep_ms(100);
                continue;
            }
            opened = ms_now();
        }
        for (i = 0; i < 480; ++i) {
            const double y = c2 * y1 - y2;
            y2 = y1;
            y1 = y;
            b[2 * i] = b[2 * i + 1] = (short)y;
        }
        if (alsa_out_write(&o, b, 480) > 0)
            frames += 480;
    }
    alsa_out_close(&o);
    level_stop();
    say("tone: %llu frames played%s", frames, opened ? "" : " (the output never opened)");
    return opened ? 0 : -1;
}

/* ---- --audio-route-test S: CarPlay's source on the car's routing, with a tone (the bench) ----
 * The program registered as CarPlay's source (AuxiliaryInput 24.70, as the factory CARPLAY: cp_source_evo.c), the
 * music's route 0x315 asked, a 1 kHz tone at -20 dBFS on OUT (entertainment, 44.1 kHz stereo) for S seconds once the car
 * grants it, then the prompts' route 0x31A with 2 s of 660 Hz on carplay_alt (mono), then everything given back: the
 * source 0x315 took the place of built again, the source deregistered. Every vMOST message of it in the log. */
static int route_tone(const char* name, unsigned channels, double hz, int seconds)
{
    static short b[2 * 441];
    struct alsa_out o;
    const double w = 2 * 3.14159265358979 * hz / 44100.0, c2 = 2 * small_cos(w);
    double y1 = 0, y2 = -0.1 * 32768 * (w - w * w * w / 6);   /* sin(-w) at -20 dBFS */
    long long end, opened = 0;
    unsigned long long frames = 0;
    alsa_out_init(&o, name, 44100, channels);
    end = ms_now() + seconds * 1000LL;
    while (!g_stop && ms_now() < end) {
        unsigned i;
        if (!o.pcm) {
            if (alsa_out_open(&o)) {
                sleep_ms(100);
                continue;
            }
            opened = ms_now();
        }
        for (i = 0; i < 441; ++i) {
            const double y = c2 * y1 - y2;
            y2 = y1;
            y1 = y;
            b[channels * i] = (short)y;
            if (channels == 2)
                b[2 * i + 1] = (short)y;
        }
        if (alsa_out_write(&o, b, 441) > 0)
            frames += 441;
    }
    alsa_out_close(&o);
    say("route test: %.0f Hz on %s: %llu frames played%s", hz, name, frames, opened ? "" : " (the output never opened)");
    return opened ? 0 : -1;
}

static long long wait_held(int which, int ms)
{
    const long long t0 = ms_now();
    while (!g_stop && !source_held(which) && ms_now() - t0 < ms)
        sleep_ms(50);
    return source_held(which) ? ms_now() - t0 : -1;
}

int audio_route_test(const char* out_name, int seconds)
{
    long long t0, granted;
    int ok = 0;
    if (alsa_load())
        return -1;
    say("route test: CarPlay's source on the car's routing, tone %d s on %s", seconds, out_name);
    if (car_audio_start()) {
        say("route test: no vMOST connection: nothing sent");
        return -1;
    }
    t0 = ms_now();
    while (!g_stop && !car_audio_ready() && ms_now() - t0 < 3000)
        sleep_ms(50);
    if (!car_audio_ready()) {
        say("route test: not registered as 24.70: nothing asked of the car");
        car_audio_stop();
        return -1;
    }
    source_want(0, 1);
    granted = wait_held(0, 20000);
    if (granted < 0) {
        say("route test: 0x315 not granted within 20 s");
    } else {
        say("route test: 0x315 granted %lld ms after asking: the tone now (listen to the speakers)", granted);
        ok = !route_tone(out_name, 2, 1000.0, seconds);
        source_want(1, 1);
        granted = wait_held(1, 8000);
        if (granted < 0)
            say("route test: 0x31A not granted within 8 s");
        else {
            say("route test: 0x31A granted %lld ms after asking: 2 s of 660 Hz on carplay_alt", granted);
            route_tone("carplay_alt", 1, 660.0, 2);
        }
        source_want(1, 0);
    }
    source_want(0, 0);
    car_audio_stop();
    say("route test: over (%s)", ok ? "tone played under 0x315" : "no tone under 0x315");
    return ok ? 0 : -1;
}
