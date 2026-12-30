/* entry_carplay: CarPlay's sound source for the EntryEvo's car audio (vMOST), as the factory CARPLAY is one.
 * SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 DeathWalkeR
 * Modified 2026 (contribution): RequestConnection 0xce5 answered as the factory CARPLAY does; the steering wheel arrows
 *   (TrackInformation 0x434) and voice button (AuxIn_CarPlayControllerInput 0xcd3) to CarPlay; every request but
 *   notifications logged.
 *
 * Without Wi-Fi the factory CARPLAY does not run (CARPLAY.service: ConditionPathExists=/tmp/startup-mgr/wlan), and with
 * it goes the source the car's ConnectionMaster connects to the speakers for CarPlay. What the factory CARPLAY does,
 * read in the bench's copy (2026-12-10, /opt/app/usr/MediaPlayer/bin/CARPLAY, its exported names):
 *   - it is AuxiliaryInput, FBlock 0x24, instance 0x70 (CSimAuxiliaryInput(0x70));
 *   - its sound starts with BuildHighSyncConnection (ConnectionMaster 0x03.00, function 0x053, StartResultAck
 *     [handle u16][connection u16]): 0x315 for the music (RcvAudioPrepare; not when its source 2 is allocated already),
 *     0x31A for the prompts, 0x319 for Siri; RemoveHighSyncConnection 0x054 when it stops;
 *   - the ConnectionMaster then asks the source: Allocate 0x101 (StartResult, op 2, [SrcNr]; another op type is an
 *     error), DeAllocate 0x102 ([SrcNr]), SourceActivity 0x103 ([SrcNr][Activity]);
 *   - for an Allocate of a source not allocated it asks the head unit's audio stream manager SUP_AUDIO_STREAM_MGR
 *     (FBlock 0xF3, instance 0x08) for the channels: AUDIO_ALLOCATE 0x200, StartResult [0x24][0x70][SrcNr][width],
 *     the width from its table by SrcNr 1..9: 4 4 4 2 2 4 2 4 4 (bytes a frame: 16-bit stereo or mono); the Result
 *     is [0x24][0x70][SrcNr][width][channels...] (STREAM_ALLOCATE_ResultCallback), and the Allocate's Result (op 0xC,
 *     to the asker's address) [SrcNr][SrcDelay 0][the channels, width bytes] (CStbAuxiliaryInput::CAllocate::result);
 *     a source already allocated is answered at once with the channels it has; one being allocated gets an error;
 *   - DeAllocate: AUDIO_DEALLOCATE 0x201 [0x24][0x70][SrcNr][the channels], then the Result [SrcNr];
 *   - SourceActivity: the Result repeats [SrcNr][Activity].
 * Here the same, every request and answer logged one line each (400 lines a run: the bench is to show which source
 * numbers and channels the car uses).
 * Compared on 2026-12-13 with oguzkarcan's EntryNav2-CarPlay (GPL-3.0-or-later, src/platform/audio_route.cpp and his
 * car visits, docs/CAR_VISIT.md sections 21-22): the same requests (0x03.00, 0x053 / 0x054, StartResultAck, [handle]
 * [connection]); final answers ResultAck 0xD, ErrorAck 0x9 or Error 0xF, the last two [handle][ErrorCode][ErrorInfo].
 * On his EntryNav2 without Wi-Fi (BMW's CarPlay not active) 0x31A was refused with ErrorCode 0x07 (parameter not
 * available, ErrorInfo 01 03 1a: the connection is not in that car's audio manager) and 0x315 got no answer in 12 s;
 * he did not register 0x24.0x70, which nobody owns there (the factory CARPLAY does not run): we do.
 * The routes: each wanted by an output of the sound (cp_audio.c), one request at a time. Before 0x315 is asked the
 * ConnectionMaster's table is read; once granted, read again: the one connection that left it is the source 0x315 took
 * the place of (the radio, the USB player), built again when CarPlay gives the music back (else 0x315 is removed), as
 * the driver picking it in iDrive does. A route leaving the table while held is another source the driver picked: it
 * is not asked again until its output starts anew. A route refused or not answered is not asked again either until
 * then; refused with ErrorCode 0x07 for its connection, it is not in this car: not asked again in this run. A build
 * not answered is removed all the same (granted late, it would keep the speakers). 0x31A and 0x319 are removed after
 * their prompt. source_refused() tells the sound at once that a route will not come (its output goes elsewhere).
 * One exception to "another source the driver picked", once a session (Jiraiya43's EntryNav2-Android-Auto, his issue
 * #393 and PR #411, written here from his description): iDrive brings its last source back by itself seconds into a
 * session (his car: the phone's Bluetooth audio built 3 s in, nothing touched, the music stopped at each start). 0x315
 * leaving the table within 30 s of the session's start with one new connection in its place, the driver's hand on
 * nothing that reaches iDrive since CarPlay last took the screen nor on anything at all in the last 5 s, no phone call:
 * iDrive's own doing. 0x315 is asked again 2 s later (unless the driver's hand comes meanwhile), and the source rebuilt
 * at the end is then that one. Not seen here, so taken for iDrive's: a touch on iDrive's own screen, its favourite keys,
 * the steering wheel's source key, a voice command, the audio knob; at most once a session.
 * Nothing here runs until the program is registered as the owner of 0x24.0x70 (cp_knob_evo.c, the head unit's library).
 * The vMOST messages come and go through cp_knob_evo.c's connection: source_message() from its reader, source_tick()
 * on its loop (its thread only), the send function back to it; source_want() and source_held() from the sound's threads. */
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "cp.h"

