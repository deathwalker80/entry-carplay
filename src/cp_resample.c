/* entry_carplay: sample-rate conversion for the car's outputs (any rate in, any rate out), windowed sinc.
 * SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 DeathWalkeR
 *
 * The EntryEvo's DSP runs at 44.1 kHz (pcm_slave.dirana_slave in /etc/asound.conf), and the factory CARPLAY writes its
 * outputs at 44.1 kHz; the iPhone sends 48 kHz (music), 24 or 16 kHz (prompts, Siri). ALSA's "plug", the only converter
 * on the unit, interpolates linearly: high notes dulled and folded back. Here each output frame is a sum of RS_TAPS input
 * frames weighted by a Kaiser-windowed sinc whose cutoff sits below both Nyquist frequencies, the kernel read from a
 * table of RS_PHASES phases with linear interpolation between two phases. Measured on the PC by
 * tests/resample/test_resample.c (the figures are there). */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "cp.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static double bessel_i0(double x)
{
    double sum = 1.0, term = 1.0, k;
    for (k = 1.0; k < 40.0; k += 1.0) {
        term *= (x / (2.0 * k)) * (x / (2.0 * k));
        sum += term;
        if (term < 1e-12 * sum)
            break;
    }
    return sum;
}

int resample_init(struct resampler* r, unsigned in_rate, unsigned out_rate, unsigned channels)
{
    const double beta = 9.0;   /* the window's side lobes about 90 dB down */
    const double cutoff = 0.95 * 0.5 * (double)(in_rate < out_rate ? in_rate : out_rate) / (double)in_rate;
    const double norm = bessel_i0(beta);
    int p, t;
    memset(r, 0, sizeof(*r));
    if (!in_rate || !out_rate || channels < 1 || channels > 2)
        return -1;
    r->in_rate = in_rate;
    r->out_rate = out_rate;
    r->channels = channels;
    r->kernel = (float*)malloc(sizeof(float) * (RS_PHASES + 1) * RS_TAPS);
    if (!r->kernel)
        return -1;
    /* phase p: the output instant p / RS_PHASES of an input period after frame RS_TAPS / 2 - 1 of the window (frame
     * 0 the oldest): its weight for frame t at x = t - (RS_TAPS / 2 - 1) - p / RS_PHASES input periods */
    for (p = 0; p <= RS_PHASES; ++p) {
        double sum = 0.0;
        for (t = 0; t < RS_TAPS; ++t) {
            const double x = (double)(t - RS_TAPS / 2 + 1) - (double)p / RS_PHASES;   /* in input periods */
            const double w = fabs(x) >= RS_TAPS / 2.0 ? 0.0
                                                       : bessel_i0(beta * sqrt(1.0 - (x / (RS_TAPS / 2.0)) * (x / (RS_TAPS / 2.0)))) / norm;
            const double s = x == 0.0 ? 2.0 * cutoff : sin(2.0 * M_PI * cutoff * x) / (M_PI * x);
            r->kernel[p * RS_TAPS + t] = (float)(s * w);
            sum += s * w;
        }
        for (t = 0; t < RS_TAPS; ++t)   /* unity gain at 0 Hz for every phase */
            r->kernel[p * RS_TAPS + t] = (float)(r->kernel[p * RS_TAPS + t] / sum);
    }
    return 0;
}

void resample_free(struct resampler* r)
{
    free(r->kernel);
    r->kernel = 0;
}

static short sat(float v)
{
    if (v >= 32767.0f)
        return 32767;
    if (v <= -32768.0f)
        return -32768;
    return (short)lrintf(v);
}

/* one input frame (mono: r ignored); output frames written to out (interleaved, the resampler's channels); returns how
 * many (at most RS_MAX_OUT) */
unsigned resample_push(struct resampler* r, int l, int rr, short* out)
{
    unsigned n = 0;
    r->hist[0][r->pos] = (float)l;
    r->hist[1][r->pos] = (float)rr;
    r->hist[0][r->pos + RS_TAPS] = (float)l;   /* mirrored: the window is always one contiguous run */
    r->hist[1][r->pos + RS_TAPS] = (float)rr;
    r->pos = (r->pos + 1) % RS_TAPS;
    /* acc counts in units of 1 / out_rate input periods: an output frame is due while acc < out_rate */
    while (r->acc < r->out_rate) {
        const double frac = (double)r->acc / r->out_rate * RS_PHASES;
        const int ph = (int)frac;
        const float b = (float)(frac - ph), a = 1.0f - b;
        const float* k0 = r->kernel + ph * RS_TAPS;
        const float* k1 = k0 + RS_TAPS;
        const float* h0 = r->hist[0] + r->pos;   /* oldest .. newest */
        const float* h1 = r->hist[1] + r->pos;
        float s0 = 0.0f, s1 = 0.0f;
        int t;
        for (t = 0; t < RS_TAPS; ++t) {
            const float k = a * k0[t] + b * k1[t];
            s0 += k * h0[t];
            s1 += k * h1[t];
        }
        if (r->channels == 2) {
            out[2 * n] = sat(s0);
            out[2 * n + 1] = sat(s1);
        } else
            out[n] = sat(s0);
        if (s0 > 32767.0f || s0 < -32768.0f || s1 > 32767.0f || s1 < -32768.0f)
            ++r->clipped;
        ++n;
        r->acc += r->in_rate;
    }
    r->acc -= r->out_rate;
    return n;
}
