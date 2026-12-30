/* entry_carplay: the EntryEvo's iDrive controller to CarPlay (--knob), and a read-only look at it (--knob-probe).
 * SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 DeathWalkeR
 * Modified 2026 (contribution): a copy of the audio stream manager F3.08 (its AUDIO_ALLOCATE answers); knob_key.
 *
 * The controller is a MOST device (FBlock 0xE5). The head unit's vmostd hands copies of its status messages to any
 * client that registers as a "shadow" of that FBlock; the BMW HMI keeps receiving everything, nothing is ever sent to
 * the controller. What is known of this comes from Jiraiya43's public notes (entrynav2-android-auto:
 * platform/vmost_client.hpp, evo_knob.hpp, evo_ccs.hpp); no code of that project is used here:
 *   - the head unit's libvmostclient.so.1 (in /usr/local/lib on the EntryEvo bench), opened at run time: vmostConnect(cb, user, 0) (no GLib thread: the caller
 *     runs vmostProcessMessages when the socket has data), vmostFblockShadowRegister / Deregister(fblock, instance),
 *     vmostFileDescriptorGet(&fd), vmostMostMsgSend(msg), vmostDisconnect(); vmostd's socket is
 *     /var/run/vmost_sockstream or /tmp/vmost_sockstream (vmostConnect retries forever without it: not called then);
 *   - the library aborts on a second disconnection, and (de)registering after it dropped the connection itself is one:
 *     its data symbol 'connected' says whether it still holds the connection;
 *   - vmostd forwards a status message only after the client has asked for that function once: a plain read (Get,
 *     operation 1) of each function, which changes nothing;
 *   - a message: +0 u16 address, +2 FBlock, +3 instance, +4 u16 function, +8 u32 operation, +12 u16 length,
 *     +16 data pointer; one sent has a u32 channel (0) after it, 24 bytes; address 0xFFFF lets vmostd route it (the
 *     same layout as the EntryEvo's own vmostAuxInUSB builds before vmostMostMsgSend: 24 bytes cleared, u16 at 0,
 *     FBlock at 2, instance at 3, function at 4, u32 operation at 8, u16 length at 12, data pointer at 16);
 *   - two protocols: CCS35up on instance 03 (0xC46 rotary [1..2] BE16 detents, [3] push, [4] tilt on a 12-step
 *     clock; 0xC47 / 0xC4F one byte per hard key: 1-3 pressed, 0 or 4 released, others no news) and the older CCS on
 *     instance 01 (0xC10 rotary [2] counter, 0xFF not configured, [3..4] BE16 detents, [5] 0x1E, [6] re-based;
 *     0xC20 one event: [2] counter (0xFF ignored), [3] 0 released 1 pressed 2 held, [4] tilt 1 up 2 right 4 down
 *     8 left, [5] cluster 0x00 keys, 0x1D tilt, 0x1E knob (sensor 1 = push), [6] sensor bit of the key). The
 *     CCS35up functions are read first; the older ones when CCS35up stays silent for 2 s. The first heard is kept.
 * Hard keys, slot by byte (CCS35up) or bit (older), on a G controller: MENU, BACK, OPTIONS, COM, MEDIA, NAV, MAP;
 * another car's coding can move them, so --knob-probe logs the raw byte and bit too.
 *
 * The same connection keeps a copy of the car's audio routing (FBlock 0x03) and reads its table every 5 s: logged only.
 *
 * To CarPlay, the knob HID device of cp_input.c, through its key lines: turn -> "R 65536 n", tilt -> 19-22,
 * push -> 23, BACK -> 4, MENU -> 3 (CarPlay's home). The HMI under CarPlay gets every event as well.
 */
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "cp.h"

#define FB_CONTROLLER 0xe5

/* ---- the controller's status messages (pure: test_knob_host.c) ---- */

static const char* const SLOT_NAMES[KNOB_SLOTS] = {"MENU", "BACK", "OPTIONS", "COM", "MEDIA", "NAV", "MAP"};

const char* knob_slot_name(int slot)
{
    return slot >= 0 && slot < KNOB_SLOTS ? SLOT_NAMES[slot] : "?";
}

void knob_reset(struct knob_dec* d)
{
    memset(d, 0, sizeof(*d));
    d->pos = d->old_pos = -1;
}

static void add(struct knob_event* out, int max, int* n, int kind, int code, int down, int delta, int raw)
{
    if (*n < max) {
        out[*n].kind = kind;
        out[*n].code = code;
        out[*n].down = down;
        out[*n].delta = delta;
        out[*n].raw = raw;
        ++*n;
    }
}

static int steps(int now, int before)
{
    return (int)(int16_t)(uint16_t)(now - before);
}

/* a new tilt direction (Android key 19-22, 0 centred): the old one up, the new one down */
static void tilt(int key, int* held, struct knob_event* out, int max, int* n)
{
    if (key == *held)
        return;
    if (*held)
        add(out, max, n, KNOB_KEY, *held, 0, 0, 0);
    if (key)
        add(out, max, n, KNOB_KEY, key, 1, 0, 0);
    *held = key;
}

static int clock_tilt(unsigned hour)
{
    if (hour == 0 || hour > 12)
        return 0;
    return hour == 12 || hour <= 2 ? 19 : hour <= 5 ? 22 : hour <= 8 ? 20 : 21;
}

static int bit_tilt(unsigned bits)
{
    return bits == 1 ? 19 : bits == 2 ? 22 : bits == 4 ? 20 : bits == 8 ? 21 : 0;
}

int knob_protocol(unsigned inst, unsigned fkt)
{
    if (inst == 0x03 && (fkt == 0xc46 || fkt == 0xc47 || fkt == 0xc4f))
        return KNOB_CCS35UP;
    if (inst == 0x01 && (fkt == 0xc10 || fkt == 0xc20))
        return KNOB_OLDER;
    return 0;
}

