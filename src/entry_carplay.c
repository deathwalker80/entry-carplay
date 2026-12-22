/* entry_carplay: wired CarPlay on the BMW EntryNav2 / EntryEvo, one iPhone session. Port of nbt_carplay (wired
 * CarPlay on the NBT, docs/CARPLAY.md of JayJay3071/nbt-android-auto).
 * SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Valentin Radu
 * Modified 2026 by DeathWalkeR for the EntryEvo (Linux): Linux usbfs (cp_usb_linux.c), the chip on /dev/i2c-N,
 * RAM files under /tmp/entry-cp, state in RAM by default, 800x480 by default, --scan, --stop-after acp,
 * --acp-bus / --acp-addr, --width / --height / --mm, --udev-hold, --display / --show (cp_display_evo.c), --touch /
 * --touch-panel / --touch-probe (cp_touch_evo.c), --knob / --knob-probe / --input-probe (cp_knob_evo.c); the screen
 * closed before the program ends.
 * (license and the section 7 permission for the head unit's libraries: NOTICE.md, "GPLv3 parts")
 *
 *   USB (cp_usb.c)        the iPhone's CarPlay configuration: multiplexor + NCM
 *   network (cp_ncm.c)    NCM <-> lwIP, IPv6 link-local (step a)
 *   lockdown, iAP2        pairing ("Trust", once), carkit service, identification, authentication with the car's
 *                         chip, CarPlayStartSession (cp_lockdown.c, cp_iap2.c)
 *   AirPlay (step b)      the iPhone connects to port 7000: pairing, auth-setup, streams (cp_airplay.c)
 *   screen (step c)       H.264 into nbt_decoder's FIFO (cp_screen.c)
 *   audio, microphone     the car's audio manager (cp_audio.c, cp_mic.c)
 *   keys                  nbt_knob's key lines -> knob / media HID, Siri (cp_input.c)
 *
 * usage: entry_carplay [--scan] [--i2c-probe] [--display] [--show FILE]
 *                    [--stop-after usb|iap2|net|airplay|video [--seconds N]] [--pcap FILE] [--dump FILE]
 *                    [--audio-dump DIR] [--no-audio] [--no-mic] [--fps N] [--knob-invert] [--state DIR]
 *                    [--fifo PATH|none] [--input PATH]
 *   --stop-after   end N seconds (default 15) after that step worked: usb = configuration and pipes, iap2 =
 *                  CarPlayStartSession sent, net = the iPhone connected to us over NCM, airplay = pairing and the
 *                  screen stream set up, video = 60 frames written
 * Environment (native_service): NBT_AA_MEDIA_OUT (default input_stereo_1), NBT_AA_PROMPT_OUT (prompts while another
 * source plays, e.g. input_stereo_3), NBT_AUX_SOURCE (our main source, default f6), NBT_KNOB_INVERT=1.
 * EntryEvo options: --scan (list the Apple device, change nothing), --i2c-probe (read only: does anything answer at
 * 0x10 / 0x11 on each I2C bus, the addresses of the Apple chips), --stop-after acp (only the chip: version and
 * certificate, no signature), --acp-bus N / --acp-addr 0xNN (default i2c-0, 0x10), --width / --height / --mm W H
 * (default 800 x 480, 142 x 85 mm; with --display and none of them, the head unit's screen as LayerManagerControl
 * gives it: 800x480, 1280x480 or 1440x540, its part and mm as the factory's CarPlay from --cid "size=S res=R ar=A
 * mini=M full=F", the screen's coding as the iDrive plugin read it, cp_panel.c), --display (the picture on the head unit's screen through the car's own
 * decoder, see cp_display_evo.c), --show FILE (a recorded Annex B stream on the screen for --seconds, no iPhone),
 * --udev-hold (while this program runs, the head unit's 99-ipod.rules without its lines that put the iPhone back into
 * configuration 2: a copy bind-mounted over it, RAM only, undone at the end).
 * Default state directory: /tmp/entry-cp/state (RAM: nothing is written to the flash unless --state says so).
 * Exit status: 0 after a session, 1 when it could not start, 2 wrong arguments.
 */
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mount.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include "psa/crypto.h"
#include "cp.h"
#include "cp_lockdown.h"
#include "cp_panel.h"
#include "cp_usb.h"

