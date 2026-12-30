/* nbt_carplay: CarPlay sound into the car (the NBT's audio manager, A2I).
 * SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Valentin Radu
 * Modified 2026 by DeathWalkeR for the EntryEvo (Linux): RAM files under /tmp/entry-cp instead of /fs/ram3.
 *
 * Streams (SETUP): 100 main (audioType media, default, alert, telephony, speechRecognition), 101 alternate (navigation
 * prompts). Each is RTP over UDP: a 12-byte header, the payload sealed with ChaCha20-Poly1305 (AAD = header bytes
 * 4..11, nonce = 4 zero bytes + the packet's last 8 bytes), big-endian LPCM. Here: decrypted, converted to 48 kHz
 * stereo and queued as "media" (100 / media) or "prompt" (everything else).
 * Outputs, as Android Auto's (aa_media_out): media and, while the car's source is ours (f6), the prompts on the main
 * output (input_stereo_1, music ducked under them); while another source plays, the prompts go to the prompt output
 * (input_stereo_3) over connection b8, which nbt_knob builds while /tmp/entry-cp/nbt-aa-prompt exists and reports with
 * /tmp/entry-cp/nbt-aa-prompt-ready. --audio-dump DIR: each stream also as a WAV file as it came (before conversion).
 * EntryEvo (modified 2026 by DeathWalkeR): --alsa-out PCM, the mix (prompts in the music, ducked) to the car's own ALSA
 * output (cp_alsa_evo.c), opened while there is sound; --audio-level PCM, a capture's level in the log.
 * EntryEvo, the car's own rate: the streams converted to 44.1 kHz (the DSP's rate, the factory CARPLAY's) by
 * cp_resample.c instead of the linear interpolation, so that ALSA's plug converts nothing.
 * EntryEvo, --car-audio: CarPlay's sound on the car's routing as the factory CARPLAY plays it (cp_source_evo.c): the
 * music on --alsa-out (entertainment) under 0x315, asked at its first sound and kept until the session ends; the prompts
 * (the alternate stream, and the main stream's other types but Siri) on carplay_alt under 0x31A, Siri
 * (speechRecognition) on tts under 0x319, each asked when it starts to sound and given back 1.5 s after its last sound.
 * Nothing is written to an output whose route the car has not granted: music that comes meanwhile is dropped (not
 * played late), a prompt waits up to 4 s, then goes into the music's output as before. Without the car's routing (the
 * source not registered), everything as before.
 */
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "cp.h"
#include "cp_a2i.h"
#include "cp_bplist.h"
#include "cp_crypto.h"

#define RATE 48000
#define CAR_RATE 44100          /* the EntryEvo's DSP */
#define LOUD 16                 /* a sample above this is sound (the iPhone sends silence between prompts) */
#define TAIL_MS 1500            /* a route kept after its last sound */
#define DUCK_HOLD_MS 1000       /* a prompt keeps the music down this long after its last sound (the pauses of speech) */
#define MIC_FREE_MS 200         /* Siri's route given back this soon when the microphone is waiting for it */
#define PROMPT_WAIT_MS 4000     /* a prompt waits so long for its route, then goes into the music's output */
#define SOURCE_FILE "/tmp/entry-cp/nbt-aa-source"
#define PROMPT_REQUEST "/tmp/entry-cp/nbt-aa-prompt"
#define PROMPT_READY "/tmp/entry-cp/nbt-aa-prompt-ready"

int a2i_load(struct a2i* a)
{
    void* lib = dlopen("/opt/sys/lib/liba2i_client.so", RTLD_NOW);
    if (!lib)
        lib = dlopen("liba2i_client.so", RTLD_NOW);
    if (!lib)
        return -1;
    a->open = (int (*)(void**, const struct a2i_config*))dlsym(lib, "A2I_Client_Open");
    a->close = (int (*)(void**))dlsym(lib, "A2I_Client_Close");
    a->start = (int (*)(void*))dlsym(lib, "A2I_Client_Start");
    a->stop = (int (*)(void*))dlsym(lib, "A2I_Client_Stop");
    a->notification = (int (*)(void*))dlsym(lib, "A2I_Client_GetNotification");
    a->buffer = (int (*)(void*, void**, size_t*))dlsym(lib, "A2I_Client_GetBuffer");
    a->write = (int (*)(void*, const void*, size_t, uint32_t))dlsym(lib, "A2I_Client_Out_Write");
    a->error = (const char* (*)(int))dlsym(lib, "A2I_Client_GetErrorDescription");
    return a->open && a->close && a->notification && a->buffer && a->write && a->start && a->stop ? 0 : -1;
}

/* ---- queues: 48 kHz stereo frames ---- */

struct queue {
    const char* name;
    short* buf;
    unsigned cap, rd, count, reserve;
    int waiting;
    unsigned long long in, out, dry, dropped;
    long long last_in, last_loud;
};

enum { Q_MEDIA, Q_PROMPT, Q_SPEECH, Q_N };
static unsigned g_qrate = RATE;   /* the queues' rate: CAR_RATE on the EntryEvo's ALSA */
static int g_car;                 /* --car-audio and the source registered: the car's routing */
static volatile int g_own[Q_N];   /* the queue goes to an output of its own (its route asked or held): not mixed */
static struct queue g_q[Q_N];
static pthread_mutex_t g_m = PTHREAD_MUTEX_INITIALIZER;

