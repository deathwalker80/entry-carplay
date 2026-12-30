/* nbt_carplay: wired CarPlay on the NBT. Common declarations of its parts (docs/CARPLAY.md).
 * SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Valentin Radu
 * Modified 2026 by DeathWalkeR for the EntryEvo (Linux): the chip's I2C bus and address; the EntryEvo's display,
 * touchscreen and iDrive controller (cp_display_evo.c, cp_touch_evo.c, cp_knob_evo.c).
 * (license and the section 7 permission for the head unit's libraries: NOTICE.md, "GPLv3 parts")
 */
#ifndef NBT_CARPLAY_CP_H
#define NBT_CARPLAY_CP_H

#include <stddef.h>
#include <stdint.h>

/* ---- cp_util.c: log, time, bytes, random, files ---- */

void say(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void hexdump(const char* what, const void* b, unsigned n);
long long ms_now(void);
void sleep_ms(unsigned ms);

void put16(unsigned char* p, unsigned v);
void put32(unsigned char* p, unsigned v);
unsigned get16(const unsigned char* p);
unsigned get32(const unsigned char* p);
void put16le(unsigned char* p, unsigned v);
void put32le(unsigned char* p, unsigned v);
void put64le(unsigned char* p, unsigned long long v);
unsigned get16le(const unsigned char* p);
unsigned get32le(const unsigned char* p);
void tohex(char* out, const unsigned char* b, unsigned n);   /* lower case, out: 2n+1 */

int cp_random_init(void);
void cp_random(void* out, size_t n);
int cp_rng(void* ctx, unsigned char* out, size_t n);   /* Mbed TLS f_rng */
unsigned cp_rand32(void);

/* whole small files; state_*: in the persistent state directory (--state, default below) */
int file_read(const char* path, void* buf, unsigned size);   /* bytes read, -1 */
int file_write(const char* path, const void* data, unsigned n);   /* through name.tmp + rename */
int state_read(const char* name, void* buf, unsigned size);
int state_write(const char* name, const void* data, unsigned n);
void flag_set(const char* path, const char* text);   /* a RAM flag file (text may be 0: empty) */
void flag_clear(const char* path);

/* ---- options (nbt_carplay.c) ---- */

enum { STOP_NONE, STOP_USB, STOP_IAP2, STOP_NET, STOP_AIRPLAY, STOP_VIDEO };

struct cp_options {
    int width, height, fps;            /* the screen offered to the iPhone */
    int width_mm, height_mm;
    int stop_after;                    /* STOP_*: debugging, step by step */
    int seconds;                       /* with stop_after: how long that step runs */
    const char* state_dir;
    const char* fifo;                  /* H.264 Annex B for nbt_decoder */
    const char* input;                 /* key lines from nbt_knob */
    const char* pcap;                  /* NCM frames */
    const char* dump;                  /* H.264 copy */
    const char* audio_dump;            /* directory: one WAV per audio stream */
    int audio, mic;
    const char* media_out, *prompt_out;   /* A2I inputs: media, prompts (0 = none) */
    unsigned aux_source;               /* the car's main source of our media input (f6) */
    int knob_invert;
    int display;                       /* EntryEvo: the picture on the head unit's screen (cp_display_evo.c) */
    int touch;                         /* EntryEvo: the touchscreen to CarPlay (cp_touch_evo.c) */
    int touch_panel_w, touch_panel_h;  /* the touchscreen's pixels (default: the screen's) */
    int margin_x;                      /* EntryEvo, MINI: pixels left out on the left under the round bezel */
    int screen_w;                      /* EntryEvo: the whole screen's width (0: width + 2 * margin_x) */
    int knob;                          /* EntryEvo: the iDrive controller to CarPlay (cp_knob_evo.c) */
    const char* alsa_out;              /* EntryEvo: the ALSA output of the sound (cp_alsa_evo.c), e.g. entertainment */
    const char* alsa_mic;              /* EntryEvo: the ALSA input of the microphone, e.g. mic1 */
    const char* audio_level;           /* EntryEvo: a capture whose level is logged, e.g. ref_signal */
    int mic_gain;                      /* the microphone's gain (default 1 with ALSA) */
    const char* oem;                   /* --oem bmw|mini: the car icon CarPlay shows to go back to the head unit */
    const char* ui;                    /* --ui DIR: state and control shared with the iDrive menu (cp_ui.c) */
    int car_audio;                     /* --car-audio: CarPlay's sound on the car's routing (cp_source_evo.c) */
};
extern struct cp_options g_opt;
extern volatile int g_stop;            /* the whole program ends */
void cp_reached(int step);             /* a --stop-after step is done */

/* ---- cp_acp.c: the car's Apple authentication chip ---- */

int acp_open(void);
int acp_open_wait(unsigned tries, unsigned pause_ms);   /* acp_open asked again: the unit may be using the chip */
int acp_probe(void);   /* --i2c-probe: 0x10 / 0x11 on every bus, read only */
int acp_cert(const unsigned char** cert, unsigned* n);
int acp_sign(const unsigned char* challenge, unsigned clen, unsigned char* sig, unsigned* slen);
int acp_major(void);   /* authentication protocol major version (2 = 2.0B/C: SHA-1 digests) */
extern unsigned g_acp_bus, g_acp_addr;   /* EntryEvo: /dev/i2c-<bus>, 7 bit address */

/* ---- cp_net_*.c: sockets on the iPhone link (lwIP) or the host's (tests) ---- */

struct net_addr {
    unsigned char ip[16];   /* IPv6, or IPv4 in the first 4 bytes (v4 = 1) */
    int v4;
    unsigned short port;
};
int net_init(void);
int net_tcp_listen(unsigned short port, unsigned short* bound);
int net_accept(int s, struct net_addr* peer, int timeout_ms);       /* socket, -2 timeout, -1 error */
int net_recv(int s, void* b, int n, int timeout_ms);                /* bytes, 0 closed, -1 error, -2 timeout */
int net_recv_all(int s, void* b, int n, int timeout_ms);            /* 0, -1 */
int net_send(int s, const void* b, int n);                          /* 0, -1 */
int net_udp(unsigned short port, unsigned short* bound);
int net_recvfrom(int s, void* b, int n, int timeout_ms, struct net_addr* from);
int net_sendto(int s, const void* b, int n, const struct net_addr* to);
int net_peer(int s, struct net_addr* a);
void net_close(int s);
const char* net_text(const struct net_addr* a, char* buf, unsigned size);

/* ---- cp_ncm.c: the CDC NCM link (NTB16) and its lwIP interface ---- */

typedef int (*ncm_send_fn)(void* ctx, const unsigned char* block, unsigned n);
int ncm_start(const unsigned char mac[6], ncm_send_fn send, void* ctx);
void ncm_input(const unsigned char* data, unsigned n);   /* bytes from the bulk IN pipe */
const char* ncm_address(void);                           /* our link-local IPv6 address as text */
void ncm_counts(unsigned long long* in, unsigned long long* out);   /* frames */
void ncm_pcap(const char* path);

/* ---- cp_iap2.c (iAP2 over the carkit service) ---- */

struct iap2_carplay {
    const char* address;     /* our IPv6 address on the NCM link */
    unsigned port;           /* AirPlay */
    const char* mac;         /* "aa:bb:cc:dd:ee:ff" */
    const char* public_key;  /* hex Ed25519 */
    const char* source_version;
    unsigned ncm_interface;  /* the NCM control interface (USB host transport component) */
};

struct stream;
int iap2_run(struct stream* s, const struct iap2_carplay* cp);   /* until the link ends */
int usb_gone(void);                                              /* cp_usb.c: the iPhone was unplugged */

/* ---- cp_airplay.c ---- */

#define AIRPLAY_PORT 7000
#define SOURCE_VERSION "950.7.1"
int airplay_identity(void);             /* load or make the Ed25519 identity */
const char* airplay_public_hex(void);
int airplay_start(unsigned short port);
void airplay_hid(unsigned uid, const unsigned char* report, unsigned n);
void airplay_siri(void);
void airplay_key_frame(void);
void airplay_screen_back(void);   /* the controller's long push: CarPlay asked for the screen again, then shown */
void airplay_audio_taken(void);   /* the car plays another source: the iPhone told (mainAudio taken) */
int airplay_connected(void);            /* the event channel is up */

#define HID_TOUCH 0x2a2a2a2au
#define HID_KNOB 0x2a2a2a2bu
#define HID_MEDIA 0x2a2a2a2cu
#define HID_PHONE 0x2a2a2a2du

/* ---- cp_display_evo.c: the picture on the EntryEvo's screen (car decoder libxsvideo + LayerManagerControl) ---- */

int display_open(unsigned w, unsigned h);
/* the head unit's screen in pixels (the HMI's full-screen layer, LayerManagerControl, read only): 0, or -1 */
int display_screen_size(unsigned* w, unsigned* h);
void display_au(const unsigned char* params, unsigned pn, const unsigned char* au, unsigned an, int key);
void display_close(void);
int display_file(const char* path, unsigned w, unsigned h, int seconds);   /* --show FILE */
/* the same picture through a clean process of its own (a session's --display: xsv_open failed in the session process) */
int display_child_open(unsigned w, unsigned h);
void display_child_au(const unsigned char* params, unsigned pn, const unsigned char* au, unsigned an, int key);
void display_child_close(void);
int display_child_gave_up(void);
int display_pipe(unsigned w, unsigned h);   /* --show-pipe: access units from stdin (display_child_open's helper) */

/* ---- cp_screen.c ---- */

int screen_open(const unsigned char key[32], unsigned short* port);
void screen_close(void);
void screen_hide(void);    /* the car icon: the head unit's own screen back (EntryEvo, --display) */
void screen_show(void);    /* CarPlay's picture again */
int screen_hidden(void);
void screen_teardown(void);   /* the iPhone ended the picture's stream (the controller kept while the unit has the screen) */

/* ---- cp_ui.c: the iDrive menu "Apple CarPlay" (a separate program): state and control files ---- */

int ui_start(const char* dir);
void ui_state(const char* word);   /* starting, shown, hidden */
void ui_stop(void);

/* ---- cp_audio.c / cp_mic.c ---- */

int audio_start(void);    /* the A2I outputs */
void audio_stop(void);
int audio_stream_open(int type, const char* audio_type, unsigned long long format, unsigned long long connection,
                      const unsigned char key[32], unsigned short* data_port, unsigned short* control_port);
void audio_stream_close(int type);   /* -1: all */
struct bp;
void audio_feedback(struct bp* streams, unsigned long long ntp);
int audio_rate(unsigned long long format, int* channels);
void mic_start(const struct net_addr* to, const unsigned char key[32], int rate, int channels, int payload_type,
               int frames_per_packet);
void mic_stop(void);

/* ---- cp_touch_evo.c: the EntryEvo's touchscreen (UDP 30567) ---- */

#define TOUCH_MAX_RECS 32
#define TOUCH_MAX_CONTACTS 10
struct touch_contact {
    int id, state, x, y, size;   /* state 1 down, 2 move, 3 up; x, y in the panel's pixels */
};
struct touch_dec {
    unsigned char data[TOUCH_MAX_RECS * 4];
    int recs, open;
    unsigned seq, broken, empty;
};
void touch_reset(struct touch_dec* d);
/* one datagram: messages completed (-1: not the touchscreen's); *got: the contacts of the last one with touch data,
 * -1 when none had any */
int touch_feed(struct touch_dec* d, const unsigned char* p, unsigned n, struct touch_contact* out, int max, int* got);
int touch_probe(int seconds);   /* --touch-probe: read only */
int touch_sniff(int seconds);   /* --touch-sniff S: every packet of the touchscreen, read only */
void touch_start(void);         /* --touch: while the session's picture is on the screen */
void touch_stop(void);

/* ---- cp_alsa_evo.c: the EntryEvo's ALSA (libasound.so.2 at run time) ---- */

struct alsa_out {
    const char* name;
    unsigned rate, channels;
    void* pcm;
    long long retry_at;
    unsigned fails, opens, underruns;
    unsigned long long frames;
};
int alsa_load(void);
void alsa_out_init(struct alsa_out* o, const char* name, unsigned rate, unsigned channels);
int alsa_out_open(struct alsa_out* o);   /* 0 open; -1 not now (retried each second) */
int alsa_out_write(struct alsa_out* o, const short* pcm, unsigned frames);
void alsa_out_close(struct alsa_out* o);
/* wanted: a busy device is tried again while it says so (0: one try only) */
extern volatile int g_mic_busy;   /* the microphone's capture is busy and being tried again */
void* alsa_in_open(const char* name, unsigned rate, unsigned channels, int (*wanted)(void));
int alsa_in_read(void* pcm, short* buf, unsigned frames);
void alsa_in_close(void* pcm);
double mean_square_db(double ms);
double level_db(const short* s, unsigned n, int* peak);
void level_start(const char* name);   /* --audio-level: a capture's level in the log while the session runs */
void level_stop(void);
int audio_tone_test(const char* out_name, const char* level_name, int seconds);   /* --audio-test */
int audio_route_test(const char* out_name, int seconds);   /* --audio-route-test: CarPlay's source and its routes, a tone */

/* ---- cp_resample.c: sample-rate conversion (windowed sinc) ---- */

#define RS_TAPS 128
#define RS_PHASES 256
#define RS_MAX_OUT 8   /* output frames one input frame can give (up to 8 times the rate) */
struct resampler {
    unsigned in_rate, out_rate, channels;
    float* kernel;                  /* (RS_PHASES + 1) x RS_TAPS */
    float hist[2][2 * RS_TAPS];
    unsigned pos, acc;
    unsigned long long clipped;     /* frames whose value passed 16 bits (a loud recording's peaks) */
};
int resample_init(struct resampler* r, unsigned in_rate, unsigned out_rate, unsigned channels);
void resample_free(struct resampler* r);
unsigned resample_push(struct resampler* r, int l, int rr, short* out);

/* ---- cp_source_evo.c: CarPlay's sound source for the car (AuxiliaryInput 0x24.0x70), as the factory CARPLAY ---- */

struct source_msg {
    uint16_t addr;
    uint8_t fblock, inst;
    uint16_t fkt;
    uint32_t op;
    uint16_t len;
    const uint8_t* data;
};
typedef int (*source_send_fn)(const struct source_msg* m);   /* 0: taken by vmostd */
void source_init(source_send_fn send);
void source_message(const struct source_msg* m, long long now);   /* every message the vMOST reader gets */
void source_tick(long long now);
void source_want(int which, int on);   /* 0 the music (0x315), 1 the prompts (0x31A) */
int source_held(int which);
int source_muted(void);                /* iDrive's own mute (0x008) is in the car's table */
void source_track(const char* title, const char* artist, const char* album);   /* any thread: CurrentAudioFileInfo */
int source_taken(int which);           /* given up for another source the driver picked, until wanted anew */
int source_refused(int which);         /* refused, unanswered or not in this car, since last wanted anew */
int source_busy(void);                 /* a build or removal awaited, or a route held */
void source_read_table(void);
/* the driver's hand, for iDrive bringing back its last source by itself (any thread): an input to iDrive (1) or to
 * CarPlay (0), CarPlay taking the screen, a phone call on CarPlay */
void source_input(long long at, int to_idrive);
void source_screen(long long at);
void source_call(int on);

int display_bar_ready(uint32_t surface);   /* the volume bar's surface: on top of the layer while it shows */
int display_bar_place(uint32_t surface, int x, int y, int w, int h);
void display_bar_remove(uint32_t surface);

/* ---- cp_volume.c, cp_volume_wl.c: the volume bar over CarPlay's picture ---- */
enum { VOL_ENTERTAINMENT, VOL_NAVIGATION, VOL_PHONE };
struct volume_state {
    long long asked;
    int known, level, min, max, muted;
};
struct volume_box {
    double s;
    int x, y, w, h;
};
void volume_reset(struct volume_state* v, long long now);
int volume_feed(struct volume_state* v, const unsigned char* p, unsigned n, long long now, int* pct);
int volume_mute(struct volume_state* v, int* pct);
void volume_layout(int screen_w, int screen_h, struct volume_box* b);
void volume_paint(uint32_t* px, const struct volume_box* b, int pct, int word, int muted);
void volume_bar_screen(int w, int h);
void volume_bar_show(int pct, int word, int muted);
void volume_bar_hide(void);
void volume_bar_close(void);
int volume_bar_pipe(int w, int h);   /* --volume-pipe: the bar's own process */
int screen_picture(void);            /* CarPlay's picture is on the screen */
int audio_prompt_sounding(void);     /* a prompt or Siri sounded in the last 3 s */
int airplay_in_call(void);

/* ---- cp_knob_evo.c: the EntryEvo's iDrive controller (vMOST, FBlock 0xE5) ---- */

#define KNOB_SLOTS 7
enum { KNOB_TURN = 1, KNOB_KEY = 2, KNOB_SLOT = 3 };   /* a turn (delta), a knob key (Android code), a hard key (slot) */
enum { KNOB_CCS35UP = 1, KNOB_OLDER = 2 };
struct knob_event {
    int kind, code, down, delta, raw;
};
struct knob_dec {
    int proto, pos, tilt, push, old_pos, old_tilt, old_push;
    unsigned char keys[KNOB_SLOTS], old_keys[KNOB_SLOTS];
};
void knob_reset(struct knob_dec* d);
int knob_protocol(unsigned inst, unsigned fkt);
/* one MOST status message: the events it makes */
int knob_feed(struct knob_dec* d, unsigned fblock, unsigned inst, unsigned fkt, unsigned op, const unsigned char* p,
              unsigned n, struct knob_event* out, int max);
const char* knob_slot_name(int slot);
int knob_probe(int seconds);   /* --knob-probe: read only */
void knob_start_probe(void);
int vmost_watch(int seconds);   /* --vmost-watch: copies of the car's audio FBlocks' messages, read only */   /* --input-probe: read only, on its own thread until knob_stop */
void knob_start(void);         /* --knob: while the session's picture is on the screen */
void knob_forward(int on);     /* 0: only its push held 2 s is watched (the head unit has its own screen) */
void knob_stop(void);
void knob_key(const char* line);   /* a key line into the reader's sender queue (any thread) */
int car_audio_start(void);     /* --car-audio: the vMOST reader on for CarPlay's source (cp_source_evo.c) */
void car_audio_stop(void);     /* the routes given back, the source deregistered */
int car_audio_ready(void);     /* registered as 24.70 */

/* ---- cp_input.c: nbt_knob's key lines ---- */

void input_start(void);
void input_line(const char* line);   /* one key line, from any source */

#endif