struct cp_options g_opt;
volatile int g_stop;

static volatile long long g_reached_at;

void cp_reached(int step)
{
    if (g_opt.stop_after == step && !g_reached_at) {
        g_reached_at = ms_now();
        say("entry_carplay: step reached; ending in %d s (--stop-after)", g_opt.seconds);
    }
}

static void* watch(void* arg)
{
    (void)arg;
    while (!g_stop) {
        if (g_reached_at && ms_now() - g_reached_at >= g_opt.seconds * 1000LL) {
            say("entry_carplay: --stop-after: done");
            g_stop = 1;
        }
        if (usb_gone())
            g_stop = 1;
        sleep_ms(200);
    }
    return 0;
}

static void stopped(int s)
{
    (void)s;
    g_stop = 1;
}

static struct usb g_usb;

static unsigned long long g_send_errors;

static int ncm_send(void* ctx, const unsigned char* block, unsigned n)
{
    unsigned actual = 0;
    const int rc = usb_xfer(&g_usb.ncm_out, (void*)block, n, 1000, &actual);
    (void)ctx;
    if (rc || actual != n) {
        if (++g_send_errors <= 5)
            say("ncm: send of %u bytes: result %d, status %08x, %u sent", n, rc, g_usb.ncm_out.status, actual);
        return -1;
    }
    return 0;
}

/* NCM in, with what the transfers end with (car 2026-11-23: no frame came from the iPhone; the reads may fail) */
static void* ncm_rx(void* arg)
{
    static unsigned char b[65536];
    unsigned long long reads = 0, empty = 0, bytes = 0, fin, fout;
    unsigned last_status = 0, logged = 0;
    long long next = ms_now() + 10000;
    (void)arg;
    while (!g_stop && !usb_gone()) {
        unsigned actual = 0;
        const int rc = usb_xfer(&g_usb.ncm_in, b, g_usb.ntb_in + 2048, 1000, &actual);
        if (actual) {
            if (reads++ < 6)   /* whole, to read a block format the parser does not know (car 2026-11-24: "ncmx") */
                hexdump("ncm: transfer in", b, actual < 512 ? actual : 512);
            bytes += actual;
            ncm_input(b, actual);
        } else {
            ++empty;
            if (g_usb.ncm_in.status != last_status && logged < 8) {
                ++logged;
                say("ncm: read ended without data: result %d, status %08x", rc, g_usb.ncm_in.status);
            }
            last_status = g_usb.ncm_in.status;
            if (rc && rc != ETIMEDOUT)
                sleep_ms(100);
        }
        if (ms_now() >= next) {
            next = ms_now() + 10000;
            ncm_counts(&fin, &fout);
            say("ncm: %llu transfers in (%llu bytes), %llu empty, frames %llu in / %llu out, %llu send errors", reads,
                bytes, empty, fin, fout, g_send_errors);
        }
    }
    return 0;
}

static void* ncm_notify(void* arg)
{
    unsigned char b[64];
    unsigned n = 0;
    (void)arg;
    while (!g_stop && !usb_gone()) {
        unsigned actual = 0;
        const int rc = usb_xfer(&g_usb.ncm_int, b, sizeof(b), 1000, &actual);
        if (actual && n++ < 10)
            hexdump("ncm: notification", b, actual);
        else if (!actual && rc && rc != ETIMEDOUT)
            sleep_ms(500);
    }
    return 0;
}