static void q_init(struct queue* q, const char* name, unsigned cap, unsigned reserve)
{
    q->name = name;
    q->buf = (short*)calloc(cap * 2, sizeof(short));
    q->cap = q->buf ? cap : 0;
    q->reserve = reserve;
    q->waiting = 1;
}

static void q_push(struct queue* q, int l, int r)
{
    if (!q->cap)
        return;
    if (l > LOUD || l < -LOUD || r > LOUD || r < -LOUD)
        q->last_loud = ms_now();
    if (q->count == q->cap) {   /* full: the oldest goes */
        q->rd = (q->rd + 1) % q->cap;
        --q->count;
        ++q->dropped;
    }
    {
        const unsigned w = (q->rd + q->count) % q->cap;
        q->buf[2 * w] = (short)l;
        q->buf[2 * w + 1] = (short)r;
    }
    ++q->count;
    ++q->in;
}

/* the oldest frames dropped, keep left (music not to be played late) */
static void q_trim(struct queue* q, unsigned keep)
{
    if (q->count > keep) {
        const unsigned n = q->count - keep;
        q->rd = (q->rd + n) % q->cap;
        q->count = keep;
        q->dropped += n;
    }
}

static int q_take(struct queue* q, int* l, int* r)
{
    if (q->waiting) {
        if (q->count < q->reserve)
            return 0;
        q->waiting = 0;
    }
    if (!q->count) {
        q->waiting = 1;
        ++q->dry;
        return 0;
    }
    *l = q->buf[2 * q->rd];
    *r = q->buf[2 * q->rd + 1];
    q->rd = (q->rd + 1) % q->cap;
    --q->count;
    ++q->out;
    return 1;
}

/* ---- streams ---- */

struct stream {
    int on, type, queue, rate, channels;
    char audio_type[32];
    unsigned long long format, connection;
    unsigned char key[32];
    int data, control;
    unsigned short data_port, control_port;
    pthread_t thread;
    volatile int closing;
    /* resampling */
    int prev_l, prev_r;
    unsigned pos;
    /* feedback */
    int started;
    unsigned first_sample;
    long long origin_ms;
    unsigned long long packets, bad, lost;   /* lost: gaps in the RTP sequence numbers (heard as short drop-outs) */
    unsigned seq;
    FILE* wav;
    unsigned wav_bytes;
    struct resampler rs;   /* to g_qrate (EntryEvo) */
    int rs_on;
};

static struct stream g_s[3];   /* types 100, 101, 102 */

int audio_rate(unsigned long long format, int* channels)
{
    static const int rates[5] = {8000, 16000, 24000, 32000, 44100};
    int bit;
    for (bit = 2; bit < 16; ++bit)
        if (format >> bit & 1)
            break;
    if (bit <= 11) {
        *channels = bit % 2 ? 2 : 1;
        return rates[(bit - 2) / 2];
    }
    if (bit == 14 || bit == 15) {
        *channels = bit == 15 ? 2 : 1;
        return 48000;
    }
    *channels = 0;
    return 0;   /* AAC, Opus, ...: not taken */
}

static void wav_header(FILE* f, int rate, int channels, unsigned bytes)
{
    unsigned char h[44];
    memcpy(h, "RIFF", 4);
    put32le(h + 4, 36 + bytes);
    memcpy(h + 8, "WAVEfmt ", 8);
    put32le(h + 16, 16);
    put16le(h + 20, 1);
    put16le(h + 22, (unsigned)channels);
    put32le(h + 24, (unsigned)rate);
    put32le(h + 28, (unsigned)(rate * channels * 2));
    put16le(h + 32, (unsigned)channels * 2);
    put16le(h + 34, 16);
    memcpy(h + 36, "data", 4);
    put32le(h + 40, bytes);
    fseek(f, 0, SEEK_SET);
    fwrite(h, 1, 44, f);
    fseek(f, 0, SEEK_END);
}

/* one frame at the stream's rate in: 48 kHz frames out (linear interpolation) */
static void resample(struct stream* s, struct queue* q, int l, int r)
{
    while (s->pos < RATE) {
        const int ol = s->prev_l + (int)((long long)(l - s->prev_l) * s->pos / RATE);
        const int orr = s->prev_r + (int)((long long)(r - s->prev_r) * s->pos / RATE);
        q_push(q, ol, orr);
        s->pos += (unsigned)s->rate;
    }
    s->pos -= RATE;
    s->prev_l = l;
    s->prev_r = r;
}