int knob_feed(struct knob_dec* d, unsigned fblock, unsigned inst, unsigned fkt, unsigned op, const unsigned char* p,
              unsigned n, struct knob_event* out, int max)
{
    int k = 0, proto;
    unsigned i;
    if (fblock != FB_CONTROLLER || op != 0xc || !p)
        return 0;
    proto = knob_protocol(inst, fkt);
    if (!proto)
        return 0;
    if (!d->proto)
        d->proto = proto;   /* the first heard is kept: a controller speaking both counts nothing twice */
    if (proto != d->proto)
        return 0;
    if (fkt == 0xc46 && n >= 5) {
        const int pos = (p[1] << 8) | p[2];
        if (d->pos >= 0 && pos != d->pos)
            add(out, max, &k, KNOB_TURN, 0, 0, steps(pos, d->pos), 0);
        d->pos = pos;
        tilt(clock_tilt(p[4]), &d->tilt, out, max, &k);
        if ((p[3] != 0) != d->push) {
            d->push = p[3] != 0;
            add(out, max, &k, KNOB_KEY, 23, d->push, 0, 0);
        }
    } else if ((fkt == 0xc47 || fkt == 0xc4f) && n >= 1) {
        for (i = 0; i < n && i < KNOB_SLOTS; ++i) {
            int down;
            if (p[i] >= 1 && p[i] <= 3)
                down = 1;
            else if (p[i] == 0 || p[i] == 4)
                down = 0;
            else
                continue;   /* 7: no information */
            if (down != d->keys[i]) {
                d->keys[i] = (unsigned char)down;
                add(out, max, &k, KNOB_SLOT, (int)i, down, 0, (int)i);
            }
        }
    } else if (fkt == 0xc10 && n >= 7) {
        const int pos = (p[3] << 8) | p[4];
        if (p[2] == 0xff || p[5] != 0x1e) {
            d->old_pos = -1;
            return k;
        }
        if (p[6] || d->old_pos < 0) {   /* re-based (only the overflow flag re-bases: the counter changes always) */
            d->old_pos = pos;
            return k;
        }
        if (pos != d->old_pos)
            add(out, max, &k, KNOB_TURN, 0, 0, steps(pos, d->old_pos), 0);
        d->old_pos = pos;
    } else if (fkt == 0xc20 && n >= 7) {
        const int down = p[3] != 0;
        if (p[2] == 0xff || p[3] > 2)
            return k;
        if (p[5] == 0x1e) {
            if (p[6] == 1 && down != d->old_push) {
                d->old_push = down;
                add(out, max, &k, KNOB_KEY, 23, down, 0, 0);
            }
        } else if (p[5] == 0x1d) {
            tilt(down && p[4] ? bit_tilt(p[4]) : 0, &d->old_tilt, out, max, &k);
        } else if (p[5] == 0x00) {
            for (i = 0; i < KNOB_SLOTS; ++i)
                if (p[6] == (1u << i) && down != d->old_keys[i]) {
                    d->old_keys[i] = (unsigned char)down;
                    add(out, max, &k, KNOB_SLOT, (int)i, down, 0, p[6]);
                }
            if (p[6] && (p[6] & (p[6] - 1)) == 0 && p[6] >= (1u << KNOB_SLOTS))
                add(out, max, &k, KNOB_SLOT, -1, down, 0, p[6]);   /* a key past the table: logged only */
        }
    }
    return k;
}

/* ---- the head unit's vMOST library ---- */

struct vmost_out {   /* as vmostctl builds a message: 24 bytes on 32-bit ARM */
    uint16_t addr;
    uint8_t fblock, inst;
    uint16_t fkt, reserved;
    uint32_t op;
    uint16_t len, reserved2;
    const uint8_t* data;
    uint32_t channel;
};

typedef void (*vmost_cb)(void* msg, void* user);
static struct {
    void* lib;
    int (*connect)(vmost_cb, void*, int);
    int (*shadow_register)(uint8_t, uint8_t);
    int (*shadow_deregister)(uint8_t, uint8_t);
    int (*fd_get)(int*);
    int (*process)(void);
    int (*disconnect)(void);
    int (*send)(void*);
    int (*reg)(uint8_t, uint8_t);     /* vmostFblockRegister: a block's owner (optional: the car's sound only) */
    int (*dereg)(uint8_t, uint8_t);
    const volatile int* connected;   /* the library's own state, when it exports it */
    int open;
} V;

static int is_socket(const char* p)
{
    struct stat st;
    return !stat(p, &st) && S_ISSOCK(st.st_mode);
}

static int sym(const char* name, void* fn)
{
    void* p = dlsym(V.lib, name);
    memcpy(fn, &p, sizeof(p));
    return p != 0;
}

/* loaded once and kept until the program ends (the library has static state and GLib objects) */
static int vmost_load(void)
{
    int ok;
    if (V.lib)
        return 0;
    if (!is_socket("/var/run/vmost_sockstream") && !is_socket("/tmp/vmost_sockstream")) {
        say("knob: no vmostd socket (/var/run or /tmp/vmost_sockstream): the controller is not read");
        return -1;
    }
    {   /* the EntryEvo's own programs find it through their RPATH, /usr/lib:/usr/local/lib (vmostAuxInUSB): it is not
         * in /usr/lib on the bench (2026-12-09), so /usr/local/lib by its path too */
        static const char* const where[] = {"libvmostclient.so.1", "/usr/local/lib/libvmostclient.so.1",
                                            "/usr/lib/libvmostclient.so.1"};
        unsigned i;
        for (i = 0; i < sizeof(where) / sizeof(where[0]) && !V.lib; ++i) {
            V.lib = dlopen(where[i], RTLD_NOW | RTLD_LOCAL);
            if (V.lib)
                say("knob: %s opened", where[i]);
            else
                say("knob: %s", dlerror());
        }
        if (!V.lib)
            return -1;
    }
    ok = sym("vmostConnect", &V.connect);
    ok &= sym("vmostFblockShadowRegister", &V.shadow_register);
    ok &= sym("vmostFblockShadowDeregister", &V.shadow_deregister);
    ok &= sym("vmostFileDescriptorGet", &V.fd_get);
    ok &= sym("vmostProcessMessages", &V.process);
    ok &= sym("vmostDisconnect", &V.disconnect);
    ok &= sym("vmostMostMsgSend", &V.send);
    if (!ok) {
        say("knob: libvmostclient.so.1 lacks a function: the controller is not read");
        dlclose(V.lib);
        V.lib = 0;
        return -1;
    }
    /* the registration of a block's owner, as vmostctl -f does (int (uint8_t fblock, uint8_t instance), named in
     * AramayisAntonyan's EntryNav2 fork, tools/car_test.cpp): only the car's sound uses it, nothing needs it else */
    if (!sym("vmostFblockRegister", &V.reg) || !sym("vmostFblockDeregister", &V.dereg))
        V.reg = 0, V.dereg = 0;
    V.connected = (const volatile int*)dlsym(V.lib, "connected");
    say("knob: libvmostclient.so.1 loaded%s", V.connected ? "" : " (no 'connected' symbol)");
    return 0;
}

