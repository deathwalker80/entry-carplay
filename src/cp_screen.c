/* nbt_carplay: the screen stream (step c): H.264 from the iPhone into nbt_decoder's FIFO.
 * SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Valentin Radu
 *
 * The iPhone connects to the port we gave in SETUP (stream type 110) and sends messages of a 128-byte header (u32 LE
 * body size at 0, opcode at 4) and a body: opcode 1 = the codec configuration (avcC: SPS and PPS), not encrypted;
 * opcode 0 = one frame, ChaCha20-Poly1305 with the header as AAD and the frame counter as nonce, NAL units with
 * 4-byte (avcC) lengths. Written to the FIFO as Annex B (start codes), SPS / PPS before each key frame, and an access
 * unit delimiter after each frame, so nbt_decoder decodes it at once (as oneplus_native does for Android Auto).
 * --dump FILE keeps a copy of what goes into the FIFO (plays with ffplay).
 * EntryEvo (modified 2026 by DeathWalkeR): --display also hands each access unit to the car's decoder
 * (cp_display_evo.c), opened when the screen stream is set up and closed with it; the touchscreen (--touch) and the
 * iDrive controller (--knob) go to CarPlay while that picture is on; screen_close may be called from two threads.
 * A still screen gets no frames (car 2026-11-23: gaps of several seconds; only opcode 2, an empty message, every
 * second), and nbt_decoder hides its window after decoder.stale ms (5000) without a picture: after 3 s without a frame
 * a key frame is asked for (forceKeyFrame), at most every 3 s.
 */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "cp.h"
#include "cp_crypto.h"

static pthread_mutex_t g_m = PTHREAD_MUTEX_INITIALIZER;
static pthread_t g_thread;
static int g_on, g_listen = -1, g_conn = -1;
static pthread_mutex_t g_vis = PTHREAD_MUTEX_INITIALIZER;   /* the picture: shown or hidden */
static volatile int g_hidden;
static int g_replaced;                 /* decoders replaced since the picture was last asked for (g_vis) */
/* The iPhone ended the picture's stream while the head unit had its own screen (car icon, bench 0.0.17: TEARDOWN of
 * stream 110 after the changeModes): the controller is still read, for its push held 2 s, until a new stream comes. */
static volatile int g_away;
static int g_keep_knob;   /* screen_teardown: screen_close leaves the controller reader running */
static volatile int g_closing;
static unsigned char g_key[32];
static int g_fifo = -1;
static FILE* g_dump;
static unsigned char g_params[4096];   /* SPS and PPS in Annex B */
static unsigned g_params_n, g_nal_len = 4;
static unsigned long long g_frames;

static long long g_fifo_retry;

static int fifo_write(const unsigned char* b, unsigned n)
{
    if (g_dump)
        fwrite(b, 1, n, g_dump);
    if (!g_opt.fifo || !g_opt.fifo[0])
        return 0;
    if (g_fifo < 0) {
        if (ms_now() < g_fifo_retry)
            return -1;
        /* not blocking while nobody reads (no nbt_decoder: frames dropped, tried again every second) */
        g_fifo = open(g_opt.fifo, O_WRONLY | O_NONBLOCK);
        if (g_fifo < 0) {
            if (!g_fifo_retry)
                say("screen: %s: %s (frames dropped until the decoder reads it)", g_opt.fifo, strerror(errno));
            g_fifo_retry = ms_now() + 1000;
            return -1;
        }
        fcntl(g_fifo, F_SETFL, fcntl(g_fifo, F_GETFL) & ~O_NONBLOCK);
        g_fifo_retry = 0;
        say("screen: writing into %s", g_opt.fifo);
        if (g_params_n && b != g_params) {   /* a decoder that comes late: parameters, and a key frame soon */
            const unsigned char* keep = g_params;
            if (write(g_fifo, keep, g_params_n) < 0) {
            }
            airplay_key_frame();
        }
    }
    while (n) {
        const ssize_t w = write(g_fifo, b, n);
        if (w < 0) {
            if (errno == EINTR)
                continue;
            say("screen: FIFO: %s (the decoder went away)", strerror(errno));
            close(g_fifo);
            g_fifo = -1;
            g_fifo_retry = ms_now() + 1000;
            return -1;
        }
        b += w;
        n -= (unsigned)w;
    }
    return 0;
}

