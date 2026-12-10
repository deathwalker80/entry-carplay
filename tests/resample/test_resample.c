/* host test of cp_resample.c: tones through the converter, the result's spectrum measured (a single-bin DFT of the
 * tone, the rest as noise and folding): what the car will play of CarPlay's sound */
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cp.h"

void say(const char* fmt, ...) { va_list ap; va_start(ap, fmt); vprintf(fmt, ap); printf("\n"); va_end(ap); }
static int fails;
static void check(int ok, const char* what) { printf("%s: %s\n", ok ? "ok  " : "FAIL", what); fails += !ok; }

/* the tone's level and the strongest other component (dB below the tone), over a 4-term Blackman-Harris window (side
 * lobes 92 dB down): the tone looked for in steps of an eighth of a bin, the rest bin by bin outside 10 bins of it */
static double bin(const double* w, unsigned n, double rate, double k)
{
    double re = 0, im = 0;
    unsigned i;
    for (i = 0; i < n; ++i) {
        re += w[i] * cos(2 * M_PI * k * i / rate);
        im -= w[i] * sin(2 * M_PI * k * i / rate);
    }
    return sqrt(re * re + im * im);
}

static void measure(const short* x, unsigned n, double rate, double f, double* tone_db, double* worst_db, double* worst_f)
{
    double best = 0, other = 0, of = 0, k, step = rate / n;
    double* w = malloc(sizeof(double) * n);
    unsigned i;
    for (i = 0; i < n; ++i) {
        const double a = 2 * M_PI * i / (n - 1);
        w[i] = x[i] * (0.35875 - 0.48829 * cos(a) + 0.14128 * cos(2 * a) - 0.01168 * cos(3 * a));
    }
    for (k = f - step; k <= f + step; k += step / 8) {
        const double m = bin(w, n, rate, k);
        if (m > best)
            best = m;
    }
    for (k = 50; k < rate / 2 - 50; k += step) {
        double m;
        if (fabs(k - f) < 10 * step)
            continue;
        m = bin(w, n, rate, k);
        if (m > other) {
            other = m;
            of = k;
        }
    }
    free(w);
    *tone_db = 20 * log10(best / (n * 0.35875 / 2.0) / 32768.0);
    *worst_db = best > 0 ? 20 * log10(other / best) : 0;
    *worst_f = of;
}

static void tone(unsigned in_rate, unsigned out_rate, double f, double min_down, double max_loss)
{
    struct resampler r;
    unsigned i, n = 0, cap = out_rate / 2 + 64;
    short* out = malloc(sizeof(short) * 2 * cap);
    short tmp[2 * RS_MAX_OUT];
    short* mono = malloc(sizeof(short) * cap);
    double t_db, w_db, w_f;
    char what[200];
    resample_init(&r, in_rate, out_rate, 2);
    for (i = 0; i < in_rate / 2 + 200; ++i) {   /* half a second and the window's fill */
        const int v = (int)lrint(16384 * sin(2 * M_PI * f * i / in_rate));
        unsigned k, m = resample_push(&r, v, v, tmp);
        for (k = 0; k < m && n < cap; ++k, ++n) {
            out[2 * n] = tmp[2 * k];
            out[2 * n + 1] = tmp[2 * k + 1];
        }
    }
    for (i = 0; i < 8192; ++i)
        mono[i] = out[2 * (i + 200)];
    measure(mono, 8192, out_rate, f, &t_db, &w_db, &w_f);
    snprintf(what, sizeof(what), "%u -> %u Hz, tone %.0f Hz: level %.2f dB (input -6.02), anything else %.1f dB down (at %.0f Hz)",
             in_rate, out_rate, f, t_db, -w_db, w_f);
    check(-w_db >= min_down && fabs(t_db + 6.02) <= max_loss && out[2 * 300] == out[2 * 300 + 1], what);
    resample_free(&r);
    free(out);
    free(mono);
}

int main(void)
{
    struct resampler r;
    unsigned i, total = 0;
    short tmp[2 * RS_MAX_OUT];
    /* the count of frames: 48 000 in, 44 100 out, exactly, over a second */
    resample_init(&r, 48000, 44100, 2);
    for (i = 0; i < 48000; ++i)
        total += resample_push(&r, 0, 0, tmp);
    check(total == 44100, "48 kHz to 44.1 kHz: 44100 frames out of 48000");
    resample_free(&r);
    resample_init(&r, 16000, 44100, 1);
    for (total = 0, i = 0; i < 16000; ++i)
        total += resample_push(&r, 0, 0, tmp);
    check(total == 44100, "16 kHz to 44.1 kHz (mono): 44100 frames out of 16000");
    resample_free(&r);
    /* music: flat, nothing folded back */
    tone(48000, 44100, 1000, 85, 0.05);
    tone(48000, 44100, 10000, 85, 0.05);
    tone(48000, 44100, 15000, 85, 0.05);
    tone(48000, 44100, 19000, 80, 0.10);
    /* a tone above the output's half rate: taken away, not folded back into the music */
    {
        struct resampler q;
        short o[2 * RS_MAX_OUT];
        double peak = 0;
        resample_init(&q, 48000, 44100, 2);
        for (i = 0; i < 48000; ++i) {
            const int v = (int)lrint(16384 * sin(2 * M_PI * 23000.0 * i / 48000));
            unsigned k, m = resample_push(&q, v, v, o);
            for (k = 0; k < m; ++k)
                if (i > 1000 && fabs((double)o[2 * k]) > peak)
                    peak = fabs((double)o[2 * k]);
        }
        printf("      23 kHz in, 48 -> 44.1 kHz: peak out %.0f of 16384 (%.1f dB)\n", peak, 20 * log10((peak + 1) / 16384));
        check(20 * log10((peak + 1) / 16384) < -60, "23 kHz (above 22.05 kHz): taken away, not folded back");
        resample_free(&q);
    }
    /* prompts and Siri */
    tone(16000, 44100, 1000, 85, 0.05);
    tone(16000, 44100, 6000, 85, 0.05);
    tone(24000, 44100, 9000, 85, 0.05);
    tone(44100, 44100, 12000, 85, 0.05);
    if (!fails)
        printf("RESAMPLE TEST OK\n");
    return fails ? 1 : 0;
}