static void* stream_thread(void* arg)
{
    struct stream* s = (struct stream*)arg;
    unsigned char p[4096], pcm[4096], nonce[12];
    struct net_addr from;
    long long last_log = ms_now();
    while (!s->closing && !g_stop) {
        const int n = net_recvfrom(s->data, p, sizeof(p), 500, &from);
        unsigned m, i, frames;
        if (n == -2)
            continue;
        if (n < 0)
            break;
        if (n < 12 + 16 + 8)
            continue;
        memset(nonce, 0, 4);
        memcpy(nonce + 4, p + n - 8, 8);
        m = (unsigned)n - 12 - 8;
        if (aead_open(s->key, nonce, p + 4, 8, p + 12, m, pcm)) {
            if (!s->bad++)
                say("audio %d: packet not authentic", s->type);
            continue;
        }
        m -= 16;
        if (s->packets && get16(p + 2) != ((s->seq + 1) & 0xffff))
            s->lost += (get16(p + 2) - s->seq - 1) & 0xffff;
        s->seq = get16(p + 2);
        ++s->packets;
        if (!s->started) {
            s->started = 1;
            s->first_sample = get32(p + 4);
            s->origin_ms = ms_now();
            say("audio %d (%s): first packet, %u Hz %u channel(s), %u bytes", s->type, s->audio_type, s->rate,
                s->channels, m);
        }
        for (i = 0; i + 1 < m; i += 2) {   /* big-endian samples */
            const unsigned char t = pcm[i];
            pcm[i] = pcm[i + 1];
            pcm[i + 1] = t;
        }
        if (s->wav) {
            fwrite(pcm, 1, m & ~1u, s->wav);
            s->wav_bytes += m & ~1u;
        }
        frames = m / (2u * (unsigned)s->channels);
        pthread_mutex_lock(&g_m);
        for (i = 0; i < frames; ++i) {
            const short* f = (const short*)(pcm + i * 2 * s->channels);
            if (s->rs_on) {
                short o[2 * RS_MAX_OUT];
                unsigned k, n = resample_push(&s->rs, f[0], s->channels > 1 ? f[1] : f[0], o);
                for (k = 0; k < n; ++k)
                    q_push(&g_q[s->queue], o[2 * k], o[2 * k + 1]);
            } else
                resample(s, &g_q[s->queue], f[0], s->channels > 1 ? f[1] : f[0]);
        }
        g_q[s->queue].last_in = ms_now();
        pthread_mutex_unlock(&g_m);
        if (ms_now() - last_log > 30000) {
            last_log = ms_now();
            say("audio %d: %llu packets, %llu not authentic, %llu lost", s->type, s->packets, s->bad, s->lost);
        }
    }
    return 0;
}

int audio_stream_open(int type, const char* audio_type, unsigned long long format, unsigned long long connection,
                      const unsigned char key[32], unsigned short* data_port, unsigned short* control_port)
{
    struct stream* s;
    if (type < 100 || type > 102)
        return -1;
    audio_stream_close(type);
    s = &g_s[type - 100];
    memset(s, 0, sizeof(*s));
    s->type = type;
    snprintf(s->audio_type, sizeof(s->audio_type), "%s", audio_type);
    s->format = format;
    s->connection = connection;
    s->rate = audio_rate(format, &s->channels);
    if (!s->rate) {
        say("audio %d (%s): format 0x%llx not taken (not LPCM)", type, audio_type, format);
        return -1;
    }
    s->queue = type == 100 && !strcmp(audio_type, "media") ? Q_MEDIA
               : g_opt.car_audio && type == 100 && !strcmp(audio_type, "speechRecognition") ? Q_SPEECH
                                                                                              : Q_PROMPT;
    if (g_opt.alsa_out && g_opt.alsa_out[0]) {   /* EntryEvo: to the car's 44.1 kHz with the windowed sinc */
        if (resample_init(&s->rs, (unsigned)s->rate, g_qrate, 2)) {
            say("audio %d (%s): no memory for the rate converter", type, audio_type);
            return -1;
        }
        s->rs_on = 1;
    }
    memcpy(s->key, key, 32);
    s->data = net_udp(0, &s->data_port);
    s->control = net_udp(0, &s->control_port);
    if (s->data < 0 || s->control < 0) {
        net_close(s->data);
        net_close(s->control);
        return -1;
    }
    if (g_opt.audio_dump) {
        char path[300];
        snprintf(path, sizeof(path), "%s/carplay-%d-%s-%lld.wav", g_opt.audio_dump, type, audio_type, ms_now());
        s->wav = fopen(path, "wb");
        if (s->wav)
            wav_header(s->wav, s->rate, s->channels, 0);
    }
    if (pthread_create(&s->thread, 0, stream_thread, s)) {
        net_close(s->data);
        net_close(s->control);
        if (s->rs_on)
            resample_free(&s->rs);
        s->rs_on = 0;
        return -1;
    }
    s->on = 1;
    *data_port = s->data_port;
    *control_port = s->control_port;
    say("audio %d (%s): %u Hz, %u channel(s) -> %s%s, ports %u / %u", type, audio_type, s->rate, s->channels,
        s->queue == Q_MEDIA ? "media" : s->queue == Q_SPEECH ? "Siri" : "prompts",
        s->rs_on ? " at 44.1 kHz (windowed sinc)" : "", s->data_port, s->control_port);
    return 0;
}

void audio_stream_close(int type)
{
    int i;
    for (i = 0; i < 3; ++i) {
        struct stream* s = &g_s[i];
        if (!s->on || (type >= 0 && s->type != type))
            continue;
        s->closing = 1;
        pthread_join(s->thread, 0);
        net_close(s->data);
        net_close(s->control);
        if (s->wav) {
            wav_header(s->wav, s->rate, s->channels, s->wav_bytes);
            fclose(s->wav);
        }
        say("audio %d (%s): closed after %llu packets%s", s->type, s->audio_type, s->packets,
            s->rs_on && s->rs.clipped ? " (some samples clipped by the conversion: a loud recording's peaks)" : "");
        if (s->rs_on)
            resample_free(&s->rs);
        s->rs_on = 0;
        pthread_mutex_lock(&g_m);
        if (g_q[s->queue].count)
            g_q[s->queue].waiting = 0;   /* the rest plays even if shorter than the reserve */
        pthread_mutex_unlock(&g_m);
        s->on = 0;
    }
}