#define AUX_FB 0x24
#define AUX_INST 0x70
#define SASM_FB 0xf3
#define SASM_INST 0x08
#define CM_FB 0x03
#define CM_INST 0x00
#define F_ALLOCATE 0x101
#define F_DEALLOCATE 0x102
#define F_ACTIVITY 0x103
#define F_STREAM_ALLOC 0x200
#define F_STREAM_DEALLOC 0x201
#define F_BUILD 0x053
#define F_REMOVE 0x054
#define F_TABLE 0xc03
#define F_TRACK 0x434       /* TrackInformation: the steering wheel arrows */
#define F_CP_INPUT 0xcd3    /* AuxIn_CarPlayControllerInput: its PTT byte is the voice button */
#define F_REQCONN 0xce5     /* RequestConnection (BMW, read in the factory CARPLAY) */
#define F_FILEINFO 0xc9d    /* CurrentAudioFileInfo: the track's title, artist and album for the cluster and the HUD */
#define OP_GET 0x1
#define OP_STARTRESULT 0x2
#define OP_STARTRESULTACK 0x6
#define OP_ERRORACK 0x9
#define OP_PROCESSINGACK 0xa
#define OP_RESULT 0xc
#define OP_STATUS 0xc
#define OP_RESULTACK 0xd
#define OP_ERROR 0xf
#define SOURCES 9
#define ROUTES 3
#define MAX_CH 30            /* the channel list (CAllocate::result writes at most 0x1e bytes) */
#define MAX_TABLE 64
#define ANSWER_MS 15000      /* a build: CarPlay's 0x315 was seen granted after about 5 s (Jiraiya43's notes) */
#define STREAM_MS 3000       /* the audio stream manager's answer */
#define TABLE_MS 2000        /* a table read's answer */
#define LOG_LINES 400
#define RESTORE_MS 30000     /* iDrive's own source back: only this long after the session's start */
#define HAND_MS 5000         /* the driver's hand on anything this recently: the driver's choice */
#define REASK_MS 2000        /* 0x315 asked again this long after iDrive took it by itself */

static const uint8_t WIDTH[SOURCES] = {4, 4, 4, 2, 2, 4, 2, 4, 4};
static const uint16_t CONN[ROUTES] = {0x315, 0x31a, 0x319};
static const char* const WHAT[ROUTES] = {"music", "prompts", "Siri"};

enum { S_FREE, S_ALLOCATING, S_ALLOCATED, S_DEALLOCATING };
enum { R_IDLE, R_TABLE, R_ASKING, R_HELD, R_GIVING, R_CHECK };

struct route {
    int phase;
    int taken;                 /* left the table for another source (the driver's choice) */
    int stopped;               /* refused, unanswered or taken by another source: not asked until wanted anew */
    int absent;                /* refused as a connection this car does not have (ErrorCode 0x07): never asked again */
    int ever;                  /* granted before in this run: a later 0x07 is the car's state, not a missing route */
    uint16_t handle, target;   /* the request in flight: its handle (0: not taken by vmostd yet), what it is about */
    uint16_t fkt;
    long long since;
    unsigned table_wait;       /* R_TABLE: the table count to pass */
    int learn;                 /* 0x315 granted: the next table tells which source it replaced */
    unsigned seen_gen;
    long long reask_at;        /* taken by iDrive by itself: asked again from then */
    long long restored_at;     /* when that was seen */
    int reask;                 /* waiting to ask again */
};

static struct {
    source_send_fn send;
    unsigned lines;
    unsigned notes;                      /* the car's notification requests (0x001) seen */
    int quiet;                           /* a notification being answered: not logged */
    struct {
        int state;
        uint16_t asker;        /* the address the Allocate / DeAllocate came from: its Result goes there */
        uint8_t ch[MAX_CH];
        unsigned nch;
        int active;            /* SourceActivity: as the car sent it */
        long long since;
    } src[SOURCES];
    struct route route[ROUTES];
    volatile int want[ROUTES];           /* written by the sound's threads */
    volatile unsigned want_gen[ROUTES];  /* each start of an output */
    volatile int held[ROUTES];           /* read by them */
    volatile int taken[ROUTES];
    volatile int refused[ROUTES];        /* refused, unanswered or absent since it was last wanted anew */
    uint16_t next_handle;
    uint16_t table[MAX_TABLE], before[MAX_TABLE];
    int ntable, nbefore;
    unsigned table_gen;                  /* tables received */
    volatile int muted;                  /* 0x008 in the last table: read by the sound's thread */
    uint16_t previous;                   /* the source 0x315 took the place of; 0 unknown */
    uint16_t with315[MAX_TABLE];         /* the last table listing 0x315 while held */
    int nwith315;
    long long started;                   /* the session's start: the first tick */
    int started_set;
    int restored;                        /* iDrive's own source taken back once this session */
    unsigned info_sent;                  /* the track details' generation last sent to iDrive */
    long long info_at;
} S;

/* The driver's hand (any thread): the controller, the touchscreen, the keys that come here, the car icon in CarPlay.
 * Kept across sessions (not in S): CarPlay may take the screen before the sound starts. */
static pthread_mutex_t g_hand_lock = PTHREAD_MUTEX_INITIALIZER;
static long long g_hand_at, g_idrive_at, g_screen_at;   /* under g_hand_lock */
static int g_hand_seen, g_idrive_seen, g_screen_seen, g_call;