/* the connection still holds: ours, and the library's own when it says */
static int linked(void)
{
    return V.open && (!V.connected || *V.connected);
}

static int get_fb(uint8_t fblock, uint8_t inst, uint16_t fkt, const uint8_t* data, uint16_t len)
{
    static const uint8_t none[4];
    struct vmost_out m;
    memset(&m, 0, sizeof(m));
    m.addr = 0xffff;
    m.fblock = fblock;
    m.inst = inst;
    m.fkt = fkt;
    m.op = 1;   /* Get: a read */
    m.data = data ? data : none;
    m.len = len;
    return linked() ? V.send(&m) : -1;
}

static int get(uint8_t inst, uint16_t fkt)
{
    return get_fb(FB_CONTROLLER, inst, fkt, 0, 0);
}

/* The car's audio routing, read only (FBlock 0x03 ConnectionMaster, instance 0, as Jiraiya43's audio_routes.hpp
 * describes it): a copy of its messages (the HMI's builds and their answers), and its table of the connections built
 * (HighSyncConnectionTableExt 0xC03, Get [PosX 0][PosY 0]; the Status is [PosX][PosY] then {connection u16, status u8})
 * read every 5 s; logged when it changes. Which source the car plays, for the sound of CarPlay. */
#define FB_CONNECTION_MASTER 0x03
static unsigned char g_table[256];
static unsigned g_table_len, g_cm_logged;

static void connection_master(uint16_t fkt, uint32_t op, const uint8_t* data, uint16_t len)
{
    char line[3 * 64 + 1];
    unsigned j;
    if (fkt == 0xc03 && op == 0xc) {
        if (len == g_table_len && !memcmp(g_table, data, len < sizeof(g_table) ? len : sizeof(g_table)))
            return;   /* unchanged */
        g_table_len = len;
        memcpy(g_table, data, len < sizeof(g_table) ? len : sizeof(g_table));
        line[0] = 0;
        for (j = 2; j + 3 <= len && j < 2 + 3 * 60; j += 3)
            snprintf(line + strlen(line), sizeof(line) - strlen(line), " %03x/%02x", (data[j] << 8) | data[j + 1],
                     data[j + 2]);
        say("audio routes: connections built (connection/status):%s", len > 2 ? line : " none");
        return;
    }
    if (g_cm_logged++ >= 300)
        return;
    line[0] = 0;
    for (j = 0; j < len && j < 64; ++j)
        snprintf(line + 3 * j, 4, " %02x", data[j]);
    say("audio routes: ConnectionMaster function 0x%03x operation 0x%x, %u bytes:%s", fkt, (unsigned)op, len, line);
}

static void queue(const char* line);

/* ---- the volume bar over CarPlay, and the radio panel's previous / next keys ---- */

#define FB_AUDIO_MASTER 0x20   /* the level: 0xC08 (cp_volume.c) */
#define FB_CENTRE 0x15         /* instance 0x0C the centre stack: 0xC04 the audio knob pressed, 0xC07 1 previous, */
#define CENTRE_INST 0x0c       /* 2 next, 0 released (oguzkarcan's change #47, seen on an F20) */

static struct volume_state g_volume;
static int g_panel_key;   /* the panel's key held, as sent to CarPlay (0: none) */

static void volume_word(int pct)
{
    const int word = airplay_in_call() ? VOL_PHONE : audio_prompt_sounding() ? VOL_NAVIGATION : VOL_ENTERTAINMENT;
    if (screen_picture())   /* else iDrive's own screen and bar */
        volume_bar_show(pct, word, g_volume.muted);
}

static void volume_message(const uint8_t* data, uint16_t len)
{
    int pct;
    if (volume_feed(&g_volume, data, len, ms_now(), &pct))
        volume_word(pct);
}

static void centre_message(uint16_t fkt, const uint8_t* data, uint16_t len)
{
    char l[24];
    int pct, key;
    if (!len)
        return;
    if (fkt == 0xc04 && data[0] == 1) {
        if (volume_mute(&g_volume, &pct))
            volume_word(pct);
        return;
    }
    if (fkt != 0xc07 || data[0] > 2)
        return;
    key = data[0] == 1 ? 88 : data[0] == 2 ? 87 : 0;   /* previous, next (cp_input.c's media keys) */
    if (key && !source_held(0))   /* the radio or another source plays: the panel's keys are its own */
        key = 0;
    if (key == g_panel_key)
        return;
    if (g_panel_key) {
        snprintf(l, sizeof(l), "K %d 0", g_panel_key);
        queue(l);
    }
    if (key) {
        snprintf(l, sizeof(l), "K %d 1", key);
        queue(l);
        say("knob: radio panel %s: to CarPlay", key == 87 ? "next" : "previous");
    }
    g_panel_key = key;
}

/* ---- the steering wheel's thumbwheel: the previous / next track ---- */

/* ControlElementsMFL 15.02, as Jiraiya43 documents it (entrynav2-android-auto; no code of that project is used here):
 * 0xC30, one byte: 0x7F at rest and 0xFF no information, below 0x7F next, above previous (the way iDrive skips with
 * Bluetooth audio). One turn comes as several statuses with rests between. iDrive scrolls the cluster's lists with the
 * same wheel: they open from the phone (0x400), voice (0x512) or MODE (0x513) buttons, or during a call, and close by
 * themselves some seconds after the last turn or press. How long each stays open is as oguzkarcan's EntryNav2-CarPlay
 * found it in the cluster app (its issue #75; facts only, no code of that project is used here): a turn of the wheel
 * after that never opens one again. */