void audio_feedback(struct bp* streams, unsigned long long ntp)
{
    int i;
    for (i = 0; i < 3; ++i) {
        const struct stream* s = &g_s[i];
        struct bp* e;
        if (!s->on)
            continue;
        e = bp_add(streams, bp_dict());
        bp_set(e, "type", bp_int(s->type));
        bp_set(e, "sampleRate", bp_int(s->rate));
        if (s->started) {
            const long long elapsed = ms_now() - s->origin_ms;
            bp_set(e, "streamConnectionID", bp_uint(s->connection));
            bp_set(e, "timestamp", bp_uint(ntp));
            bp_set(e, "timestampRawNs", bp_int(ms_now() * 1000000LL));
            bp_set(e, "sampleTime", bp_uint((s->first_sample + (unsigned long long)elapsed * (unsigned)s->rate / 1000) &
                                            0xffffffffULL));
        }
    }
}

/* ---- the outputs ---- */

struct out {
    const char* name;
    char endpoint[48];
    void* h;
    unsigned primed;
    long long last_write, package_ms;
};

static struct a2i g_a2i;
static struct out g_main = {"main", "", 0, 0, 0, 0}, g_prompt = {"prompt", "", 0, 0, 0, 0};
static pthread_t g_main_thread, g_prompt_thread;
static int g_running, g_prompt_on;
static volatile int g_audio_stop;
static int g_elsewhere, g_ready;   /* prompts to the prompt output / b8 is built; under g_m */
static double g_duck = 1.0;
static unsigned g_duck_hold;   /* frames the music stays down after the last sound of a prompt mixed into it */

static int out_open(struct out* o)
{
    struct a2i_config c;
    int r;
    memset(&c, 0, sizeof(c));
    c.magic = 0x02000000;
    c.direction = 0;
    c.one = 1;
    c.buffers = 3;
    c.buffer_bytes = 4096;
    c.channels = 2;
    c.bytes_per_sample = 2;
    c.rate = RATE;
    c.endpoint = o->endpoint;
    c.interleaved = 1;
    c.cookie = 0x05555555;
    c.timeout_ms = 2000;
    o->h = 0;
    o->primed = 0;
    o->last_write = 0;
    r = g_a2i.open(&o->h, &c);
    if (r || !o->h) {
        say("audio: %s output %s: open failed (%d %s)", o->name, o->endpoint, r, g_a2i.error ? g_a2i.error(r) : "");
        o->h = 0;
        return -1;
    }
    o->package_ms = 4096 / 4 * 1000 / RATE;
    say("audio: %s output %s open", o->name, o->endpoint);
    return 0;
}

static void out_close(struct out* o)
{
    if (o->h) {
        g_a2i.close(&o->h);
        o->h = 0;
        say("audio: %s output closed", o->name);
    }
}

static void clamp(int* v)
{
    if (*v > 32767)
        *v = 32767;
    else if (*v < -32768)
        *v = -32768;
}

static void mix_main(short* o, unsigned frames)
{
    unsigned i;
    pthread_mutex_lock(&g_m);
    /* only a prompt with sound in it lowers the music: the iPhone's Phone app opens the prompt stream while it is on the
     * screen, and sends silence (from nbt_carplay, commit 403e9ad) */
    const int heard = g_q[Q_PROMPT].last_loud && ms_now() - g_q[Q_PROMPT].last_loud < DUCK_HOLD_MS;   /* on its own output */
    for (i = 0; i < frames; ++i) {
        int ml = 0, mr = 0, pl = 0, pr = 0, sl = 0, sr = 0, l, r;
        const int m = q_take(&g_q[Q_MEDIA], &ml, &mr);
        const int p = !g_elsewhere && !g_own[Q_PROMPT] && q_take(&g_q[Q_PROMPT], &pl, &pr);
        const int sp = !g_own[Q_SPEECH] && q_take(&g_q[Q_SPEECH], &sl, &sr);
        /* the music ducked under a prompt or Siri, wherever these play (their own outputs too) */
        /* mixed in here: what is played counts, not when it came in (it may have waited for its route) */
        if (p && (pl > LOUD || pl < -LOUD || pr > LOUD || pr < -LOUD))
            g_duck_hold = g_qrate * DUCK_HOLD_MS / 1000;
        else if (g_duck_hold)
            --g_duck_hold;
        const int over = (p && g_duck_hold) || (heard && g_own[Q_PROMPT] && g_q[Q_PROMPT].count) || sp
                         || (g_own[Q_SPEECH] && g_q[Q_SPEECH].count);
        if (over && g_duck > 0.25)
            g_duck -= 1.0 / 2400;
        else if (!over && g_duck < 1.0)
            g_duck += 1.0 / 24000;
        l = (m ? (int)(ml * g_duck) : 0) + pl + sl;
        r = (m ? (int)(mr * g_duck) : 0) + pr + sr;
        clamp(&l);
        clamp(&r);
        o[2 * i] = (short)l;
        o[2 * i + 1] = (short)r;
    }
    pthread_mutex_unlock(&g_m);
}