/* the avcC record in a configuration body: its SPS and PPS as Annex B */
static void config(const unsigned char* b, unsigned n)
{
    unsigned i, at, count, k, out = 0;
    const unsigned char* c = 0;
    unsigned cn = 0;
    for (i = 0; i + 4 <= n; ++i)
        if (!memcmp(b + i, "avcC", 4)) {
            c = b + i + 4;
            cn = n - i - 4;
            break;
        }
    if (!c) {   /* the record itself */
        c = b;
        cn = n;
    }
    if (cn < 7 || c[0] != 1) {
        say("screen: configuration without an avcC record (%u bytes); HEVC is not offered", n);
        hexdump("configuration", b, n < 64 ? n : 64);
        return;
    }
    g_nal_len = (c[4] & 3) + 1u;
    at = 5;
    for (k = 0; k < 2 && at < cn; ++k) {   /* SPS list, then PPS list */
        count = k == 0 ? c[at] & 0x1f : c[at];
        ++at;
        for (i = 0; i < count && at + 2 <= cn; ++i) {
            const unsigned len = get16(c + at);
            at += 2;
            if (at + len > cn || out + 4 + len > sizeof(g_params))
                break;
            memcpy(g_params + out, "\0\0\0\1", 4);
            memcpy(g_params + out + 4, c + at, len);
            out += 4 + len;
            at += len;
        }
    }
    g_params_n = out;
    say("screen: H.264 profile %u level %u, %u-byte NAL lengths, %u bytes of SPS/PPS", c[1], c[3], g_nal_len, out);
    fifo_write(g_params, g_params_n);
}

/* length-prefixed NAL units to Annex B (into out, up to 4 bytes per NAL unit longer for 1/2-byte lengths) */
static unsigned annexb(const unsigned char* in, unsigned n, unsigned char* out, int* key)
{
    unsigned at = 0, o = 0;
    *key = 0;
    while (at + g_nal_len <= n) {
        unsigned len = 0, i;
        for (i = 0; i < g_nal_len; ++i)
            len = len << 8 | in[at + i];
        at += g_nal_len;
        if (!len || at + len > n)
            break;
        if ((in[at] & 0x1f) == 5)
            *key = 1;
        memcpy(out + o, "\0\0\0\1", 4);
        memcpy(out + o + 4, in + at, len);
        o += 4 + len;
        at += len;
    }
    return o;
}

static int read_all(int s, unsigned char* b, unsigned n)
{
    while (n) {
        const int r = net_recv(s, b, (int)n, 1000);
        if (r == -2) {
            if (g_closing || g_stop)
                return -1;
            continue;
        }
        if (r <= 0)
            return -1;
        b += r;
        n -= (unsigned)r;
    }
    return 0;
}