#define WHEEL_INST 0x02
#define WHEEL_STILL_MS 400    /* a new turn: after this long without a step */
#define WHEEL_PHONE_MS 4000
#define WHEEL_CALL_MS 3000
#define WHEEL_MODE_MS 10000
#define WHEEL_VOICE_MS 12000   /* the voice menu closes when the speech ends, which is not seen here */
#define WHEEL_MARGIN_MS 500    /* a turn just after the closing changes no track, and keeps nothing open either */

static const uint16_t WHEEL_FKTS[] = {0x400, 0x512, 0x513, 0xc30, 0xc31};
static long long g_wheel_step;   /* the last step */
static long long g_wheel_list;   /* until when the cluster keeps the list open */
static long long g_wheel_open;   /* how long it does after each use */

static void wheel_message(uint16_t fkt, const uint8_t* data, uint16_t len)
{
    const long long now = ms_now();
    int moving, key;
    char l[24];
    if (!len)
        return;
    if (fkt == 0x400 || fkt == 0x512 || fkt == 0x513) {
        if (data[0] != 0 && data[0] != 0xff) {   /* pressed: the list opens */
            g_wheel_open = fkt == 0x400 ? WHEEL_PHONE_MS : fkt == 0x513 ? WHEEL_MODE_MS : WHEEL_VOICE_MS;
            g_wheel_list = now + g_wheel_open;
        } else if (fkt == 0x400 && now < g_wheel_list) {   /* the phone key held: the car counts from its release */
            g_wheel_list = now + g_wheel_open;
        }
        return;
    }
    if (fkt == 0xc31) {   /* the wheel pressed: iDrive's */
        if (now < g_wheel_list)
            g_wheel_list = now + g_wheel_open;
        return;
    }
    if (fkt != 0xc30 || data[0] == 0x7f || data[0] == 0xff)
        return;
    moving = g_wheel_step && now - g_wheel_step < WHEEL_STILL_MS;
    g_wheel_step = now;
    if (airplay_in_call()) {   /* the call's list */
        g_wheel_open = WHEEL_CALL_MS;
        g_wheel_list = now + WHEEL_CALL_MS;
        return;
    }
    if (now < g_wheel_list) {
        g_wheel_list = now + g_wheel_open;
        return;
    }
    if (moving || now < g_wheel_list + WHEEL_MARGIN_MS || !source_held(0))
        return;
    key = data[0] < 0x7f ? 87 : 88;   /* next, previous (cp_input.c's media keys) */
    snprintf(l, sizeof(l), "K %d 1", key);
    queue(l);
    snprintf(l, sizeof(l), "K %d 0", key);
    queue(l);
    say("knob: thumbwheel %s: to CarPlay", key == 87 ? "next" : "previous");
}

/* ---- reading ---- */

static pthread_t g_thread;
static int g_on, g_forward;
static volatile int g_live = 1;           /* the events to CarPlay now (0 while the head unit has its own screen) */
static volatile long long g_hold_since;   /* the push held since, while CarPlay is hidden */
static struct knob_dec g_dec;
static unsigned long long g_msgs, g_e5, g_events;
static unsigned g_other;
static unsigned g_logged;

/* the key lines go to CarPlay from a thread of their own: the vMOST thread only reads, so that vmostd never waits on
 * this program while a send to the iPhone is slow (64 lines queued at most; more are dropped and counted) */
static pthread_mutex_t g_qm = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_qc = PTHREAD_COND_INITIALIZER;
static char g_q[64][24];
static unsigned g_qhead, g_qtail, g_qdropped;
static pthread_t g_sender;
static int g_sender_on;

static void queue(const char* l)
{
    pthread_mutex_lock(&g_qm);
    if (g_qtail - g_qhead < 64) {
        snprintf(g_q[g_qtail % 64], sizeof(g_q[0]), "%s", l);
        ++g_qtail;
        pthread_cond_signal(&g_qc);
    } else {
        ++g_qdropped;
    }
    pthread_mutex_unlock(&g_qm);
}

static volatile int g_run;          /* the reader */
static volatile int g_send_run;     /* the sender of the key lines */
/* who wants the reader: the session's screen (the controller) and the car's sound (the source, cp_source_evo.c) */
static volatile int g_screen_user, g_audio_user;
static int g_source_on, g_source_tried;   /* the reader's thread only */

/* a key line from another part (the steering wheel keys that reach CarPlay's source, cp_source_evo.c): the same queue,
 * so the vMOST reader never waits for AirPlay */
void knob_key(const char* line)
{
    queue(line);
}

static void* sender_thread(void* arg)
{
    char l[24];
    (void)arg;
    pthread_mutex_lock(&g_qm);
    for (;;) {
        while (g_qhead == g_qtail && g_send_run)
            pthread_cond_wait(&g_qc, &g_qm);
        if (g_qhead == g_qtail)
            break;   /* stopped and empty */
        memcpy(l, g_q[g_qhead % 64], sizeof(l));
        ++g_qhead;
        pthread_mutex_unlock(&g_qm);
        if (!strcmp(l, "SHOW"))   /* the push held while hidden: CarPlay back */
            airplay_screen_back();
        else
            input_line(l);
        pthread_mutex_lock(&g_qm);
    }
    pthread_mutex_unlock(&g_qm);
    return 0;
}