static void mix_prompt(short* o, unsigned frames)
{
    unsigned i;
    pthread_mutex_lock(&g_m);
    for (i = 0; i < frames; ++i) {
        int l = 0, r = 0;
        if (g_elsewhere && g_ready)
            q_take(&g_q[Q_PROMPT], &l, &r);
        o[2 * i] = (short)l;
        o[2 * i + 1] = (short)r;
    }
    pthread_mutex_unlock(&g_m);
}

/* one buffer: wait until the input wants it, fill, hand it over; 0 = nothing done */
static int pump(struct out* o, void (*fill)(short*, unsigned))
{
    void* b = 0;
    size_t size = 0;
    int r;
    if (o->primed >= 2) {
        const long long due = o->last_write + o->package_ms - 2, now = ms_now();
        if (due - now > 1) {
            sleep_ms((unsigned)(due - now));
            return 0;
        }
        if (g_a2i.notification(o->h) != 0) {
            sleep_ms(1);
            return 0;
        }
    }
    r = g_a2i.buffer(o->h, &b, &size);
    if (r || !b || !size) {
        sleep_ms(2);
        return 0;
    }
    fill((short*)b, (unsigned)(size / 4));
    r = g_a2i.write(o->h, b, size, 0);
    if (r) {
        say("audio: %s output: write failed (%d)", o->name, r);
        sleep_ms(20);
        return 0;
    }
    ++o->primed;
    o->last_write = ms_now();
    return 1;
}

static void raise_priority(void)
{
    struct sched_param p;
    int policy;
    pthread_getschedparam(pthread_self(), &policy, &p);
    p.sched_priority = 21;   /* above the normal applications, as aa_media_out */
    pthread_setschedparam(pthread_self(), SCHED_RR, &p);
}

/* This project's sound path instead of the A2I input (NBT_AA_AUDIO_FIFO, set by native_service): the FIFO that the
 * service's sound program reads (nbt_aa_wms = "iPod over Bluetooth", or nbt_a2i_play), 48 kHz stereo as for Android
 * Auto. Frames go out as they come and nothing while the iPhone is silent; what the reader does not take is dropped,
 * as oneplus_native does. One write stays below PIPE_BUF, so it is taken whole or not at all. */
static const char* g_fifo_path;
static int g_fifo = -1;

static void fifo_pump(void)
{
    static short b[2 * 960];
    unsigned n;
    pthread_mutex_lock(&g_m);
    n = g_q[Q_MEDIA].count > g_q[Q_PROMPT].count ? g_q[Q_MEDIA].count : g_q[Q_PROMPT].count;
    pthread_mutex_unlock(&g_m);
    if (!n) {
        sleep_ms(5);
        return;
    }
    if (n > 960)
        n = 960;
    mix_main(b, n);
    if (g_fifo < 0)
        g_fifo = open(g_fifo_path, O_WRONLY | O_NONBLOCK);   /* fails while nobody reads */
    if (g_fifo >= 0 && write(g_fifo, b, n * 4) < 0 && errno != EAGAIN) {
        close(g_fifo);
        g_fifo = -1;
    }
}

/* EntryEvo (--alsa-out): the mix to the car's ALSA output, opened while there is sound and closed 1.5 s after the
 * last (the car's own player writes to the same DSP channels when it plays: dshare keeps them to one writer) */
static struct alsa_out g_alsa_o;
static int g_alsa;

/* The car muted (the audio knob) while CarPlay's music sounds: the iPhone paused, as iDrive pauses its own Bluetooth
 * music, and played again once the sound is back, only when the mute is what paused it. The music going on after the
 * pause key, or sounding again while muted (the driver's play), a call or another source: left as it is.
 * Returns the media key to send: 127 pause, 126 play, 0 none. Under g_m */
#define MUTE_HELD_MS 2000     /* 0x315 held this long: a car muted before the music came is left alone */
#define MUTE_ANSWER_MS 3000   /* the music silent this soon after the pause key, else it was not paused */

static int mute_key(long long now)
{
    static long long held_at, sent_at;
    static int was_muted, paused;   /* paused: 1 the key sent, 2 the music went silent */
    const long long loud = g_q[Q_MEDIA].last_loud;
    const int muted = source_muted();
    const int edge = muted && !was_muted;
    was_muted = muted;
    if (!source_held(0) || airplay_in_call()) {
        held_at = 0;
        paused = 0;
        return 0;
    }
    if (!held_at)
        held_at = now;
    if (!muted) {
        if (!paused)
            return 0;
        paused = 0;
        return 126;
    }
    if (edge && !paused && now - held_at >= MUTE_HELD_MS && loud && now - loud < 1000) {
        paused = 1;
        sent_at = now;
        return 127;
    }
    if (paused == 1) {
        if (now - loud > 500)
            paused = 2;
        else if (now - sent_at > MUTE_ANSWER_MS)
            paused = 0;
    } else if (paused == 2 && now - loud < 300) {
        paused = 0;
    }
    return 0;
}