static int usage(void)
{
    fprintf(stderr, "usage: entry_carplay [--scan] [--i2c-probe] [--display] [--show FILE] "
                    "[--stop-after acp|usb|iap2|net|airplay|video [--seconds N]] "
                    "[--pcap FILE] [--dump FILE] [--audio-dump DIR] [--no-audio] [--no-mic] [--fps N] [--knob-invert] "
                    "[--state DIR] [--fifo PATH|none] [--input PATH] [--acp-bus N] [--acp-addr 0xNN] "
                    "[--width W] [--height H] [--mm W H] [--cid \"size=S res=R ar=A mini=M full=F\"] [--udev-hold] [--touch [--touch-panel W H]] [--knob] [--touch-probe S] [--knob-probe S] [--input-probe S] [--alsa-out PCM] [--alsa-mic PCM] [--audio-level PCM] [--mic-gain N] [--audio-test S] [--oem bmw|mini] [--ui DIR] [--vmost-watch S] [--car-audio] [--audio-route-test S] [--touch-sniff S]\n");
    return 2;
}

/* --udev-hold: the head unit's /etc/udev/rules.d/99-ipod.rules puts every Apple device back into configuration 2
 * ("echo 2 > .../bConfigurationValue" on each event). An earlier rule with OPTIONS+="last_rule" does not stop it:
 * udev dropped last_rule in version 147 and the EntryEvo has udev 206 (bench 2026-12-08: configuration 6 set, back to 2
 * within 300 ms with the old hold). So, for the time of the run, a copy of that file without its bConfigurationValue
 * lines is bind-mounted over it (both in RAM, nothing written to the unit's storage) and udev reloads its rules; at the
 * end the bind mount is undone and the rules reloaded again. A reboot undoes it too. */
#define RAM_DIR "/tmp/entry-cp"
#define IPOD_RULES "/etc/udev/rules.d/99-ipod.rules"
#define HOLD_COPY RAM_DIR "/99-ipod.rules.hold"
static int g_hold;

static void hold_end(void)
{
    int r;
    if (!g_hold)
        return;
    g_hold = 0;
    r = umount(IPOD_RULES);
    if (r && errno == EBUSY)
        r = umount2(IPOD_RULES, MNT_DETACH);
    unlink(HOLD_COPY);
    say("entry_carplay: udev hold removed (%s), %s", r ? strerror(errno) : "99-ipod.rules back",
        system("udevadm control --reload-rules") == 0 ? "rules reloaded" : "udevadm did not run");
}

static int hold_start(void)
{
    FILE* in;
    FILE* out;
    char line[1024];
    unsigned kept = 0, dropped = 0;
    mkdir(RAM_DIR, 0755);
    in = fopen(IPOD_RULES, "r");
    if (!in) {
        say("entry_carplay: %s: %s (nothing to hold)", IPOD_RULES, strerror(errno));
        return 0;
    }
    out = fopen(HOLD_COPY, "w");
    if (!out) {
        say("entry_carplay: %s: %s", HOLD_COPY, strerror(errno));
        fclose(in);
        return -1;
    }
    while (fgets(line, sizeof(line), in)) {
        if (strstr(line, "bConfigurationValue") && line[0] != '#') {
            fprintf(out, "# entry_carplay --udev-hold, off while it runs: %s", line);
            ++dropped;
        } else {
            fputs(line, out);
            ++kept;
        }
    }
    fclose(in);
    fclose(out);
    if (!dropped) {
        say("entry_carplay: %s has no bConfigurationValue line: nothing to hold", IPOD_RULES);
        unlink(HOLD_COPY);
        return 0;
    }
    if (mount(HOLD_COPY, IPOD_RULES, 0, MS_BIND, 0)) {
        say("entry_carplay: bind mount over %s: %s", IPOD_RULES, strerror(errno));
        unlink(HOLD_COPY);
        return -1;
    }
    g_hold = 1;
    atexit(hold_end);
    if (system("udevadm control --reload-rules") != 0) {
        say("entry_carplay: udevadm control --reload-rules did not run");
        hold_end();
        return -1;
    }
    say("entry_carplay: udev hold on: %u line(s) of %s off for this run (%u kept), rules reloaded", dropped,
        IPOD_RULES, kept);
    return 0;
}