static void* screen_thread(void* arg)
{
    unsigned char head[128];
    unsigned char *body = 0, *plain = 0, *out = 0;
    unsigned cap = 0;
    unsigned long long counter = 0, bytes = 0, last_frames = 0;
    long long last = ms_now(), first = 0, last_frame = ms_now(), asked = 0;
    int heartbeats = 0;
    struct net_addr peer;
    int c = -1;
    static const unsigned char aud[6] = {0, 0, 0, 1, 0x09, 0xf0};
    (void)arg;
    while (!g_closing && !g_stop) {
        c = net_accept(g_listen, &peer, 1000);
        if (c >= 0 || c == -1)
            break;
    }
    if (c < 0)
        return 0;
    pthread_mutex_lock(&g_m);
    g_conn = c;
    pthread_mutex_unlock(&g_m);
    say("screen: the iPhone connected");
    while (!g_closing && !g_stop) {
        unsigned size, op;
        if (read_all(c, head, sizeof(head)))
            break;
        size = get32le(head);
        op = head[4];
        if (size > 8 * 1024 * 1024) {
            say("screen: message of %u bytes: stopping", size);
            break;
        }
        if (size + 64 > cap) {
            cap = size + 65536;
            free(body);
            free(plain);
            free(out);
            body = (unsigned char*)malloc(cap);
            plain = (unsigned char*)malloc(cap);
            out = (unsigned char*)malloc(cap * 2);
            if (!body || !plain || !out)
                break;
        }
        if (size && read_all(c, body, size))
            break;
        if (op != 0 && ms_now() - last_frame >= 3000 && ms_now() - asked >= 3000) {
            asked = ms_now();   /* a still screen: a key frame keeps nbt_decoder's window */
            airplay_key_frame();
        }
        if (op == 1) {
            config(body, size);
            continue;
        }
        if (op != 0) {
            if (op != 2 || !heartbeats++)
                say("screen: message type %u (%u bytes) ignored%s", op, size, op == 2 ? " (comes every second)" : "");
            continue;
        }
        last_frame = ms_now();
        {
            unsigned char nonce[12];
            const unsigned char* frame = body;
            unsigned fn = size, on;
            int key;
            if (size >= 16) {
                nonce_counter(nonce, counter++);
                if (aead_open(g_key, nonce, head, sizeof(head), body, size, plain)) {
                    say("screen: frame %llu not authentic: stopping", counter - 1);
                    break;
                }
                frame = plain;
                fn = size - 16;
            }
            on = annexb(frame, fn, out, &key);
            if (g_opt.display && on) {   /* not while the head unit has its own screen back (screen_hide) */
                pthread_mutex_lock(&g_vis);
                if (!g_hidden)
                    display_child_au(g_params, g_params_n, out, on, key);
                pthread_mutex_unlock(&g_vis);
            }
            if (key && g_params_n)
                fifo_write(g_params, g_params_n);
            if (on)
                fifo_write(out, on);
            fifo_write(aud, sizeof(aud));
            ++g_frames;
            bytes += on;
            if (!first) {
                first = ms_now();
                say("screen: first frame (%u bytes, %s)", on, key ? "key frame" : "not a key frame");
            }
        }
        if (ms_now() - last >= 10000) {
            say("screen: %llu frames (%.1f/s), %.1f Mbit/s", g_frames,
                (double)(g_frames - last_frames) * 1000.0 / (double)(ms_now() - last),
                (double)bytes * 8 / 1000.0 / (double)(ms_now() - last));
            last = ms_now();
            last_frames = g_frames;
            bytes = 0;
        }
        if (g_opt.stop_after == STOP_VIDEO && g_frames >= 60)
            cp_reached(STOP_VIDEO);
    }
    say("screen: stream ended after %llu frames", g_frames);
    free(body);
    free(plain);
    free(out);
    pthread_mutex_lock(&g_m);
    g_conn = -1;
    pthread_mutex_unlock(&g_m);
    net_close(c);
    return 0;
}

/* The decoder can give its stream up (the reversing camera uses the same hardware) and then takes nothing more: a new
 * one is started and a key frame asked for (Jiraiya43's change #448 found this for Android Auto). At most MAX_DECODERS
 * times until the picture is asked for again, 5 s apart after the first: never a loop. */
#define MAX_DECODERS 5
static void* decoder_watch(void* arg)
{
    long long due = 0, last = 0;
    (void)arg;
    while (!g_stop) {
        int asked = 0;
        sleep_ms(200);
        pthread_mutex_lock(&g_vis);
        if (!g_on || g_hidden)
            due = 0;   /* closed or hidden: the next show starts a new decoder anyway */
        else if (display_child_gave_up()) {
            if (g_replaced < MAX_DECODERS) {
                due = ms_now() + (g_replaced && ms_now() - last < 30000 ? 5000 : 0);
                say("screen: the decoder gave up: a new one");
            } else
                say("screen: the decoder gave up again: no picture until CarPlay is shown again");
        }
        if (due && ms_now() >= due) {
            due = 0;
            ++g_replaced;
            last = ms_now();
            asked = !display_child_open((unsigned)g_opt.width, (unsigned)g_opt.height);
        }
        pthread_mutex_unlock(&g_vis);
        if (asked)
            airplay_key_frame();
    }
    return 0;
}

int screen_open(const unsigned char key[32], unsigned short* port)
{
    if (g_on)
        screen_close();
    memcpy(g_key, key, 32);
    g_listen = net_tcp_listen(0, port);
    if (g_listen < 0) {
        say("screen: no port");
        return -1;
    }
    if (g_opt.dump && !g_dump) {
        g_dump = fopen(g_opt.dump, "wb");
        if (!g_dump)
            say("screen: %s: %s", g_opt.dump, strerror(errno));
    }
    signal(SIGPIPE, SIG_IGN);
    if (g_opt.display) {
        static int watching;
        pthread_t t;
        g_replaced = 0;
        if (!watching && !pthread_create(&t, 0, decoder_watch, 0)) {
            pthread_detach(t);
            watching = 1;
        }
    }
    if (g_opt.display && display_child_open((unsigned)g_opt.width, (unsigned)g_opt.height))
        say("screen: no picture on the head unit's screen (see display: lines); the stream goes on");
    else if (g_opt.display) {   /* the touchscreen and the controller to CarPlay while its picture is on the screen */
        if (g_opt.touch)
            touch_start();
        if (g_opt.knob && g_away) {   /* still read since the stream ended: to CarPlay again */
            knob_forward(1);
            say("screen: a new picture stream: CarPlay shown again, the controller to CarPlay");
        } else if (g_opt.knob)
            knob_start();
        g_away = 0;
        source_screen(ms_now());   /* CarPlay took the screen (cp_source_evo.c) */
        ui_state("shown");
    }
    g_closing = 0;
    g_frames = 0;
    g_params_n = 0;
    g_nal_len = 4;
    if (pthread_create(&g_thread, 0, screen_thread, 0)) {
        net_close(g_listen);
        g_listen = -1;
        return -1;
    }
    g_on = 1;
    return 0;
}