static void event(const struct knob_event* e)
{
    char l[48];
    ++g_events;
    if (g_logged < 300) {
        ++g_logged;
        if (e->kind == KNOB_TURN)
            say("knob: turned %+d", e->delta);
        else if (e->kind == KNOB_KEY)
            say("knob: %s %s", e->code == 23 ? "push" : e->code == 19 ? "tilt up" : e->code == 20 ? "tilt down"
                : e->code == 21 ? "tilt left" : "tilt right", e->down ? "down" : "up");
        else
            say("knob: key %s %s (byte or bit 0x%02x)", knob_slot_name(e->code), e->down ? "down" : "up", e->raw);
    }
    if (!g_forward || !g_live)   /* iDrive's: the driver's hand on the head unit (cp_source_evo.c) */
        source_input(ms_now(), 1);
    if (!g_forward)
        return;
    if (!g_live) {   /* hidden: only the push is watched, for its 2 s hold (knob_thread) */
        if (e->kind == KNOB_KEY && e->code == 23)
            g_hold_since = e->down ? ms_now() : 0;
        return;
    }
    if (e->kind == KNOB_TURN)
        snprintf(l, sizeof(l), "R 65536 %d", e->delta);
    else if (e->kind == KNOB_KEY)
        snprintf(l, sizeof(l), "K %d %d", e->code, e->down);
    else if (e->code == 1)   /* BACK */
        snprintf(l, sizeof(l), "K 4 %d", e->down);
    else if (e->code == 0)   /* MENU: CarPlay's home */
        snprintf(l, sizeof(l), "K 3 %d", e->down);
    else {
        source_input(ms_now(), 1);   /* a key left to iDrive (MEDIA, RADIO, ...) */
        return;
    }
    source_input(ms_now(), 0);
    queue(l);
}

/* ---- the car's sound: CarPlay's source on this connection (cp_source_evo.c) ---- */

static int source_send(const struct source_msg* sm)
{
    static const uint8_t none[4];
    struct vmost_out m;
    memset(&m, 0, sizeof(m));
    m.addr = sm->addr;
    m.fblock = sm->fblock;
    m.inst = sm->inst;
    m.fkt = sm->fkt;
    m.op = sm->op;
    m.data = sm->data && sm->len ? sm->data : none;
    m.len = sm->len;
    return linked() ? V.send(&m) : -1;
}

/* the factory CARPLAY running (a unit with Wi-Fi): its source is its own, ours is not registered */
static int factory_carplay(void)
{
    DIR* d = opendir("/proc");
    struct dirent* e;
    int found = 0;
    if (!d)
        return 0;
    while (!found && (e = readdir(d))) {
        char p[300], c[32];
        int n;
        if (e->d_name[0] < '1' || e->d_name[0] > '9')
            continue;
        snprintf(p, sizeof(p), "/proc/%.200s/comm", e->d_name);
        n = file_read(p, c, sizeof(c) - 1);
        if (n > 0) {
            c[n] = 0;
            found = !strcmp(c, "CARPLAY\n") || !strcmp(c, "CARPLAY");
        }
    }
    closedir(d);
    return found;
}

/* on the reader's loop: the source registered while the sound wants it, given back once it does not */
static void source_follow(void)
{
    if (g_audio_user && !g_source_on && !g_source_tried && linked()) {
        int rc;
        g_source_tried = 1;
        if (!V.reg) {
            say("source: vmostFblockRegister is not in libvmostclient.so.1: CarPlay's sound stays off the car's routing");
            return;
        }
        if (factory_carplay()) {
            say("source: the factory CARPLAY runs (a unit with Wi-Fi): 24.70 is its own, ours not registered");
            return;
        }
        rc = V.reg(0x24, 0x70);
        say("source: registered as AuxiliaryInput 24.70 (CarPlay's source): %s (%d)", rc ? "REFUSED" : "ok", rc);
        if (rc)
            return;
        source_init(source_send);
        g_source_on = 1;
    }
    if (g_source_on)
        source_tick(ms_now());
    if (g_source_on && !g_audio_user && !source_busy()) {
        const int rc = linked() ? V.dereg(0x24, 0x70) : -1;
        say("source: AuxiliaryInput 24.70 given back: %s (%d)", rc ? "failed" : "ok", rc);
        g_source_on = 0;
    }
}

static void message(void* msg, void* user)
{
    const uint8_t* b = (const uint8_t*)msg;
    struct knob_event ev[16];
    uint16_t fkt, len;
    uint32_t op;
    const uint8_t* data;
    int n, i;
    (void)user;
    ++g_msgs;
    if (!b)
        return;
    memcpy(&fkt, b + 4, 2);
    memcpy(&op, b + 8, 4);
    memcpy(&len, b + 12, 2);
    memcpy(&data, b + 16, sizeof(data));
    if (len > 4096 || (len && !data))
        return;
    if (g_source_on) {
        struct source_msg sm;
        memcpy(&sm.addr, b, 2);
        sm.fblock = b[2];
        sm.inst = b[3];
        sm.fkt = fkt;
        sm.op = op;
        sm.len = len;
        sm.data = data;
        source_message(&sm, ms_now());
    }
    if (b[2] == FB_CONNECTION_MASTER && b[3] == 0x00) {
        connection_master(fkt, op, data, len);
        return;
    }
    if (b[2] == FB_AUDIO_MASTER && b[3] == 0x00) {
        if (fkt == 0xc08 && op == 0xc)
            volume_message(data, len);
        return;
    }
    if (b[2] == FB_CENTRE && b[3] == CENTRE_INST) {
        if (op == 0xc)
            centre_message(fkt, data, len);
        return;
    }
    if (b[2] == FB_CENTRE && b[3] == WHEEL_INST) {
        if (op == 0xc)
            wheel_message(fkt, data, len);
        return;
    }
    if (b[2] != FB_CONTROLLER)
        return;
    /* every message but the turns (those: the first 12), 400 at most: which function brings the push and the keys
     * (the bench 2026-12-09 sent only turns, 0xc10) */
    ++g_e5;
    if ((fkt != 0xc10 && g_other++ < 400) || g_e5 <= 12) {
        char hex[3 * 16 + 1];
        unsigned j;
        hex[0] = 0;
        for (j = 0; j < len && j < 16; ++j)
            snprintf(hex + 3 * j, 4, " %02x", data[j]);
        say("knob: E5.%02x function 0x%03x operation %u, %u bytes:%s", b[3], fkt, (unsigned)op, len, hex);
    }
    n = knob_feed(&g_dec, b[2], b[3], fkt, op, data, len, ev, 16);
    for (i = 0; i < n; ++i)
        event(&ev[i]);
}