static void alsa_pump(void)
{
    static short b[2 * RATE / 100];   /* 10 ms */
    const long long now = ms_now();
    const unsigned frames = g_qrate / 100;
    long long last;
    int pending, key = 0;
    pthread_mutex_lock(&g_m);
    pending = g_q[Q_MEDIA].count || (!g_own[Q_PROMPT] && g_q[Q_PROMPT].count) || (!g_own[Q_SPEECH] && g_q[Q_SPEECH].count);
    last = g_q[Q_MEDIA].last_in > g_q[Q_PROMPT].last_in ? g_q[Q_MEDIA].last_in : g_q[Q_PROMPT].last_in;
    if (g_q[Q_SPEECH].last_in > last)
        last = g_q[Q_SPEECH].last_in;
    if (g_car) {
        /* the music's first sound asks 0x315, kept until the session ends (as CARPLAY: paused music keeps it); taken
         * by another source the driver picked: the iPhone told once, and asked again when the music sounds anew after
         * 2 s of silence (the driver pressed play in CarPlay) */
        static int wanted, told, said_refused, had;
        static long long refused_at;
        const int sounds = g_q[Q_MEDIA].last_loud && now - g_q[Q_MEDIA].last_loud < 300;
        /* a prompt or Siri whose own route the car refused or did not grant goes into the music's output: it asks
         * 0x315 too (Siri's 0x319 refused in zukica's X1 F48: with no music before, Siri was not heard) */
        const int fallback = (!g_own[Q_PROMPT] && g_q[Q_PROMPT].last_loud && now - g_q[Q_PROMPT].last_loud < 300)
                             || (!g_own[Q_SPEECH] && g_q[Q_SPEECH].last_loud && now - g_q[Q_SPEECH].last_loud < 300);
        if (!wanted && (sounds || fallback)) {
            wanted = 1;
            told = 0;
            said_refused = 0;
            had = 0;
            source_want(0, 1);
            say("audio: %s: the car's route asked (0x315)", sounds ? "the music sounds" : "a prompt or Siri without its own route");
        }
        if (wanted && source_held(0))
            had = 1;
        if (wanted && !said_refused && source_refused(0)) {
            said_refused = 1;
            refused_at = now;
            say("audio: the car did not give 0x315: CarPlay's music is not on the speakers this time");
            if (had)   /* it was there and is gone (ignition off): the iPhone pauses, and play asks again */
                airplay_audio_taken();
        }
        /* refused: asked again when the music sounds anew after 2 s of silence, as when another source took it */
        if (wanted && said_refused && !sounds && !fallback && now - refused_at > 2000
            && now - g_q[Q_MEDIA].last_loud > 2000) {
            wanted = 0;
            source_want(0, 0);
        }
        if (wanted && source_taken(0)) {
            if (!told) {
                told = 1;
                airplay_audio_taken();
            }
            if (g_q[Q_MEDIA].last_loud && now - g_q[Q_MEDIA].last_loud > 2000) {
                wanted = 0;   /* silent since: the next sound asks again */
                source_want(0, 0);
            }
        }
        if (!source_held(0)) {   /* not on the speakers: nothing written, the music not kept to be played late */
            /* a prompt or Siri waiting for 0x315 just asked (granted in about a second): kept, not cut at its start */
            const int asking = wanted && !source_refused(0) && !source_taken(0);
            q_trim(&g_q[Q_MEDIA], g_q[Q_MEDIA].reserve);
            if (!g_own[Q_PROMPT] && !asking)
                q_trim(&g_q[Q_PROMPT], 0);
            if (!g_own[Q_SPEECH] && !asking)
                q_trim(&g_q[Q_SPEECH], 0);
            pending = 0;
        }
        if (g_audio_stop)
            wanted = 0;
        key = mute_key(now);
    }
    pthread_mutex_unlock(&g_m);
    if (key) {
        char l[16];
        say("audio: the car %s: %s to the iPhone", key == 127 ? "muted" : "unmuted", key == 127 ? "pause" : "play");
        snprintf(l, sizeof(l), "K %d 1", key);
        input_line(l);
    }
    if (g_car && !source_held(0)) {
        if (g_alsa_o.pcm)
            alsa_out_close(&g_alsa_o);
        sleep_ms(10);
        return;
    }
    if (!g_alsa_o.pcm) {
        if (!pending || alsa_out_open(&g_alsa_o)) {
            sleep_ms(pending ? 20 : 5);
            return;
        }
    } else if (!pending && now - last > 1500) {
        alsa_out_close(&g_alsa_o);
        return;
    }
    mix_main(b, frames);
    alsa_out_write(&g_alsa_o, b, frames);   /* paced by the output's room */
}

/* EntryEvo, --car-audio: the prompts (carplay_alt, 0x31A) and Siri (tts, 0x319) on outputs of their own, mono */
struct route_out {
    int queue, route;
    const char* pcm;
    pthread_t thread;
    int on;
};
static struct route_out g_ro[2] = {{Q_PROMPT, 1, "carplay_alt", 0, 0}, {Q_SPEECH, 2, "tts", 0, 0}};