int main(int argc, char** argv)
{
    static const char* steps[] = {"", "usb", "iap2", "net", "airplay", "video"};
    int scan = 0, acp_only = 0, hold = 0, probe = 0, size_given = 0, mm_given = 0;
    const char* show = 0;
    const char* cid = 0;   /* --cid: the screen's coding, as the iDrive plugin read it (cp_panel.h) */
    int show_pipe = 0, volume_pipe = 0, touch_seconds = 0, knob_seconds = 0, tone_seconds = 0, watch_seconds = 0, route_seconds = 0, sniff_seconds = 0;
    struct iap2_carplay cp;
    struct stream* carkit;
    char mac[20];
    pthread_t t;
    int i, r;
    setvbuf(stdout, 0, _IOLBF, 0);
    {   /* no core file: on the NBT any core dump restarted the head unit; the EntryEvo is not known yet */
        struct rlimit no_core = {0, 0};
        setrlimit(RLIMIT_CORE, &no_core);
    }
    g_opt.width = 800;      /* the bench's EntryEvo: 800 x 480, 6.5 inch */
    g_opt.height = 480;
    g_opt.fps = 30;         /* the NBT ran CarPlay at 30 (the decoder fell behind at 60) */
    g_opt.width_mm = 142;
    g_opt.height_mm = 85;
    g_opt.seconds = 15;
    g_opt.state_dir = RAM_DIR "/state";
    g_opt.fifo = 0;         /* no decoder yet on the EntryEvo: --dump FILE keeps the picture */
    g_opt.input = "/tmp/entry-cp/input.fifo";
    g_opt.audio = g_opt.mic = 1;
    g_opt.media_out = getenv("NBT_AA_MEDIA_OUT") ? getenv("NBT_AA_MEDIA_OUT") : "input_stereo_1";
    g_opt.prompt_out = getenv("NBT_AA_PROMPT_OUT");
    g_opt.aux_source = getenv("NBT_AUX_SOURCE") ? (unsigned)strtoul(getenv("NBT_AUX_SOURCE"), 0, 16) : 0xf6;
    g_opt.knob_invert = getenv("NBT_KNOB_INVERT") && !strcmp(getenv("NBT_KNOB_INVERT"), "1");
    for (i = 1; i < argc; ++i) {
        const char* a = argv[i];
        const char* v = i + 1 < argc ? argv[i + 1] : 0;
        if (!strcmp(a, "--scan"))
            scan = 1;
        else if (!strcmp(a, "--i2c-probe"))
            probe = 1;
        else if (!strcmp(a, "--display"))
            g_opt.display = 1;
        else if (!strcmp(a, "--touch"))
            g_opt.touch = 1;
        else if (!strcmp(a, "--knob"))
            g_opt.knob = 1;
        else if (!strcmp(a, "--alsa-out") && v) {
            g_opt.alsa_out = v;
            ++i;
        } else if (!strcmp(a, "--alsa-mic") && v) {
            g_opt.alsa_mic = v;
            ++i;
        } else if (!strcmp(a, "--audio-level") && v) {
            g_opt.audio_level = v;
            ++i;
        } else if (!strcmp(a, "--ui") && v) {
            g_opt.ui = v;
            ++i;
        } else if (!strcmp(a, "--oem") && v) {
            if (strcmp(v, "bmw") && strcmp(v, "mini")) {
                fprintf(stderr, "--oem: bmw or mini\n");
                return 2;
            }
            g_opt.oem = v;
            ++i;
        } else if (!strcmp(a, "--touch-sniff") && v) {
            sniff_seconds = atoi(v);
            ++i;
        } else if (!strcmp(a, "--car-audio")) {
            g_opt.car_audio = 1;
        } else if (!strcmp(a, "--audio-route-test") && v) {
            route_seconds = atoi(v);
            ++i;
        } else if (!strcmp(a, "--vmost-watch") && v) {
            watch_seconds = atoi(v);
            ++i;
        } else if (!strcmp(a, "--audio-test") && v) {
            tone_seconds = atoi(v);
            ++i;
        } else if (!strcmp(a, "--mic-gain") && v) {
            g_opt.mic_gain = atoi(v);
            ++i;
        }
        else if (!strcmp(a, "--input-probe") && v) {   /* touchscreen and controller together, read only */
            touch_seconds = atoi(v);
            knob_seconds = touch_seconds;
            ++i;
        } else if (!strcmp(a, "--knob-probe") && v) {
            knob_seconds = atoi(v);
            ++i;
        }
        else if (!strcmp(a, "--touch-probe") && v) {
            touch_seconds = atoi(v);
            ++i;
        } else if (!strcmp(a, "--touch-panel") && v && i + 2 < argc) {
            g_opt.touch_panel_w = atoi(v);
            g_opt.touch_panel_h = atoi(argv[i + 2]);
            i += 2;
        }
        else if (!strcmp(a, "--show") && v) {
            show = v;
            ++i;
        } else if (!strcmp(a, "--show-pipe"))
            show_pipe = 1;
        else if (!strcmp(a, "--volume-pipe"))
            volume_pipe = 1;
        else if (!strcmp(a, "--udev-hold"))
            hold = 1;
        else if (!strcmp(a, "--stop-after") && v && !strcmp(v, "acp")) {
            acp_only = 1;
            ++i;
        } else if (!strcmp(a, "--acp-bus") && v) {
            g_acp_bus = (unsigned)strtoul(v, 0, 0);
            ++i;
        } else if (!strcmp(a, "--acp-addr") && v) {
            g_acp_addr = (unsigned)strtoul(v, 0, 0);
            ++i;
        } else if (!strcmp(a, "--width") && v) {
            g_opt.width = atoi(v);
            size_given = 1;
            ++i;
        } else if (!strcmp(a, "--height") && v) {
            g_opt.height = atoi(v);
            size_given = 1;
            ++i;
        } else if (!strcmp(a, "--left") && v) {   /* the helper (--show-pipe): the picture's left edge (MINI) */
            g_opt.margin_x = atoi(v);
            if (g_opt.margin_x < 0 || g_opt.margin_x > 400)
                return usage();
            ++i;
        } else if (!strcmp(a, "--cid") && v) {
            struct cid_coding c;
            if (cid_coding_parse(v, &c)) {
                fprintf(stderr, "--cid: \"size=S res=R ar=A mini=M full=F\"\n");
                return 2;
            }
            cid = v;
            ++i;
        } else if (!strcmp(a, "--mm") && v && i + 2 < argc) {
            g_opt.width_mm = atoi(v);
            mm_given = 1;   /* the panel's size, when the table below has it wrong: the picture's size still read */
            g_opt.height_mm = atoi(argv[i + 2]);
            i += 2;
        } else if (!strcmp(a, "--stop-after") && v) {
            unsigned k;
            for (k = 1; k < sizeof(steps) / sizeof(steps[0]) && strcmp(v, steps[k]); ++k) {
            }
            if (k == sizeof(steps) / sizeof(steps[0]))
                return usage();
            g_opt.stop_after = (int)k;
            ++i;
        } else if (!strcmp(a, "--seconds") && v) {
            g_opt.seconds = atoi(v);
            ++i;
        } else if (!strcmp(a, "--pcap") && v) {
            g_opt.pcap = v;
            ++i;
        } else if (!strcmp(a, "--dump") && v) {
            g_opt.dump = v;
            ++i;
        } else if (!strcmp(a, "--audio-dump") && v) {
            g_opt.audio_dump = v;
            ++i;
        } else if (!strcmp(a, "--state") && v) {
            g_opt.state_dir = v;
            ++i;
        } else if (!strcmp(a, "--fifo") && v) {
            g_opt.fifo = strcmp(v, "none") ? v : 0;
            ++i;
        } else if (!strcmp(a, "--input") && v) {
            g_opt.input = v;
            ++i;
        } else if (!strcmp(a, "--fps") && v) {
            g_opt.fps = atoi(v);
            ++i;
        } else if (!strcmp(a, "--no-audio"))
            g_opt.audio = g_opt.mic = 0;
        else if (!strcmp(a, "--no-mic"))
            g_opt.mic = 0;
        else if (!strcmp(a, "--knob-invert"))
            g_opt.knob_invert = 1;
        else
            return usage();
    }
    if (g_opt.fps < 15 || g_opt.fps > 60 || g_opt.seconds < 0 || g_acp_addr < 0x03 || g_acp_addr > 0x77 ||
        g_opt.width < 320 || g_opt.width > 1920 || g_opt.height < 240 || g_opt.height > 1080 || g_opt.width_mm <= 0 ||
        g_opt.height_mm <= 0)
        return usage();
    mkdir(RAM_DIR, 0700);
    signal(SIGTERM, stopped);
    signal(SIGINT, stopped);
    signal(SIGPIPE, SIG_IGN);
    say("entry_carplay: %dx%d at %d fps, state in %s%s%s", g_opt.width, g_opt.height, g_opt.fps, g_opt.state_dir,
        g_opt.stop_after ? ", stop after " : "", g_opt.stop_after ? steps[g_opt.stop_after] : "");
    if (scan)
        return usb_scan(30) ? 1 : 0;
    if (probe)
        return acp_probe() ? 0 : 1;
    if (show)
        return display_file(show, (unsigned)g_opt.width, (unsigned)g_opt.height, g_opt.seconds) ? 1 : 0;
    if (show_pipe) {
        const int ended = display_pipe((unsigned)g_opt.width, (unsigned)g_opt.height);
        return ended < 0 ? 1 : ended;   /* 3: the decoder gave up (display_child_gave_up) */
    }
    if (volume_pipe)
        return volume_bar_pipe(g_opt.width, g_opt.height) ? 1 : 0;
    if (watch_seconds > 0)
        return vmost_watch(watch_seconds) ? 1 : 0;
    if (sniff_seconds > 0)
        return touch_sniff(sniff_seconds) ? 1 : 0;
    if (route_seconds > 0)
        return audio_route_test(g_opt.alsa_out ? g_opt.alsa_out : "entertainment", route_seconds) ? 1 : 0;
    if (tone_seconds > 0)
        return audio_tone_test(g_opt.alsa_out ? g_opt.alsa_out : "entertainment", g_opt.audio_level, tone_seconds) ? 1 : 0;
    if (touch_seconds > 0 && knob_seconds > 0) {   /* both at once: the controller on its own thread */
        int t;
        say("input probe: touchscreen and iDrive controller for %d s (read only)", touch_seconds);
        knob_start_probe();
        t = touch_probe(touch_seconds);
        knob_stop();
        return t ? 1 : 0;
    }
    if (touch_seconds > 0)
        return touch_probe(touch_seconds) ? 1 : 0;
    if (knob_seconds > 0)
        return knob_probe(knob_seconds) ? 1 : 0;
    if (g_opt.display && !size_given) {   /* the stream as big as the unit's screen: 6.5, 8.8 or 10.25 inch */
        unsigned sw, sh;
        if (!display_screen_size(&sw, &sh)) {
            /* its part and size in mm as the factory's CarPlay works them out from the coding (cp_panel.c); without
             * the coding, the panels' table; a MINI inside its round bezel, the touches and the iPhone to match */
            struct cid_coding c;
            struct panel_plan p;
            const int have = cid && !cid_coding_parse(cid, &c);
            panel_plan_make(have ? &c : 0, g_opt.oem && !strcmp(g_opt.oem, "mini"), sw, sh,
                            mm_given ? g_opt.width_mm : 0, mm_given ? g_opt.height_mm : 0, &p);
            g_opt.screen_w = (int)sw;
            volume_bar_screen((int)sw, (int)sh);
            g_opt.margin_x = (int)p.left;
            g_opt.width = (int)p.width;
            g_opt.height = (int)p.height;
            g_opt.width_mm = p.width_mm;
            g_opt.height_mm = p.height_mm;
            if (have)
                say("entry_carplay: the screen's coding: %s (CID_DISP_AR %s)%s", cid,
                    c.ar == 22 ? "1.07" : c.ar == 15 ? "1.00" : "not read, 1.00 as the factory's",
                    c.full ? "" : "; CARPLAY_FULLSCREEN not set: CarPlay as wide as the factory's full screen one");
            say("entry_carplay: the head unit's screen is %ux%u: CarPlay at %dx%d, %dx%d mm, %s%s%s", sw, sh,
                g_opt.width, g_opt.height, g_opt.width_mm, g_opt.height_mm,
                p.factory ? "as the factory's CarPlay from the coding" : "from the panels' table",
                p.note ? ": " : "", p.note ? p.note : "");
            if (p.left || p.width < sw)
                say("entry_carplay: MINI round bezel: %u px left out on the left, %u on the right", p.left,
                    sw - p.left - p.width);
        } else
            say("entry_carplay: the screen's size not read: CarPlay at %dx%d", g_opt.width, g_opt.height);
    }
    if (g_opt.touch_panel_w <= 0 || g_opt.touch_panel_h <= 0) {   /* the panel's pixels: the screen's, unless told */
        g_opt.touch_panel_w = g_opt.screen_w > 0 ? g_opt.screen_w : g_opt.width + 2 * g_opt.margin_x;   /* the whole screen */
        g_opt.touch_panel_h = g_opt.height;
    }
    say("entry_carplay: random numbers (kernel entropy)");
    if (cp_random_init() || psa_crypto_init() != PSA_SUCCESS) {
        say("entry_carplay: no random numbers");
        return 1;
    }
    say("entry_carplay: random numbers ready");
    if (g_opt.stop_after == STOP_USB && !acp_only)
        say("entry_carplay: --stop-after usb: the chip is not needed for this step, not opened");
    else if (acp_open_wait(10, 500)) {   /* up to 10 times, 0.5 s apart: the unit's iAP2 may be reading it at a plug-in */
        say("entry_carplay: the authentication chip does not answer");
        return 1;
    }
    if (acp_only) {
        say("entry_carplay: --stop-after acp: the chip answers (protocol %d.x)", acp_major());
        return 0;
    }
    if (hold && hold_start())
        return 1;
    if (g_opt.ui && !ui_start(g_opt.ui))   /* the iDrive menu: CarPlay is starting */
        ui_state("starting");
    airplay_identity();
    if (pthread_create(&t, 0, watch, 0))
        return 1;
    if (usb_open(&g_usb, 60))
        return 1;
    if (g_opt.pcap)
        ncm_pcap(g_opt.pcap);
    if (g_usb.have_int)   /* before the first frame goes out: what the iPhone says of its link, from the start */
        pthread_create(&t, 0, ncm_notify, 0);
    if (net_init() || ncm_start(g_usb.mac, ncm_send, 0) || pthread_create(&t, 0, ncm_rx, 0))
        return 1;
    cp_reached(STOP_USB);
    if (airplay_start(AIRPLAY_PORT))
        return 1;
    if (g_opt.audio)
        audio_start();
    input_start();
    snprintf(mac, sizeof(mac), "%02x:%02x:%02x:%02x:%02x:%02x", g_usb.mac[0], g_usb.mac[1], g_usb.mac[2],
             g_usb.mac[3], g_usb.mac[4], g_usb.mac[5]);
    memset(&cp, 0, sizeof(cp));
    cp.address = ncm_address();
    cp.port = AIRPLAY_PORT;
    cp.mac = mac;
    cp.public_key = airplay_public_hex();
    cp.source_version = SOURCE_VERSION;
    cp.ncm_interface = g_usb.ncm_ctrl;
    r = -1;
    if (!g_stop && !carkit_connect(&g_usb, &carkit))
        r = iap2_run(carkit, &cp);
    g_stop = 1;
    screen_close();   /* the helper process and the touches end before this program: nothing of theirs comes after */
    volume_bar_close();
    carkit_close();
    display_close();
    audio_stop();
    usb_close(&g_usb);
    ui_stop();
    say("entry_carplay: over");
    return r ? 1 : 0;
}