static void* knob_thread(void* arg)
{
    static const uint8_t INSTANCES[] = {0x01, 0x03, 0x05};   /* NavStartup 01, HmiMain3D 03 and 05 (Jiraiya43) */
    uint8_t registered[3];
    int nreg = 0, fd = -1, older = 0, rc, cm_registered = 0, sasm_registered = 0;
    int volume_registered = 0, centre_registered = 0, wheel_registered = 0;
    long long table_at = 0;
    unsigned i;
    long long asked;
    (void)arg;
    rc = V.connect(message, 0, 0);
    if (rc) {
        say("knob: vmostd refused the connection (%d)", rc);
        return 0;
    }
    V.open = 1;
    if (!V.fd_get(&fd) && fd >= 0)
        fcntl(fd, F_SETFD, fcntl(fd, F_GETFD) | FD_CLOEXEC);
    for (i = 0; i < sizeof(INSTANCES); ++i) {
        rc = linked() ? V.shadow_register(FB_CONTROLLER, INSTANCES[i]) : -1;
        say("knob: copy of E5.%02x: %s (%d)", INSTANCES[i], rc ? "refused" : "on", rc);
        if (!rc)
            registered[nreg++] = INSTANCES[i];
    }
    {   /* the car's audio routing, read only */
        static const uint8_t whole[2] = {0, 0};
        rc = linked() ? V.shadow_register(FB_CONNECTION_MASTER, 0x00) : -1;
        say("knob: copy of the audio routing (03.00): %s (%d)", rc ? "refused" : "on", rc);
        if (!rc)
            cm_registered = 1;
        say("audio routes: table read: %s", get_fb(FB_CONNECTION_MASTER, 0x00, 0xc03, whole, 2) ? "refused" : "sent");
        table_at = ms_now();
        /* the audio stream manager's answers (AUDIO_ALLOCATE 0x200 for an Allocate of CarPlay's source): vmostd hands
         * them only to a shadow of F3.08 (car 2026-12-11: no answer seen in 3 s without it, three times) */
        sasm_registered = linked() && !V.shadow_register(0xf3, 0x08);
        say("knob: copy of the audio stream manager (f3.08): %s", sasm_registered ? "on" : "refused");
    }
    {   /* the volume level and the radio panel's keys: copies, and reads that change nothing (vmostd forwards a status
         * only once it was asked for; the car refuses this read of the level and then sends each change all the same) */
        static const uint8_t record[2] = {1, 0};
        volume_registered = linked() && !V.shadow_register(FB_AUDIO_MASTER, 0x00);
        centre_registered = linked() && !V.shadow_register(FB_CENTRE, CENTRE_INST);
        say("knob: copy of the volume level (20.00): %s; of the radio panel (15.0c): %s",
            volume_registered ? "on" : "refused", centre_registered ? "on" : "refused");
        volume_reset(&g_volume, ms_now());
        g_panel_key = 0;
        if (volume_registered)
            say("knob: read of 20.00 function 0xc08: %s",
                get_fb(FB_AUDIO_MASTER, 0x00, 0xc08, record, 2) ? "refused" : "sent");
        if (centre_registered) {
            get_fb(FB_CENTRE, CENTRE_INST, 0xc04, 0, 0);
            get_fb(FB_CENTRE, CENTRE_INST, 0xc07, 0, 0);
        }
        wheel_registered = linked() && !V.shadow_register(FB_CENTRE, WHEEL_INST);
        say("knob: copy of the steering wheel (15.02): %s", wheel_registered ? "on" : "refused");
        g_wheel_step = g_wheel_list = 0;
        if (wheel_registered)
            for (i = 0; i < sizeof(WHEEL_FKTS) / sizeof(WHEEL_FKTS[0]); ++i)
                get_fb(FB_CENTRE, WHEEL_INST, WHEEL_FKTS[i], 0, 0);
    }
    if (nreg) {
        static const uint16_t F[] = {0xc46, 0xc47, 0xc4f};
        for (i = 0; i < 3; ++i)
            say("knob: read of E5.03 function 0x%03x: %s", F[i], get(0x03, F[i]) ? "refused" : "sent");
    }
    asked = ms_now();
    if (!nreg || fd < 0)
        say("knob: no copy of the controller's messages: not read");
    else
        say("knob: the controller's messages are copied (the head unit keeps getting them)");
    while ((nreg || cm_registered) && fd >= 0 && g_run && !g_stop) {
        struct pollfd pf;
        if (!linked()) {
            say("knob: the vMOST library closed its connection itself");
            break;
        }
        pf.fd = fd;
        pf.events = POLLIN;
        pf.revents = 0;
        rc = poll(&pf, 1, 100);
        if (rc < 0 && errno != EINTR)
            break;
        if (rc > 0 && (pf.revents & (POLLERR | POLLHUP | POLLNVAL))) {
            say("knob: vmostd closed the connection");
            break;
        }
        if (rc > 0 && (pf.revents & POLLIN) && V.process()) {
            say("knob: vMOST reading interrupted");
            break;
        }
        source_follow();
        if (g_hold_since && !g_live && ms_now() - g_hold_since >= 2000) {
            g_hold_since = 0;
            say("knob: push held 2 s: CarPlay back");
            queue("SHOW");
        }
        /* every second while CarPlay has the speakers: the car's mute shows there */
        if (ms_now() - table_at >= (source_held(0) ? 1000 : 5000)) {
            static const uint8_t whole[2] = {0, 0};
            table_at = ms_now();
            get_fb(FB_CONNECTION_MASTER, 0x00, 0xc03, whole, 2);
        }
        if (!older && !g_dec.proto && ms_now() - asked >= 2000) {   /* CCS35up silent: the older protocol too */
            older = 1;
            say("knob: no CCS35up message in 2 s: reading the older protocol (E5.01 0xc10, 0xc20) too");
            say("knob: read of E5.01 function 0xc10: %s", get(0x01, 0xc10) ? "refused" : "sent");
            say("knob: read of E5.01 function 0xc20: %s", get(0x01, 0xc20) ? "refused" : "sent");
        }
    }
    if (g_source_on) {   /* the reader ends with the source still registered (a stop without car_audio_stop) */
        if (linked())
            say("source: AuxiliaryInput 24.70 given back at the reader's end: %s", V.dereg(0x24, 0x70) ? "failed" : "ok");
        g_source_on = 0;
    }
    if (g_forward && (g_dec.push || g_dec.old_push))   /* nothing left held in CarPlay */
        queue("K 23 0");
    for (i = 0; i < (unsigned)nreg; ++i)
        if (linked())
            V.shadow_deregister(FB_CONTROLLER, registered[i]);
    if (cm_registered && linked())
        V.shadow_deregister(FB_CONNECTION_MASTER, 0x00);
    if (sasm_registered && linked())
        V.shadow_deregister(0xf3, 0x08);
    if (volume_registered && linked())
        V.shadow_deregister(FB_AUDIO_MASTER, 0x00);
    if (centre_registered && linked())
        V.shadow_deregister(FB_CENTRE, CENTRE_INST);
    if (wheel_registered && linked())
        V.shadow_deregister(FB_CENTRE, WHEEL_INST);
    if (linked())
        V.disconnect();   /* once, and only while the library still holds the connection */
    V.open = 0;
    say("knob: off (%llu vMOST messages, %llu of the controller, %llu events; protocol %s)", g_msgs, g_e5, g_events,
        g_dec.proto == KNOB_CCS35UP ? "CCS35up" : g_dec.proto == KNOB_OLDER ? "older CCS" : "none heard");
    return 0;
}