static void* route_thread(void* arg)
{
    struct route_out* ro = (struct route_out*)arg;
    struct queue* q = &g_q[ro->queue];
    struct alsa_out o;
    static const char* const what[3] = {"music", "prompt", "Siri"};
    long long asked_at = 0, last_sound = 0;
    int wanted = 0, gave_up = 0;
    short mono[RATE / 100];
    const unsigned frames = g_qrate / 100;
    alsa_out_init(&o, ro->pcm, g_qrate, 1);
    raise_priority();
    while (!g_audio_stop) {
        const long long now = ms_now();
        int sounds, active;
        pthread_mutex_lock(&g_m);
        sounds = q->last_loud && now - q->last_loud < 300;
        pthread_mutex_unlock(&g_m);
        if (sounds)
            last_sound = now;
        active = last_sound && now - last_sound < TAIL_MS;
        /* the car's microphone stays busy while Siri's route (0x319) is in its table: asked back, the iPhone opens the
         * microphone at once, so the route goes as soon as the voice has been played (idea: Jiraiya43's Android Auto) */
        if (ro->queue == Q_SPEECH && active && g_mic_busy && now - last_sound > MIC_FREE_MS) {
            pthread_mutex_lock(&g_m);
            active = q->count != 0;
            pthread_mutex_unlock(&g_m);
        }
        if (active && !wanted) {
            wanted = 1;
            gave_up = 0;
            asked_at = now;
            g_own[ro->queue] = 1;
            source_want(ro->route, 1);
        }
        if (wanted && !gave_up && !source_held(ro->route) && (source_refused(ro->route) || now - asked_at > PROMPT_WAIT_MS)) {
            gave_up = 1;
            g_own[ro->queue] = 0;   /* into the music's output, as before */
            if (source_refused(ro->route))
                say("audio: %s: the car refused its route (or it is not in this car): into the music's output", what[ro->route]);
            else
                say("audio: %s: the car's route not granted in %d ms: into the music's output", what[ro->route], PROMPT_WAIT_MS);
        }
        if (wanted && !active) {
            if (o.pcm)
                alsa_out_close(&o);
            source_want(ro->route, 0);
            g_own[ro->queue] = 0;
            wanted = 0;
            gave_up = 0;
            last_sound = 0;
            continue;
        }
        if (wanted && !gave_up && source_held(ro->route)) {
            unsigned i;
            if (!o.pcm && alsa_out_open(&o)) {
                sleep_ms(20);
                continue;
            }
            pthread_mutex_lock(&g_m);
            for (i = 0; i < frames; ++i) {
                int l = 0, r = 0;
                q_take(q, &l, &r);   /* silence when it runs dry: the output keeps its pace */
                mono[i] = (short)((l + r) / 2);
            }
            pthread_mutex_unlock(&g_m);
            alsa_out_write(&o, mono, frames);   /* paced by the output's room */
            continue;
        }
        sleep_ms(10);
    }
    if (o.pcm)
        alsa_out_close(&o);
    if (wanted)
        source_want(ro->route, 0);
    g_own[ro->queue] = 0;
    return 0;
}

static void* main_thread(void* arg)
{
    long long next = ms_now() + 30000;
    (void)arg;
    raise_priority();
    while (!g_audio_stop) {
        if (g_fifo_path)
            fifo_pump();
        else if (g_alsa)
            alsa_pump();
        else
            pump(&g_main, mix_main);
        if (ms_now() >= next) {
            int i;
            next = ms_now() + 30000;
            pthread_mutex_lock(&g_m);
            for (i = 0; i < Q_N; ++i)
                if (g_q[i].in)
                    say("audio: %s: in %llu out %llu queued %u dry %llu dropped %llu frames", g_q[i].name,
                        g_q[i].in, g_q[i].out, g_q[i].count, g_q[i].dry, g_q[i].dropped);
            pthread_mutex_unlock(&g_m);
        }
    }
    return 0;
}

/* the car's main source from nbt_knob: -1 unknown, -2 none */
static int car_source(void)
{
    char b[16];
    const int n = file_read(SOURCE_FILE, b, sizeof(b) - 1);
    if (n <= 0)
        return -1;
    b[n] = 0;
    if (!strncmp(b, "none", 4))
        return -2;
    return (int)strtoul(b, 0, 16);
}

static void* prompt_thread(void* arg)
{
    int requested = 0, gave_up = 0;
    long long requested_at = 0, last_prompt = 0, next = 0;
    (void)arg;
    raise_priority();
    while (!g_audio_stop) {
        const long long now = ms_now();
        if (now >= next) {
            const int src = car_source();
            const int ours = src == -1 || src == (int)g_opt.aux_source;
            int pending, want;
            next = now + 50;
            pthread_mutex_lock(&g_m);
            pending = g_q[Q_PROMPT].count || now - g_q[Q_PROMPT].last_in < 300;
            if (pending)
                last_prompt = now;
            if (!pending && !requested && now - last_prompt >= 800) {
                g_elsewhere = !ours;   /* decided between prompts only */
                gave_up = 0;
            }
            want = g_elsewhere && !gave_up && (pending || now - last_prompt < 800);
            pthread_mutex_unlock(&g_m);
            if (want && !requested) {
                flag_set(PROMPT_REQUEST, 0);
                requested = 1;
                requested_at = now;
                say("audio: prompt while source %02x plays: b8 requested", src < 0 ? 0xff : src);
                if (!g_prompt.h)
                    out_open(&g_prompt);
            }
            if (requested) {
                const int ready = access(PROMPT_READY, F_OK) == 0;
                pthread_mutex_lock(&g_m);
                if (ready && !g_ready)
                    say("audio: b8 built after %lld ms", now - requested_at);
                g_ready = ready && g_prompt.h;
                if (!ready && now - requested_at > 2500 && !gave_up) {
                    gave_up = 1;
                    g_elsewhere = 0;
                    say("audio: b8 not built within 2.5 s: prompts on the main output");
                }
                pthread_mutex_unlock(&g_m);
            }
            if (requested && !want) {
                flag_clear(PROMPT_REQUEST);
                requested = 0;
                pthread_mutex_lock(&g_m);
                g_ready = 0;
                pthread_mutex_unlock(&g_m);
                out_close(&g_prompt);
                say("audio: prompt over, b8 released");
            }
        }
        if (g_prompt.h)
            pump(&g_prompt, mix_prompt);
        else
            sleep_ms(20);
    }
    if (requested)
        flag_clear(PROMPT_REQUEST);
    out_close(&g_prompt);
    return 0;
}