void source_input(long long at, int to_idrive)
{
    pthread_mutex_lock(&g_hand_lock);
    g_hand_at = at;
    g_hand_seen = 1;
    if (to_idrive) {
        g_idrive_at = at;
        g_idrive_seen = 1;
    }
    pthread_mutex_unlock(&g_hand_lock);
}

void source_screen(long long at)
{
    pthread_mutex_lock(&g_hand_lock);
    g_screen_at = at;
    g_screen_seen = 1;
    pthread_mutex_unlock(&g_hand_lock);
}

void source_call(int on)
{
    pthread_mutex_lock(&g_hand_lock);
    g_call = on;
    pthread_mutex_unlock(&g_hand_lock);
}

/* Why the driver (or a call), not iDrive, made 0x315 leave at now; 0: nothing of the driver's seen. since: the
 * session's start (a hand on iDrive before it counts only within HAND_MS). */
static const char* driver_did(long long now, long long since)
{
    const char* why = 0;
    pthread_mutex_lock(&g_hand_lock);
    if (g_call)
        why = "a phone call on";
    else if (g_hand_seen && now - g_hand_at < HAND_MS)
        why = "the driver's hand on the controller, the screen or a key in the last 5 s";
    else if (g_idrive_seen && g_idrive_at >= since && (!g_screen_seen || g_idrive_at >= g_screen_at))
        why = "the driver used iDrive since CarPlay last took the screen";
    pthread_mutex_unlock(&g_hand_lock);
    return why;
}

/* the driver's hand (or a call) since at */
static int hand_since(long long at)
{
    int r;
    pthread_mutex_lock(&g_hand_lock);
    r = (g_hand_seen && g_hand_at >= at) || g_call;
    pthread_mutex_unlock(&g_hand_lock);
    return r;
}

/* CurrentAudioFileInfo 0xC9D, as the factory CARPLAY writes it (Jiraiya43's EntryNav2-Android-Auto,
 * platform/audio_file_info.hpp, read in CARPLAY and libhmil6services): [00 01] RelativeObjectPosition, [01 2A]
 * ResultData (one byte: bits 1 title, 3 artist, 5 album), then the three texts, each [00] UTF-16BE [00 00]. iDrive
 * (0x0100) asks for it with a Get when 0x315 is granted and shows it on the cluster's list and the HUD. The texts come
 * from the iAP2 thread (source_track), the Status goes from the reader's thread. */
#define TEXT_UNITS 60
static pthread_mutex_t g_info_lock = PTHREAD_MUTEX_INITIALIZER;
static uint8_t g_info[4 + 3 * (3 + 4 * TEXT_UNITS)] = {0x00, 0x01, 0x01, 0x2a, 0, 0, 0, 0, 0, 0, 0, 0, 0};
static unsigned g_info_len = 13, g_info_gen;   /* under g_info_lock; 13 = three empty texts */

/* One text as [00] UTF-16BE [00 00], TEXT_UNITS code units at most (a character past them left out whole); a byte that
 * does not start a whole UTF-8 sequence, or a surrogate, becomes '?'. Returns the bytes written. */
static unsigned most_text(uint8_t* o, const char* text)
{
    const unsigned char* p = (const unsigned char*)text;
    unsigned n = 0, units = 0;
    o[n++] = 0;
    while (*p) {
        uint32_t c = *p;
        unsigned len = c < 0x80 ? 1 : (c & 0xe0) == 0xc0 ? 2 : (c & 0xf0) == 0xe0 ? 3 : (c & 0xf8) == 0xf0 ? 4 : 0, k;
        if (!len) {
            c = '?';
            len = 1;
        } else if (len > 1) {
            c &= 0x7fu >> len;
            for (k = 1; k < len && (p[k] & 0xc0) == 0x80; ++k)   /* stops at the NUL too */
                c = c << 6 | (p[k] & 0x3f);
            if (k < len) {
                c = '?';
                len = 1;
            }
        }
        p += len;
        if ((c >= 0xd800 && c <= 0xdfff) || c > 0x10ffff)
            c = '?';
        if (units + (c > 0xffff ? 2 : 1) > TEXT_UNITS)
            break;
        if (c > 0xffff) {
            c -= 0x10000;
            o[n++] = (uint8_t)(0xd8 | c >> 18);
            o[n++] = (uint8_t)(c >> 10);
            o[n++] = (uint8_t)(0xdc | (c >> 8 & 0x3));
            o[n++] = (uint8_t)c;
            units += 2;
        } else {
            o[n++] = (uint8_t)(c >> 8);
            o[n++] = (uint8_t)c;
            ++units;
        }
    }
    o[n++] = 0;
    o[n++] = 0;
    return n;
}

void source_track(const char* title, const char* artist, const char* album)
{
    uint8_t b[sizeof(g_info)];
    unsigned n = 4;
    memcpy(b, g_info, 4);
    n += most_text(b + n, title);
    n += most_text(b + n, artist);
    n += most_text(b + n, album);
    pthread_mutex_lock(&g_info_lock);
    memcpy(g_info, b, n);
    g_info_len = n;
    ++g_info_gen;
    pthread_mutex_unlock(&g_info_lock);
}

static int put(uint16_t addr, uint8_t fb, uint8_t inst, uint16_t fkt, uint32_t op, const uint8_t* d, unsigned n);