static void knob_stop_sender(void);

static int start(int forward)
{
    if (g_on)
        return 0;
    if (vmost_load())
        return -1;
    knob_reset(&g_dec);
    g_table_len = 0;
    g_cm_logged = 0;
    g_msgs = g_e5 = g_events = 0;
    g_other = 0;
    g_logged = 0;
    g_forward = forward;
    g_live = 1;
    g_hold_since = 0;
    g_qhead = g_qtail = g_qdropped = 0;
    g_run = 1;
    g_send_run = 1;
    g_source_on = g_source_tried = 0;
    g_sender_on = forward && !pthread_create(&g_sender, 0, sender_thread, 0);
    if (pthread_create(&g_thread, 0, knob_thread, 0)) {
        knob_stop_sender();
        return -1;
    }
    g_on = 1;
    return 0;
}

static void knob_stop_sender(void)
{
    g_send_run = 0;
    if (!g_sender_on)
        return;
    pthread_mutex_lock(&g_qm);
    pthread_cond_signal(&g_qc);
    pthread_mutex_unlock(&g_qm);
    pthread_join(g_sender, 0);
    g_sender_on = 0;
    if (g_qdropped)
        say("knob: %u key lines dropped (CarPlay took them too slowly)", g_qdropped);
}

static void reader_stop(void)
{
    struct timespec t;
    if (!g_on)
        return;
    g_run = 0;
    clock_gettime(CLOCK_REALTIME, &t);
    t.tv_sec += 3;
    if (pthread_timedjoin_np(g_thread, 0, &t))   /* a library call that never returns must not hold the program */
        say("knob: the controller reader did not end within 3 s: left to the end of the program");
    knob_stop_sender();   /* after the reader: its last line (push released) goes out too */
    g_on = 0;
}

void knob_stop(void)
{
    if (!g_on)
        return;
    g_screen_user = 0;
    if (g_audio_user) {   /* the car's sound keeps the reader: only the controller leaves CarPlay */
        if (g_forward && (g_dec.push || g_dec.old_push))
            queue("K 23 0");   /* nothing left held in CarPlay */
        g_forward = 0;
        g_hold_since = 0;
        knob_stop_sender();
        say("knob: the controller no longer to CarPlay (the vMOST reader stays on for the car's sound)");
        return;
    }
    reader_stop();
}

/* the car's sound (cp_audio.c, --car-audio): the reader on for CarPlay's source, with or without the screen */
int car_audio_start(void)
{
    g_audio_user = 1;
    if (g_on)
        return 0;
    if (start(0)) {
        g_audio_user = 0;
        return -1;
    }
    say("source: the vMOST reader on for the car's sound");
    return 0;
}

/* the source registered and answering (the reader's) */
int car_audio_ready(void)
{
    return g_on && g_source_on;
}

/* the routes given back (5 s at most), the source deregistered, the reader stopped unless the screen still has it */
void car_audio_stop(void)
{
    long long end;
    if (!g_audio_user)
        return;
    source_want(0, 0);
    source_want(1, 0);
    source_want(2, 0);
    end = ms_now() + 5000;
    while (g_on && g_source_on && source_busy() && ms_now() < end)
        usleep(50000);
    if (g_on && g_source_on && source_busy())
        say("source: the routes not given back within 5 s: left to the car");
    g_audio_user = 0;
    end = ms_now() + 1500;
    while (g_on && g_source_on && ms_now() < end)
        usleep(50000);
    if (!g_screen_user)
        reader_stop();
}

/* the events to CarPlay (1) or only watched for the push held 2 s (0: the head unit has its own screen) */
void knob_forward(int on)
{
    g_hold_since = 0;
    g_live = on;
}

void knob_start(void)
{
    g_screen_user = 1;
    if (g_on) {   /* the reader runs for the car's sound: the controller joins it */
        if (!g_forward) {
            pthread_mutex_lock(&g_qm);
            g_qhead = g_qtail = g_qdropped = 0;
            pthread_mutex_unlock(&g_qm);
            g_send_run = 1;
            g_live = 1;
            g_hold_since = 0;
            g_sender_on = !pthread_create(&g_sender, 0, sender_thread, 0);
            g_forward = 1;
        }
        say("knob: on (the controller to CarPlay while its picture is on the screen; reader shared with the sound)");
        return;
    }
    if (!start(1))
        say("knob: on (the controller to CarPlay while its picture is on the screen)");
}