/* The car icon in CarPlay (the iPhone's requestUI): the head unit's own screen back. The picture closed, the touches back
 * to the HMI, the controller no longer to CarPlay but still read: its push held 2 s brings CarPlay back (screen_show).
 * The stream goes on underneath. */
void screen_hide(void)
{
    pthread_mutex_lock(&g_vis);
    if (!g_on || g_hidden || !g_opt.display) {
        pthread_mutex_unlock(&g_vis);
        return;
    }
    g_hidden = 1;
    display_child_close();
    pthread_mutex_unlock(&g_vis);
    volume_bar_hide();
    if (g_opt.touch)
        touch_stop();
    if (g_opt.knob)
        knob_forward(0);
    say("screen: hidden: the head unit's own screen, touches and controller (push the controller 2 s for CarPlay)");
    ui_state("hidden");
}

void screen_show(void)
{
    pthread_mutex_lock(&g_vis);
    if (!g_on || !g_hidden) {
        pthread_mutex_unlock(&g_vis);
        return;
    }
    if (display_child_open((unsigned)g_opt.width, (unsigned)g_opt.height)) {
        pthread_mutex_unlock(&g_vis);
        say("screen: CarPlay's picture could not come back (see display: lines)");
        return;
    }
    g_hidden = 0;
    g_replaced = 0;
    pthread_mutex_unlock(&g_vis);
    if (g_opt.touch)
        touch_start();
    if (g_opt.knob)
        knob_forward(1);
    airplay_key_frame();   /* the decoder starts on a key frame */
    source_screen(ms_now());
    say("screen: CarPlay shown again");
    ui_state("shown");
}

int screen_hidden(void)
{
    return g_hidden || g_away;
}

int screen_picture(void)
{
    return g_on && g_opt.display && !screen_hidden();
}

/* The iPhone ended the picture's stream (TEARDOWN of stream 110). If the head unit has its own screen (car icon), the
 * controller stays read: its push held 2 s gives the screen back to the iPhone, which sets the picture up again. */
void screen_teardown(void)
{
    int away = g_hidden && g_opt.knob && g_on;
    g_keep_knob = away;
    screen_close();
    g_keep_knob = 0;
    if (away) {
        knob_forward(0);
        g_away = 1;
        ui_state("hidden");
        say("screen: the iPhone ended the picture while the head unit has the screen: the controller still watched "
            "(push it 2 s for CarPlay)");
    }
}

void screen_close(void)
{
    static pthread_mutex_t once = PTHREAD_MUTEX_INITIALIZER;   /* the session's end and the program's end can meet */
    pthread_mutex_lock(&once);
    if (!g_on) {
        if (g_away && !g_keep_knob && g_opt.knob) {   /* the end: the controller read since the stream ended */
            knob_stop();
            g_away = 0;
        }
        pthread_mutex_unlock(&once);
        return;
    }
    g_closing = 1;
    pthread_join(g_thread, 0);
    g_on = 0;
    if (g_opt.touch)
        touch_stop();   /* first: the head unit's HMI gets its touches back with its picture */
    if (g_opt.knob && !g_keep_knob)
        knob_stop();
    if (g_opt.display) {
        pthread_mutex_lock(&g_vis);
        display_child_close();
        g_hidden = 0;
        pthread_mutex_unlock(&g_vis);
    }
    net_close(g_listen);
    g_listen = -1;
    if (g_fifo >= 0) {   /* nbt_decoder sees the end of this stream and waits for the next writer */
        close(g_fifo);
        g_fifo = -1;
    }
    if (g_dump)
        fflush(g_dump);
    pthread_mutex_unlock(&once);
}