int audio_start(void)
{
    if (g_running)
        return 0;
    g_fifo_path = getenv("NBT_AA_AUDIO_FIFO");
    if (g_fifo_path) {   /* no reserve: the reader of the FIFO buffers; prompts are mixed in (g_elsewhere stays 0) */
        q_init(&g_q[Q_MEDIA], "media", RATE * 2, 0);
        q_init(&g_q[Q_PROMPT], "prompts", RATE * 3, 0);
        say("audio: main output into %s (the service's sound program)", g_fifo_path);
        g_audio_stop = 0;
        if (pthread_create(&g_main_thread, 0, main_thread, 0))
            return -1;
        g_running = 1;
        return 0;
    }
    if (g_opt.alsa_out && g_opt.alsa_out[0]) {   /* EntryEvo: the prompts mixed into the one output, music ducked */
        int i;
        g_qrate = CAR_RATE;
        q_init(&g_q[Q_MEDIA], "media", g_qrate * 2, g_qrate / 10);
        q_init(&g_q[Q_PROMPT], "prompts", g_qrate * 3, g_qrate / 20);
        q_init(&g_q[Q_SPEECH], "Siri", g_qrate * 3, g_qrate / 20);
        level_start(g_opt.audio_level);
        if (alsa_load())
            return -1;
        alsa_out_init(&g_alsa_o, g_opt.alsa_out, g_qrate, 2);
        g_car = g_opt.car_audio && !car_audio_start();
        say("audio: main output: ALSA %s at %u Hz (opened while there is sound)%s", g_opt.alsa_out, g_qrate,
            g_car ? "; the car's routing as the factory CARPLAY: music 0x315, prompts 0x31A on carplay_alt, Siri 0x319 on tts"
                  : "");
        g_alsa = 1;
        g_audio_stop = 0;
        if (pthread_create(&g_main_thread, 0, main_thread, 0)) {
            g_alsa = 0;
            if (g_car)
                car_audio_stop();
            g_car = 0;
            return -1;
        }
        for (i = 0; g_car && i < 2; ++i)
            g_ro[i].on = !pthread_create(&g_ro[i].thread, 0, route_thread, &g_ro[i]);
        g_running = 1;
        return 0;
    }
    q_init(&g_q[Q_MEDIA], "media", RATE * 2, RATE / 10);
    q_init(&g_q[Q_PROMPT], "prompts", RATE * 3, RATE / 20);
    if (a2i_load(&g_a2i)) {
        say("audio: no liba2i_client.so: the streams are taken but not played");
        return -1;
    }
    if (!g_opt.media_out || !g_opt.media_out[0]) {
        say("audio: no media output");
        return -1;
    }
    snprintf(g_main.endpoint, sizeof(g_main.endpoint), "%s", g_opt.media_out);
    if (out_open(&g_main))
        return -1;
    g_audio_stop = 0;
    if (pthread_create(&g_main_thread, 0, main_thread, 0)) {
        out_close(&g_main);
        return -1;
    }
    if (g_opt.prompt_out && g_opt.prompt_out[0]) {
        snprintf(g_prompt.endpoint, sizeof(g_prompt.endpoint), "%s", g_opt.prompt_out);
        flag_clear(PROMPT_REQUEST);
        g_prompt_on = !pthread_create(&g_prompt_thread, 0, prompt_thread, 0);
    }
    g_running = 1;
    return 0;
}

int audio_prompt_sounding(void)
{
    const long long now = ms_now();
    int r;
    pthread_mutex_lock(&g_m);
    r = (g_q[Q_PROMPT].last_loud && now - g_q[Q_PROMPT].last_loud < 3000)
        || (g_q[Q_SPEECH].last_loud && now - g_q[Q_SPEECH].last_loud < 3000);
    pthread_mutex_unlock(&g_m);
    return r;
}

void audio_stop(void)
{
    audio_stream_close(-1);
    if (!g_running)
        return;
    g_audio_stop = 1;
    pthread_join(g_main_thread, 0);
    if (g_prompt_on)
        pthread_join(g_prompt_thread, 0);
    {
        int i;
        for (i = 0; i < 2; ++i)
            if (g_ro[i].on) {
                pthread_join(g_ro[i].thread, 0);
                g_ro[i].on = 0;
            }
    }
    if (g_car) {   /* the routes given back: the source the music replaced built again */
        source_want(0, 0);
        car_audio_stop();
        g_car = 0;
    }
    out_close(&g_main);
    if (g_alsa) {
        alsa_out_close(&g_alsa_o);
        g_alsa = 0;
    }
    level_stop();
    if (g_fifo >= 0)
        close(g_fifo);
    g_fifo = -1;
    g_running = 0;
}