void knob_start_probe(void)
{
    if (!start(0))
        say("knob: reading the iDrive controller (read only)");
}

int knob_probe(int seconds)
{
    long long end = ms_now() + seconds * 1000LL;
    say("knob: reading the iDrive controller for %d s (read only)", seconds);
    if (start(0))
        return -1;
    while (!g_stop && ms_now() < end)
        usleep(100000);
    knob_stop();
    return 0;
}

/* ---- --vmost-watch SECONDS: the car's audio conversation, read only ----
 * For the sound of CarPlay (the car's routing): copies of the messages of the FBlocks a source talks to when the car
 * plays it, while the driver plays the iPhone from the USB source: the ConnectionMaster (0x03), the AuxiliaryInput
 * (0x24, the USB player's and CarPlay's FBlock in MOST's numbering) and the supplier FBlocks 0xF0-0xFE (the head unit's
 * own, among them the audio stream manager the USB player and CarPlay ask a channel of). Copies, and one read every
 * 10 s of the ConnectionMaster's table of connections (0xC03, as the controller reader does): nothing else is sent.
 * Factory CARPLAY (bench copy, 2026-12-10): its source is AuxiliaryInput 0x24 instance 0x70; for the ConnectionMaster's
 * Allocate it asks SUP_AUDIO_STREAM_MGR, FBlock 0xF3 instance 0x08, function 0x200 (AUDIO_ALLOCATE) for the channels:
 * both watched here, 0xF3 up to instance 0x10. */
static unsigned long long g_watch_lines;

static void watch_message(void* msg, void* user)
{
    const uint8_t* b = (const uint8_t*)msg;
    uint16_t fkt, len, addr;
    uint32_t op;
    const uint8_t* data;
    char hex[3 * 48 + 1];
    unsigned j;
    (void)user;
    if (!b || g_watch_lines >= 8000)
        return;
    memcpy(&addr, b, 2);
    memcpy(&fkt, b + 4, 2);
    memcpy(&op, b + 8, 4);
    memcpy(&len, b + 12, 2);
    memcpy(&data, b + 16, sizeof(data));
    hex[0] = 0;
    for (j = 0; data && j < len && j < 48; ++j)
        snprintf(hex + 3 * j, 4, " %02x", data[j]);
    ++g_watch_lines;
    say("vmost: from %04x %02x.%02x function 0x%03x operation 0x%x, %u bytes:%s%s", addr, b[2], b[3], fkt, (unsigned)op,
        len, hex, len > 48 ? " ..." : "");
}

int vmost_watch(int seconds)
{
    static const uint8_t AUX[] = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e,
                                  0x0f, 0x10, 0x70, 0x82, 0x83};
    static const uint8_t whole[2] = {0, 0};   /* the table read: [PosX 0][PosY 0], the whole table */
    long long next_read;
    uint8_t regs[200][2];
    int nreg = 0, fd = -1, rc, i;
    unsigned fb, in;
    long long end = ms_now() + seconds * 1000LL;
    if (vmost_load())
        return -1;
    rc = V.connect(watch_message, 0, 0);
    if (rc) {
        say("vmost: vmostd refused the connection (%d)", rc);
        return -1;
    }
    V.open = 1;
    if (!V.fd_get(&fd) && fd >= 0)
        fcntl(fd, F_SETFD, fcntl(fd, F_GETFD) | FD_CLOEXEC);
#define WATCH(f, n)                                                                                                    \
    do {                                                                                                               \
        if (linked() && nreg < 200 && !V.shadow_register((uint8_t)(f), (uint8_t)(n))) {                                \
            regs[nreg][0] = (uint8_t)(f);                                                                              \
            regs[nreg][1] = (uint8_t)(n);                                                                              \
            ++nreg;                                                                                                    \
        }                                                                                                              \
    } while (0)
    WATCH(0x03, 0x00);
    for (i = 0; i < (int)sizeof(AUX); ++i)
        WATCH(0x24, AUX[i]);
    for (fb = 0xf0; fb <= 0xfe; ++fb)
        for (in = 0; in <= (fb == 0xf3 ? 0x10u : 5u); ++in)
            WATCH(fb, in);
#undef WATCH
    say("vmost: watching %d FBlock instances for %d s (copies; the ConnectionMaster's table read every 10 s)", nreg,
        seconds);
    next_read = 0;
    while (fd >= 0 && !g_stop && ms_now() < end) {
        struct pollfd pf;
        if (ms_now() >= next_read && linked()) {
            say("vmost: ConnectionMaster table read: %s",
                get_fb(FB_CONNECTION_MASTER, 0x00, 0xc03, whole, 2) ? "refused" : "sent");
            next_read = ms_now() + 10000;
        }
        if (!linked()) {
            say("vmost: the library closed its connection itself");
            break;
        }
        pf.fd = fd;
        pf.events = POLLIN;
        pf.revents = 0;
        rc = poll(&pf, 1, 100);
        if (rc < 0 && errno != EINTR)
            break;
        if (rc > 0 && (pf.revents & (POLLERR | POLLHUP | POLLNVAL))) {
            say("vmost: vmostd closed the connection");
            break;
        }
        if (rc > 0 && (pf.revents & POLLIN) && V.process()) {
            say("vmost: reading interrupted");
            break;
        }
    }
    if (linked()) {
        say("vmost: ConnectionMaster table read at the end: %s",
            get_fb(FB_CONNECTION_MASTER, 0x00, 0xc03, whole, 2) ? "refused" : "sent");
        end = ms_now() + 1000;
        while (fd >= 0 && linked() && ms_now() < end) {
            struct pollfd pf;
            pf.fd = fd;
            pf.events = POLLIN;
            pf.revents = 0;
            if (poll(&pf, 1, 100) > 0 && (pf.revents & POLLIN) && V.process())
                break;
        }
    }
    for (i = 0; i < nreg; ++i)
        if (linked())
            V.shadow_deregister(regs[i][0], regs[i][1]);
    if (linked())
        V.disconnect();
    V.open = 0;
    say("vmost: over (%llu messages logged)", g_watch_lines);
    return 0;
}