/* The track details to addr (the asker of a Get, or 0xffff when the track changed). */
static void send_info(uint16_t addr, long long now)
{
    uint8_t b[sizeof(g_info)];
    unsigned n;
    pthread_mutex_lock(&g_info_lock);
    n = g_info_len;
    memcpy(b, g_info, n);
    S.info_sent = g_info_gen;
    pthread_mutex_unlock(&g_info_lock);
    S.info_at = now;
    put(addr, AUX_FB, AUX_INST, F_FILEINFO, OP_STATUS, b, n);
}

static void slog(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
static void slog(const char* fmt, ...)
{
    char line[400];
    va_list ap;
    if (S.lines >= LOG_LINES)
        return;
    if (++S.lines == LOG_LINES) {
        say("source: %u lines logged, no more", LOG_LINES);
        return;
    }
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    say("source: %s", line);
}

/* MOST error codes of an Error / ErrorAck (oguzkarcan's mostErrorCodeName, the MOST specification) */
static const char* err_name(uint8_t c)
{
    switch (c) {
    case 0x01: return "FBlockID not available";
    case 0x02: return "InstID not available";
    case 0x03: return "FktID not available";
    case 0x04: return "OPType not available";
    case 0x05: return "invalid length";
    case 0x06: return "parameter wrong / out of range";
    case 0x07: return "parameter not available";
    case 0x0b: return "device malfunction";
    case 0x0c: return "segmentation error";
    case 0x40: return "busy";
    case 0x41: return "not available";
    case 0x42: return "processing error";
    case 0x43: return "method aborted";
    default: return "unknown";
    }
}

static void hex(char* out, size_t cap, const uint8_t* d, unsigned n)
{
    unsigned i;
    out[0] = 0;
    for (i = 0; i < n && 3 * (i + 1) < cap; ++i)
        snprintf(out + 3 * i, cap - 3 * i, " %02x", d[i]);
}

static int put(uint16_t addr, uint8_t fb, uint8_t inst, uint16_t fkt, uint32_t op, const uint8_t* d, unsigned n)
{
    struct source_msg m;
    char h[3 * 40 + 1];
    int rc;
    memset(&m, 0, sizeof(m));
    m.addr = addr;
    m.fblock = fb;
    m.inst = inst;
    m.fkt = fkt;
    m.op = op;
    m.len = (uint16_t)n;
    m.data = d;
    rc = S.send ? S.send(&m) : -1;
    if (S.quiet)
        return rc;
    hex(h, sizeof(h), d, n);
    slog("-> %04x %02x.%02x 0x%03x op 0x%x:%s%s", addr, fb, inst, fkt, (unsigned)op, h, rc ? " (NOT taken by vmostd)" : "");
    return rc;
}

void source_init(source_send_fn send)
{
    memset(&S, 0, sizeof(S));
    S.send = send;
    S.next_handle = 0xec00;   /* ours: CARPLAY's are 0xC3nn, iDrive's low numbers, Jiraiya43's 0xEAnn */
}

static int listed(const uint16_t* t, int n, uint16_t c)
{
    int i;
    for (i = 0; i < n; ++i)
        if (t[i] == c)
            return 1;
    return 0;
}

static int ours(uint16_t c)
{
    int i;
    for (i = 0; i < ROUTES; ++i)
        if (CONN[i] == c)
            return 1;
    return 0;
}

/* ---- AuxiliaryInput 0x24.0x70: the car asks ---- */

static void answer_error(uint16_t to, uint16_t fkt, uint8_t code, const uint8_t* info, unsigned n)
{
    uint8_t d[8];
    d[0] = code;
    if (n > sizeof(d) - 1)
        n = sizeof(d) - 1;
    if (n)
        memcpy(d + 1, info, n);
    put(to, AUX_FB, AUX_INST, fkt, OP_ERROR, d, 1 + n);
}

static void allocate(uint16_t from, uint8_t nr, long long now)
{
    if (nr < 1 || nr > SOURCES) {
        answer_error(from, F_ALLOCATE, 0x06, &nr, 1);   /* parameter wrong: the source number */
        return;
    }
    if (S.src[nr - 1].state == S_ALLOCATED) {
        uint8_t d[2 + MAX_CH];
        d[0] = nr;
        d[1] = 0;
        memcpy(d + 2, S.src[nr - 1].ch, S.src[nr - 1].nch);
        put(from, AUX_FB, AUX_INST, F_ALLOCATE, OP_RESULT, d, 2 + S.src[nr - 1].nch);
        return;
    }
    if (S.src[nr - 1].state != S_FREE) {
        uint8_t zero = 0;
        answer_error(from, F_ALLOCATE, 0x40, &zero, 1);   /* as CARPLAY: busy */
        return;
    }
    {
        uint8_t d[4];
        d[0] = AUX_FB;
        d[1] = AUX_INST;
        d[2] = nr;
        d[3] = WIDTH[nr - 1];
        S.src[nr - 1].state = S_ALLOCATING;
        S.src[nr - 1].asker = from;
        S.src[nr - 1].since = now;
        put(0xffff, SASM_FB, SASM_INST, F_STREAM_ALLOC, OP_STARTRESULT, d, 4);
    }
}

static void deallocate(uint16_t from, uint8_t nr, long long now)
{
    if (nr < 1 || nr > SOURCES) {
        answer_error(from, F_DEALLOCATE, 0x06, &nr, 1);
        return;
    }
    if (S.src[nr - 1].state != S_ALLOCATED) {
        put(from, AUX_FB, AUX_INST, F_DEALLOCATE, OP_RESULT, &nr, 1);   /* nothing allocated: done */
        S.src[nr - 1].state = S_FREE;
        return;
    }
    {
        uint8_t d[3 + MAX_CH];
        d[0] = AUX_FB;
        d[1] = AUX_INST;
        d[2] = nr;
        memcpy(d + 3, S.src[nr - 1].ch, S.src[nr - 1].nch);
        S.src[nr - 1].state = S_DEALLOCATING;
        S.src[nr - 1].asker = from;
        S.src[nr - 1].since = now;
        S.src[nr - 1].active = 0;
        put(0xffff, SASM_FB, SASM_INST, F_STREAM_DEALLOC, OP_STARTRESULT, d, 3 + S.src[nr - 1].nch);
        source_read_table();   /* which route left: the driver's choice, not asked again */
    }
}

static void stream_answer(uint16_t fkt, uint32_t op, const uint8_t* d, unsigned n)
{
    uint8_t nr;
    if (n < 3 || d[0] != AUX_FB || d[1] != AUX_INST || d[2] < 1 || d[2] > SOURCES)
        return;   /* another source's (the USB player's, the telephone's) */
    nr = d[2];
    if (fkt == F_STREAM_ALLOC && S.src[nr - 1].state == S_ALLOCATING) {
        if (op == OP_RESULT && n >= 4) {
            uint8_t r[2 + MAX_CH];
            const unsigned nch = n - 4 > MAX_CH ? MAX_CH : n - 4;
            memcpy(S.src[nr - 1].ch, d + 4, nch);
            S.src[nr - 1].nch = nch;
            S.src[nr - 1].state = S_ALLOCATED;
            r[0] = nr;
            r[1] = 0;
            memcpy(r + 2, d + 4, nch);
            put(S.src[nr - 1].asker, AUX_FB, AUX_INST, F_ALLOCATE, OP_RESULT, r, 2 + nch);
        } else if (op == OP_ERROR) {
            uint8_t zero = 0;
            S.src[nr - 1].state = S_FREE;
            answer_error(S.src[nr - 1].asker, F_ALLOCATE, 0x40, &zero, 1);
        }
    } else if (fkt == F_STREAM_DEALLOC && S.src[nr - 1].state == S_DEALLOCATING && (op == OP_RESULT || op == OP_ERROR)) {
        S.src[nr - 1].state = S_FREE;
        S.src[nr - 1].nch = 0;
        put(S.src[nr - 1].asker, AUX_FB, AUX_INST, F_DEALLOCATE, OP_RESULT, &nr, 1);
    }
}

/* ---- the ConnectionMaster ---- */

static void send_request(struct route* r, uint16_t fkt, uint16_t target, long long since)
{
    uint8_t d[4];
    uint16_t h = S.next_handle++;
    if (!h)
        h = S.next_handle++;
    r->fkt = fkt;
    r->target = target;
    r->since = since;
    d[0] = (uint8_t)(h >> 8);
    d[1] = (uint8_t)h;
    d[2] = (uint8_t)(target >> 8);
    d[3] = (uint8_t)target;
    r->handle = put(0xffff, CM_FB, CM_INST, fkt, OP_STARTRESULTACK, d, 4) ? 0 : h;   /* 0: sent again at a tick */
}

static int idrive_own(long long now, uint16_t* came);

/* another source the driver picked: not asked again until the output starts anew */
static void taken(int k)
{
    struct route* r = &S.route[k];
    r->phase = R_IDLE;
    r->stopped = 1;
    r->taken = 1;
    r->reask = 0;
    S.taken[k] = 1;
    S.held[k] = 0;
    slog("0x%03x left the table: another source took the speakers, not asked again for this %s", CONN[k], WHAT[k]);
}

static void on_table(const uint8_t* d, unsigned n, long long now)
{
    unsigned i;
    int k;
    char list[4 * MAX_TABLE + 1];
    S.ntable = 0;
    list[0] = 0;
    for (i = 2; i + 3 <= n && S.ntable < MAX_TABLE; i += 3) {
        S.table[S.ntable++] = (uint16_t)((d[i] << 8) | d[i + 1]);
        snprintf(list + strlen(list), sizeof(list) - strlen(list), " %03x", S.table[S.ntable - 1]);
    }
    ++S.table_gen;
    S.muted = listed(S.table, S.ntable, 0x008);   /* set once, the list whole */
    {   /* read every second while the music has the speakers: logged when it changes */
        static char logged[sizeof(list)];
        if (S.table_gen == 1 || strcmp(logged, list)) {
            memcpy(logged, list, sizeof(list));
            slog("ConnectionMaster table:%s", S.ntable ? list : " empty");
        }
    }
    for (k = 0; k < ROUTES; ++k) {
        struct route* r = &S.route[k];
        const int in = listed(S.table, S.ntable, CONN[k]);
        if (r->phase == R_HELD && r->learn && in) {
            int j, gone = 0;
            uint16_t which = 0;
            r->learn = 0;
            for (j = 0; j < S.nbefore; ++j)
                if (!listed(S.table, S.ntable, S.before[j]) && !ours(S.before[j])) {
                    ++gone;
                    which = S.before[j];
                }
            S.previous = gone == 1 ? which : 0;
            if (S.previous)
                slog("0x315 took the place of 0x%03x: built again when CarPlay gives the music back", S.previous);
            else
                slog("0x315: the source it took the place of is not known (%d left the table): 0x315 removed at the end",
                     gone);
        } else if (r->phase == R_HELD && !in && !r->learn) {
            uint16_t came = 0;
            S.held[k] = 0;
            if (k == 0 && idrive_own(now, &came)) {
                r->phase = R_IDLE;
                r->reask = 1;
                r->reask_at = now + REASK_MS;
                r->restored_at = now;
                S.restored = 1;
                slog("0x315 left the table %lld ms into the session, 0x%03x in its place, the driver's hand on nothing: "
                     "iDrive brought back its last source by itself; 0x315 asked again in %d ms (once a session)",
                     now - S.started, came, REASK_MS);
            } else {
                taken(k);
            }
        } else if (r->phase == R_CHECK) {
            if (in && r->fkt == F_BUILD) {   /* the source rebuilt, 0x315 still there: removed */
                slog("0x%03x still listed after giving it back: removed", CONN[k]);
                r->phase = R_GIVING;
                send_request(r, F_REMOVE, CONN[k], now);
            } else {
                slog(in ? "0x%03x still listed after its removal" : "0x%03x given back", CONN[k]);
                r->phase = R_IDLE;
            }
        }
    }
    if (S.route[0].phase == R_HELD && !S.route[0].learn && listed(S.table, S.ntable, CONN[0])) {
        memcpy(S.with315, S.table, sizeof(S.with315));
        S.nwith315 = S.ntable;
    }
}

/* 0x315 gone while held (on_table): iDrive's own doing? came: the connection in its place */
static int idrive_own(long long now, uint16_t* came)
{
    int j, n = 0;
    const char* why;
    if (S.restored || !S.started_set || now - S.started > RESTORE_MS || !S.nwith315)
        return 0;
    for (j = 0; j < S.ntable; ++j)
        if (!listed(S.with315, S.nwith315, S.table[j]) && !ours(S.table[j])) {
            ++n;
            *came = S.table[j];
        }
    if (n != 1) {
        slog("0x315 left the table %lld ms into the session with %d new connections in its place: the driver's choice",
             now - S.started, n);
        return 0;
    }
    why = driver_did(now, S.started);
    if (why) {
        slog("0x315 left the table %lld ms into the session, 0x%03x in its place: the driver's choice (%s)",
             now - S.started, *came, why);
        return 0;
    }
    return 1;
}

static struct route* by_handle(uint16_t h)
{
    int i;
    if (!h)
        return 0;
    for (i = 0; i < ROUTES; ++i)
        if (S.route[i].handle == h && (S.route[i].phase == R_ASKING || S.route[i].phase == R_GIVING))
            return &S.route[i];
    return 0;
}

static void cm_message(uint16_t fkt, uint32_t op, const uint8_t* d, unsigned n, long long now)
{
    struct route* r;
    int k;
    char h[3 * 16 + 1];
    if (fkt == F_TABLE && op == OP_STATUS && n >= 2 && d[0] == 0) {
        on_table(d, n, now);
        return;
    }
    if ((fkt != F_BUILD && fkt != F_REMOVE) || n < 2)
        return;
    r = by_handle((uint16_t)((d[0] << 8) | d[1]));
    if (!r)
        return;
    k = (int)(r - S.route);
    if (op == OP_PROCESSINGACK) {
        slog("0x%03x: the car works on it (ProcessingAck after %lld ms)", r->target, now - r->since);
        return;
    }
    if (op != OP_RESULTACK && op != OP_ERRORACK && op != OP_ERROR)
        return;
    hex(h, sizeof(h), d + 2, n - 2 > 16 ? 16 : n - 2);
    r->handle = 0;
    if (r->phase == R_ASKING) {
        if (op == OP_RESULTACK) {
            r->phase = R_HELD;
            r->ever = 1;
            S.held[k] = 1;
            S.refused[k] = 0;
            slog("0x%03x granted after %lld ms: CarPlay's %s on the car's speakers", CONN[k], now - r->since, WHAT[k]);
            if (k == 0) {
                r->learn = 1;
                S.nwith315 = 0;   /* the tables of this grant only */
                source_read_table();
            }
        } else {
            const uint8_t code = n >= 3 ? d[2] : 0;
            r->phase = R_IDLE;
            r->stopped = 1;
            S.refused[k] = 1;
            /* ErrorInfo [01 = parameter 1][the connection]: the connection itself is unknown to this car. Not so for a
             * route granted before: with the ignition off the car drops every connection and answers the same
             * (Jiraiya43's G20, its change #447) */
            r->absent = !r->ever && code == 0x07 && n >= 6 && d[3] == 0x01 && ((d[4] << 8) | d[5]) == CONN[k];
            slog("0x%03x refused by the car after %lld ms: %s%s (ErrorCode 0x%02x %s)%s", CONN[k], now - r->since,
                 op == OP_ERROR ? "Error" : "ErrorAck", h, code, err_name(code),
                 r->absent ? ": not in this car's audio manager, not asked again" : "");
        }
        return;
    }
    slog("%s 0x%03x: %s%s", r->fkt == F_BUILD ? "rebuild of" : "removal of", r->target,
         op == OP_RESULTACK ? "done" : op == OP_ERROR ? "refused, Error" : "refused, ErrorAck", op == OP_RESULTACK ? "" : h);
    r->phase = R_CHECK;   /* the table says whether it left */
    r->since = now;
    source_read_table();
}

void source_message(const struct source_msg* m, long long now)
{
    char h[3 * 40 + 1];
    if (m->fblock == AUX_FB && m->inst == AUX_INST && m->op <= 8) {
        hex(h, sizeof(h), m->data, m->len > 40 ? 40 : m->len);
        /* the car's notification requests (0x001): dozens a start, they filled the 400 lines in about a minute and hid
         * the routes' answers (zukica's car, 2026-12-11): the first 20 logged, apart, their answers not */
        if (m->fkt == 0x001) {
            if (++S.notes <= 20)
                say("source: <- %04x asks 0x001 op 0x%x:%s%s", m->addr, (unsigned)m->op, h, S.notes == 20 ? " (no more of these)" : "");
            S.quiet = 1;
            answer_error(m->addr, m->fkt, 0x03, 0, 0);   /* function not available here, as before */
            S.quiet = 0;
            return;
        }
        /* every other request, always (the steering wheel keys may come this way) */
        say("source: <- %04x asks 0x%03x op 0x%x:%s", m->addr, m->fkt, (unsigned)m->op, h);
        if ((m->fkt == F_ALLOCATE || m->fkt == F_DEALLOCATE || m->fkt == F_ACTIVITY) && m->op != OP_STARTRESULT) {
            answer_error(m->addr, m->fkt, 0x04, 0, 0);   /* op type not available, as the factory stub does */
            return;
        }
        /* RequestConnection 0xce5 (StartResultAck [handle][requester u16][connection u16][class]): the car asks the
         * source to confirm the route it asked for (car 2026-12-11: after BuildHighSyncConnection 0x315, from 0x0100,
         * "a6 01 ec 00 03 15 00"). Factory CARPLAY (CSimAuxiliaryInput::onRequestConnection_startResultAck ->
         * RcvRequestConnection) answers ResultAck [handle][requester][1]; an error here left 0x315 never granted. */
        if (m->fkt == F_REQCONN && m->op == OP_STARTRESULTACK && m->len >= 7) {
            const uint8_t ok[5] = {m->data[0], m->data[1], m->data[2], m->data[3], 1};
            put(m->addr, AUX_FB, AUX_INST, F_REQCONN, OP_RESULTACK, ok, 5);
            return;
        }
        /* The steering wheel keys while CarPlay is the source (car 2026-12-11; names from the factory CARPLAY):
         * TrackInformation 0x434 Increment (op 3) / Decrement (op 4) [steps u32] = the right / left arrow -> next /
         * previous; AuxIn_CarPlayControllerInput 0xcd3 Set [?][rotary][back][up][down][left][right][PTT]: the PTT
         * byte = the voice button -> Siri (the controller itself comes to CarPlay from E5, cp_knob_evo.c).
         * Not answered: an error here did not stop the car sending them, a wrong Status might confuse its display. */
        if (m->fkt == F_FILEINFO && m->op == OP_GET) {
            send_info(m->addr, now);
            return;
        }
        if (m->fkt == F_TRACK && (m->op == 0x3 || m->op == 0x4)) {
            source_input(now, 0);
            knob_key(m->op == 0x3 ? "K 87 1" : "K 88 1");
            knob_key(m->op == 0x3 ? "K 87 0" : "K 88 0");
            return;
        }
        if (m->fkt == F_CP_INPUT && m->op == 0x0 && m->len >= 8) {
            static int ptt;
            if (m->data[7] != ptt) {
                ptt = m->data[7] ? 1 : 0;
                source_input(now, 0);
                knob_key(ptt ? "K 84 1" : "K 84 0");
            }
            return;
        }
        if (m->fkt == F_ALLOCATE && m->len >= 1)
            allocate(m->addr, m->data[0], now);
        else if (m->fkt == F_DEALLOCATE && m->len >= 1)
            deallocate(m->addr, m->data[0], now);
        else if (m->fkt == F_ACTIVITY && m->len >= 2 && m->data[0] >= 1 && m->data[0] <= SOURCES) {
            S.src[m->data[0] - 1].active = m->data[1];
            put(m->addr, AUX_FB, AUX_INST, F_ACTIVITY, OP_RESULT, m->data, 2);
        } else
            answer_error(m->addr, m->fkt, 0x03, 0, 0);   /* function not available here */
        return;
    }
    if (m->fblock == SASM_FB && m->inst == SASM_INST && (m->fkt == F_STREAM_ALLOC || m->fkt == F_STREAM_DEALLOC) &&
        m->op > 8) {
        hex(h, sizeof(h), m->data, m->len > 40 ? 40 : m->len);
        slog("<- audio stream manager 0x%03x op 0x%x:%s", m->fkt, (unsigned)m->op, h);
        stream_answer(m->fkt, m->op, m->data, m->len);
        return;
    }
    if (m->fblock == CM_FB && m->inst == CM_INST && m->op > 8)
        cm_message(m->fkt, m->op, m->data, m->len, now);
}

/* ---- what the sound wants (any thread) ---- */

void source_want(int which, int on)
{
    if (which < 0 || which >= ROUTES)
        return;
    if (on && !S.want[which])
        ++S.want_gen[which];   /* wanted anew: asked again even after a refusal or another source */
    S.want[which] = on;
}

int source_held(int which)
{
    return which >= 0 && which < ROUTES && S.held[which];
}

/* iDrive's mute is a connection of its own, 0x008, beside the music's in ConnectionMaster's table while the car is muted
 * (seen in cars' logs by Jiraiya43, EntryNav2 Android Auto 1.2.0-rc.11; the fact only, no code of his) */
int source_muted(void)
{
    return S.muted;
}

int source_taken(int which)
{
    return which >= 0 && which < ROUTES && S.taken[which];
}

int source_refused(int which)
{
    return which >= 0 && which < ROUTES && S.refused[which];
}

/* ---- the reader's loop ---- */

void source_read_table(void)
{
    static const uint8_t whole[2] = {0, 0};
    put(0xffff, CM_FB, CM_INST, F_TABLE, OP_GET, whole, 2);
}

static void give_back(int k, long long now)
{
    struct route* r = &S.route[k];
    S.held[k] = 0;
    r->phase = R_GIVING;
    if (k == 0 && S.previous) {
        slog("gives back 0x315: builds 0x%03x again", S.previous);
        send_request(r, F_BUILD, S.previous, now);
    } else {
        slog("gives back 0x%03x: removes it", CONN[k]);
        send_request(r, F_REMOVE, CONN[k], now);
    }
}

void source_tick(long long now)
{
    int i;
    if (!S.started_set) {
        S.started = now;
        S.started_set = 1;
    }
    if (S.held[0] && now - S.info_at >= 1000) {   /* a new track while the music is on the car: once a second at most */
        unsigned gen;
        pthread_mutex_lock(&g_info_lock);
        gen = g_info_gen;
        pthread_mutex_unlock(&g_info_lock);
        if (gen != S.info_sent)
            send_info(0xffff, now);
    }
    for (i = 0; i < SOURCES; ++i)
        if ((S.src[i].state == S_ALLOCATING || S.src[i].state == S_DEALLOCATING) && now - S.src[i].since > STREAM_MS) {
            uint8_t zero = 0, nr = (uint8_t)(i + 1);
            slog("source %d: no answer of the audio stream manager in %d ms", i + 1, STREAM_MS);
            if (S.src[i].state == S_ALLOCATING)
                answer_error(S.src[i].asker, F_ALLOCATE, 0x40, &zero, 1);
            else
                put(S.src[i].asker, AUX_FB, AUX_INST, F_DEALLOCATE, OP_RESULT, &nr, 1);
            S.src[i].state = S_FREE;
        }
    for (i = 0; i < ROUTES; ++i) {
        struct route* r = &S.route[i];
        const int want = S.want[i];
        const unsigned gen = S.want_gen[i];
        if (gen != r->seen_gen) {
            r->seen_gen = gen;
            r->stopped = 0;
            r->taken = 0;
            r->reask = 0;
            S.taken[i] = 0;
            S.refused[i] = r->absent;
        }
        switch (r->phase) {
        case R_IDLE:
            if (r->reask) {   /* iDrive took 0x315 by itself: the driver's hand meanwhile makes it the driver's choice */
                if (!want) {
                    r->reask = 0;
                    break;
                }
                if (hand_since(r->restored_at)) {
                    slog("the driver's hand before 0x315 was asked again: kept as the driver's choice");
                    taken(i);
                    break;
                }
                if (now < r->reask_at)
                    break;
                r->reask = 0;
                slog("0x315 asked again: the source iDrive brought back becomes the one rebuilt at the end");
            }
            if (!want || r->stopped || r->absent)
                break;
            if (i == 0) {   /* the table first: what 0x315 will take the place of */
                r->phase = R_TABLE;
                r->since = now;
                r->table_wait = S.table_gen;
                source_read_table();
            } else {
                r->phase = R_ASKING;
                send_request(r, F_BUILD, CONN[i], now);
            }
            break;
        case R_TABLE:
            if (!want) {
                r->phase = R_IDLE;
            } else if (S.table_gen != r->table_wait || now - r->since > TABLE_MS) {
                const int fresh = S.table_gen != r->table_wait;
                memcpy(S.before, S.table, sizeof(S.before));
                S.nbefore = fresh ? S.ntable : 0;
                S.previous = 0;
                if (!fresh)
                    slog("no table before 0x315: the source it takes the place of will not be known");
                r->phase = R_ASKING;
                send_request(r, F_BUILD, CONN[i], now);
            }
            break;
        case R_ASKING:
        case R_GIVING:
            if (now - r->since > ANSWER_MS) {
                slog("0x%03x: no answer of the car in %d ms", r->target, ANSWER_MS);
                r->handle = 0;
                if (r->phase == R_ASKING) {
                    /* granted late it would keep the speakers: removed all the same, not asked again until wanted anew */
                    r->stopped = 1;
                    S.refused[i] = 1;
                    r->phase = R_GIVING;
                    slog("0x%03x removed all the same (in case the car builds it late)", CONN[i]);
                    send_request(r, F_REMOVE, CONN[i], now);
                } else {
                    r->phase = R_CHECK;
                    r->since = now;
                    source_read_table();
                }
            } else if (!r->handle) {   /* vmostd did not take it: again, its time counted from the first try */
                send_request(r, r->fkt, r->target, r->since);
            }
            break;
        case R_HELD:
            if (!want)
                give_back(i, now);
            break;
        case R_CHECK:
            if (now - r->since > TABLE_MS) {
                slog("0x%03x: no table after giving it back", CONN[i]);
                r->phase = R_IDLE;
            }
            break;
        }
    }
}

int source_busy(void)
{
    int i;
    for (i = 0; i < ROUTES; ++i)
        if (S.route[i].phase != R_IDLE && S.route[i].phase != R_TABLE)
            return 1;
    return 0;
}
