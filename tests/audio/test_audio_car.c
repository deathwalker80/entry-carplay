/* cp_audio.c on the EntryEvo with the car's routing (--car-audio), host: CarPlay's streams sent as the iPhone sends
 * them (RTP, ChaCha20-Poly1305), the outputs (fake libasound.so.2) and the routes asked (the car faked here) */
#include <arpa/inet.h>
#include <dlfcn.h>
#include <math.h>
#include <netinet/in.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "cp.h"
#include "cp_annexb.h"
#include "cp_crypto.h"

struct cp_options g_opt;
volatile int g_stop;
static int fails;
static void check(int ok, const char* what) { printf("%s: %s\n", ok ? "ok  " : "FAIL", what); if (!ok) ++fails; }
void cp_reached(int step) { (void)step; }

/* the car, faked: every route granted 300 ms after it is wanted, the prompts' never when deny_prompts (refused at once
 * as well when refuse_prompts: the connection not in the car) */
static int deny_prompts, refuse_prompts, refuse_siri, starts, stops;
static volatile long long want_at[3];
static int wants[3];
int car_audio_start(void) { ++starts; return 0; }
void car_audio_stop(void) { ++stops; }
int car_audio_ready(void) { return 1; }
void source_want(int w, int on)
{
    if (on && !want_at[w])
        ++wants[w];
    want_at[w] = on ? ms_now() : 0;
}
static volatile int taken0, told, refused0;
int source_held(int w) { return want_at[w] && ms_now() - want_at[w] > 300 && !(w == 1 && deny_prompts) && !(w == 0 && (taken0 || refused0)); }
int source_taken(int w) { return w == 0 && taken0 && want_at[0]; }
int source_refused(int w) { return (w == 0 && refused0 && want_at[0]) || (w == 1 && refuse_prompts && want_at[1]) || (w == 2 && refuse_siri && want_at[2]); }
void airplay_audio_taken(void) { ++told; }
static volatile int car_muted, pauses, plays, calling;
int airplay_in_call(void) { return calling; }
int source_muted(void) { return car_muted; }
void input_line(const char* l)
{
    if (!strcmp(l, "K 127 1"))
        ++pauses;
    else if (!strcmp(l, "K 126 1"))
        ++plays;
}

struct fake_out { char name[32]; unsigned long long frames, crossings, loud; int peak; unsigned rate, ch, opens; };
static struct fake_out* outs;
static int* nouts;
static struct fake_out* out(const char* name)
{
    int i;
    for (i = 0; i < *nouts; ++i)
        if (!strcmp(outs[i].name, name))
            return &outs[i];
    return 0;
}

static unsigned char KEY[32] = {1, 2, 3};

/* seconds of a tone (hz, amplitude) at rate / channels to the stream's port, in 10 ms packets at real time */
static void send_tone(unsigned short port, unsigned rate, unsigned ch, double hz, double amp, double seconds)
{
    static unsigned short seq;
    static unsigned ts;
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in a;
    unsigned frames = rate / 100, k, total = (unsigned)(seconds * 100), i;
    unsigned long long n = 0;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(0x7f000001);
    for (k = 0; k < total; ++k) {
        unsigned char pcm[2 * 2 * 480], pkt[12 + sizeof(pcm) + 16 + 8], nonce[12];
        unsigned len = frames * ch * 2;
        for (i = 0; i < frames; ++i, ++n) {
            const short v = (short)lrint(amp * 32767 * sin(2 * M_PI * hz * (double)n / rate));
            unsigned c;
            for (c = 0; c < ch; ++c) {   /* big-endian */
                pcm[(i * ch + c) * 2] = (unsigned char)((unsigned short)v >> 8);
                pcm[(i * ch + c) * 2 + 1] = (unsigned char)v;
            }
        }
        pkt[0] = 0x80;
        pkt[1] = 0x60;
        pkt[2] = (unsigned char)(seq >> 8);
        pkt[3] = (unsigned char)seq;
        ++seq;
        pkt[4] = (unsigned char)(ts >> 24); pkt[5] = (unsigned char)(ts >> 16); pkt[6] = (unsigned char)(ts >> 8); pkt[7] = (unsigned char)ts;
        ts += frames;
        memset(pkt + 8, 0x11, 4);
        memset(nonce, 0, 12);
        nonce[4] = (unsigned char)k;
        nonce[5] = (unsigned char)(k >> 8);
        aead_seal(KEY, nonce, pkt + 4, 8, pcm, len, pkt + 12);
        memcpy(pkt + 12 + len + 16, nonce + 4, 8);
        sendto(s, pkt, 12 + len + 16 + 8, 0, (struct sockaddr*)&a, sizeof(a));
        usleep(10000);
    }
    close(s);
}

/* Siri's route 0x319 refused (zukica's X1 F48), no music played yet in the session: Siri into the music's output,
 * 0x315 asked for it, its start kept while 0x315 is granted */
static int siri_refused(void)
{
    unsigned short dp, cp;
    struct fake_out* e;
    double hz;
    refuse_siri = 1;
    check(audio_stream_open(100, "speechRecognition", 1ull << 4, 3, KEY, &dp, &cp) == 0, "Siri stream (16 kHz mono) open, no music before");
    send_tone(dp, 16000, 1, 440, 0.5, 1.5);
    usleep(500000);
    e = out("entertainment");
    hz = e && e->loud ? e->crossings / 2.0 / (e->loud / 44100.0) : 0;
    printf("      entertainment: %llu frames (%llu with sound), peak %d, %.1f Hz\n", e ? e->frames : 0, e ? e->loud : 0,
           e ? e->peak : 0, hz);
    check(wants[2] == 1 && wants[0] == 1, "Siri: 0x319 asked, refused; 0x315 asked for it");
    check(!out("tts"), "nothing on tts (its route refused)");
    check(e && e->loud > 44100 * 1.3 && e->peak > 16000 && e->peak < 16500 && hz > 435 && hz < 445,
          "Siri on the music's output at its level, its start kept while 0x315 was granted (1.5 s sent, over 1.3 s heard)");
    audio_stream_close(100);
    audio_stop();
    printf(fails ? "AUDIO SIRI TEST FAILED\n" : "AUDIO SIRI TEST OK\n");
    return fails ? 1 : 0;
}

/* the video frames' NAL lengths (cp_annexb.h): a length that runs past the frame, or wraps, ends the conversion */
static void frames_bounds(void)
{
    static const unsigned char two[] = {0, 0, 0, 2, 0x65, 0xaa, 0, 0, 0, 1, 0x41};
    static const unsigned char wrap[] = {0, 0, 0, 1, 0x41, 0xff, 0xff, 0xff, 0xfb, 1, 2, 3};
    static const unsigned char small[] = {1, 0x41, 1, 0x41, 1, 0x41};
    unsigned char out[64];
    int key;
    unsigned n = annexb(two, sizeof(two), 4, out, sizeof(out), &key);
    check(n == 11 && key && !memcmp(out, "\0\0\0\1\x65\xaa\0\0\0\1\x41", 11), "frames: two NAL units, a key frame");
    n = annexb(wrap, sizeof(wrap), 4, out, sizeof(out), &key);
    check(n == 5 && !key, "frames: a length near 2^32 ends it after the first unit");
    n = annexb(small, sizeof(small), 1, out, 12, &key);
    check(n == 10, "frames: the output's room is kept (1-byte lengths grow)");
}

/* a prompt stream that sends silence (the iPhone's Phone app on the screen) leaves the music as it is */
static void silent_prompt(void)
{
    unsigned short dp, cp;
    struct fake_out* e = out("entertainment");
    pid_t child;
    check(audio_stream_open(101, "default", 1ull << 6, 8, KEY, &dp, &cp) == 0, "prompt stream again, silent");
    child = fork();
    if (!child) {
        send_tone(dp, 24000, 1, 660, 0.0, 2.0);
        _exit(0);
    }
    {
        unsigned short mp, mc;
        check(audio_stream_open(100, "media", 1ull << 15, 9, KEY, &mp, &mc) == 0, "music with it");
        send_tone(mp, 48000, 2, 1000, 0.5, 0.8);
        e->peak = 0;
        send_tone(mp, 48000, 2, 1000, 0.5, 0.8);
        printf("      music beside a silent prompt: peak %d\n", e->peak);
        check(e->peak > 16000, "a silent prompt stream does not lower the music");
        waitpid(child, 0, 0);
        audio_stream_close(101);
        audio_stream_close(100);
        usleep(2000000);
    }
}

/* the car muted while the music sounds: the iPhone paused, and played on once the sound is back */
static void mute_pause(void)
{
    unsigned short dp, cp;
    check(audio_stream_open(100, "media", 1ull << 15, 10, KEY, &dp, &cp) == 0, "music again, for the mute");
    car_muted = 1;   /* muted before the music came */
    usleep(200000);
    send_tone(dp, 48000, 2, 1000, 0.5, 3.0);
    check(!pauses, "muted before the music: nothing");
    car_muted = 0;
    send_tone(dp, 48000, 2, 1000, 0.5, 0.5);
    car_muted = 1;
    send_tone(dp, 48000, 2, 1000, 0.5, 0.3);
    check(pauses == 1 && !plays, "muted while the music sounds: pause, once");
    send_tone(dp, 48000, 2, 1000, 0.0, 1.5);   /* the iPhone paused */
    car_muted = 0;
    send_tone(dp, 48000, 2, 1000, 0.0, 0.3);
    check(plays == 1, "unmuted: play, once");
    send_tone(dp, 48000, 2, 1000, 0.5, 0.5);
    car_muted = 1;
    send_tone(dp, 48000, 2, 1000, 0.0, 1.5);
    send_tone(dp, 48000, 2, 1000, 0.5, 0.5);   /* play pressed in CarPlay while muted */
    car_muted = 0;
    send_tone(dp, 48000, 2, 1000, 0.5, 0.3);
    check(pauses == 2 && plays == 1, "played again by the driver while muted: no play at the end");
    car_muted = 1;
    send_tone(dp, 48000, 2, 1000, 0.5, 3.5);   /* a phone that did not pause */
    car_muted = 0;
    send_tone(dp, 48000, 2, 1000, 0.5, 0.3);
    check(pauses == 3 && plays == 1, "the music never stopped: no play at the end");
    send_tone(dp, 48000, 2, 1000, 0.0, 1.5);   /* paused by the driver */
    car_muted = 1;
    send_tone(dp, 48000, 2, 1000, 0.0, 0.5);
    car_muted = 0;
    send_tone(dp, 48000, 2, 1000, 0.0, 0.3);
    check(pauses == 3 && plays == 1, "muted while already paused: nothing");
    send_tone(dp, 48000, 2, 1000, 0.5, 0.5);
    calling = 1;   /* a phone call: the mute is the call's business */
    car_muted = 1;
    send_tone(dp, 48000, 2, 1000, 0.5, 0.3);
    car_muted = 0;
    calling = 0;
    send_tone(dp, 48000, 2, 1000, 0.5, 0.3);
    check(pauses == 3 && plays == 1, "muted during a call: nothing");
    audio_stream_close(100);
    usleep(2000000);
}

/* Siri asked back while its route still holds the microphone: the route goes as soon as the voice is over */
static int siri_mic(void)
{
    unsigned short dp, cp;
    check(audio_stream_open(100, "speechRecognition", 1ull << 4, 3, KEY, &dp, &cp) == 0, "Siri stream open");
    send_tone(dp, 16000, 1, 440, 0.5, 1.0);
    usleep(800000);
    check(want_at[2] != 0, "no microphone waiting: 0x319 still kept 0.8 s after the voice");
    usleep(1200000);
    send_tone(dp, 16000, 1, 440, 0.5, 1.0);
    g_mic_busy = 1;
    usleep(800000);
    check(!want_at[2], "microphone busy: 0x319 given back within 0.8 s of the voice");
    g_mic_busy = 0;
    audio_stream_close(100);
    audio_stop();
    printf(fails ? "AUDIO SIRI MIC TEST FAILED\n" : "AUDIO SIRI MIC TEST OK\n");
    return fails ? 1 : 0;
}

int main(int argc, char** argv)
{
    void* lib = dlopen("libasound.so.2", RTLD_NOW | RTLD_GLOBAL);
    unsigned short dp, cp;
    struct fake_out* e;
    double hz;
    if (!lib) { printf("%s\n", dlerror()); return 1; }
    outs = dlsym(lib, "fake_outs");
    nouts = dlsym(lib, "fake_nouts");
    setvbuf(stdout, 0, _IOLBF, 0);
    g_opt.audio = 1;
    g_opt.alsa_out = "entertainment";
    g_opt.car_audio = 1;
    check(audio_start() == 0 && starts == 1, "audio on with the car's routing");
    if (argc > 1 && !strcmp(argv[1], "siri"))
        return siri_refused();
    if (argc > 1 && !strcmp(argv[1], "mic"))
        return siri_mic();
    frames_bounds();

    /* the music: 48 kHz stereo, 3 s of 1 kHz at -6 dBFS */
    check(audio_stream_open(100, "media", 1ull << 15, 1, KEY, &dp, &cp) == 0, "music stream (48 kHz stereo) open");
    send_tone(dp, 48000, 2, 1000, 0.5, 3.0);
    usleep(300000);
    e = out("entertainment");
    check(wants[0] == 1 && e && e->rate == 44100 && e->ch == 2, "music: 0x315 wanted once; entertainment opened at 44.1 kHz stereo");
    hz = e && e->loud ? e->crossings / 2.0 / (e->loud / 44100.0) : 0;
    check(e && e->frames > 44100 * 2.2 && e->frames < 44100 * 3.2,
          "music: about 2.7 s on the speakers (the 300 ms before the grant dropped, not played late)");
    printf("      entertainment: %llu frames (%llu with sound), peak %d, %.1f Hz\n", e ? e->frames : 0, e ? e->loud : 0,
           e ? e->peak : 0, hz);
    check(hz > 990 && hz < 1010 && e->peak > 16000 && e->peak < 16500, "music: the 1 kHz tone at its level (-6 dBFS)");

    /* a prompt on the alternate stream: 24 kHz mono, 1 s of 660 Hz, while the music goes on */
    check(audio_stream_open(101, "default", 1ull << 6, 2, KEY, &dp, &cp) == 0, "prompt stream (24 kHz mono) open");
    send_tone(dp, 24000, 1, 660, 0.5, 1.0);
    usleep(400000);
    e = out("carplay_alt");
    check(wants[1] == 1 && e && e->rate == 44100 && e->ch == 1, "prompt: 0x31A wanted; carplay_alt opened at 44.1 kHz mono");
    hz = e && e->loud ? e->crossings / 2.0 / (e->loud / 44100.0) : 0;
    printf("      carplay_alt: %llu frames, peak %d, %.1f Hz\n", e ? e->frames : 0, e ? e->peak : 0, hz);
    check(e && e->peak > 16000 && e->peak < 16500 && hz > 650 && hz < 670, "prompt: 660 Hz at its level on its own output");
    usleep(1800000);
    check(!want_at[1], "prompt over: 0x31A given back 1.5 s after its last sound");

    /* Siri: the main stream as speechRecognition, 16 kHz mono */
    audio_stream_close(100);
    check(audio_stream_open(100, "speechRecognition", 1ull << 4, 3, KEY, &dp, &cp) == 0, "Siri stream (16 kHz mono) open");
    send_tone(dp, 16000, 1, 440, 0.5, 1.0);
    usleep(400000);
    e = out("tts");
    check(wants[2] == 1 && e && e->rate == 44100 && e->ch == 1 && e->peak > 16000, "Siri: 0x319 wanted, tts at 44.1 kHz mono");
    usleep(1800000);
    check(!want_at[2], "Siri over: 0x319 given back");

    /* a prompt the car does not route: into the music's output after 4 s */
    deny_prompts = 1;
    audio_stream_close(100);
    check(audio_stream_open(100, "media", 1ull << 15, 4, KEY, &dp, &cp) == 0, "music again");
    {
        unsigned long long before = out("carplay_alt")->frames;
        send_tone(dp, 48000, 2, 1000, 0.5, 0.5);
        check(audio_stream_open(101, "default", 1ull << 6, 5, KEY, &dp, &cp) == 0, "prompt stream again");
        send_tone(dp, 24000, 1, 660, 0.5, 5.0);
        usleep(200000);
        check(out("carplay_alt")->frames == before && wants[1] == 2, "prompt not routed by the car: nothing on carplay_alt");
    }
    /* a prompt whose route the car refuses at once (0x31A not in a car without CarPlay): into the music's output at once,
     * not after 4 s */
    refuse_prompts = 1;
    audio_stream_close(101);
    usleep(2000000);
    {
        unsigned long long before = out("carplay_alt")->frames;
        struct fake_out* m = out("entertainment");
        unsigned long long loud0;
        check(audio_stream_open(101, "default", 1ull << 6, 7, KEY, &dp, &cp) == 0, "prompt stream again");
        m->peak = 0;
        loud0 = m->loud;
        send_tone(dp, 24000, 1, 660, 0.5, 1.0);
        usleep(100000);
        check(out("carplay_alt")->frames == before && m->peak > 16000 && m->peak < 17000 && m->loud - loud0 > 30000,
              "route refused: the prompt in the music's output within its first second (held 4 s it would be silent), "
              "nothing on carplay_alt");
    }
    refuse_prompts = 0;
    /* the driver picks the radio while the music plays: the iPhone told once, nothing more written; the music silent 2 s
     * then playing again (play pressed in CarPlay): 0x315 asked again */
    deny_prompts = 0;
    audio_stream_close(101);
    usleep(2000000);
    {
        unsigned long long before;
        int w;
        audio_stream_close(100);
        check(audio_stream_open(100, "media", 1ull << 15, 6, KEY, &dp, &cp) == 0, "music again, playing");
        send_tone(dp, 48000, 2, 1000, 0.5, 1.0);
        w = wants[0];
        taken0 = 1;   /* the radio picked while the music plays */
        send_tone(dp, 48000, 2, 1000, 0.5, 0.3);
        before = out("entertainment")->frames;
        send_tone(dp, 48000, 2, 1000, 0.5, 0.7);
        check(told == 1 && out("entertainment")->frames == before && wants[0] == w,
              "taken by the radio while playing: the iPhone told once, nothing written, not asked again");
        send_tone(dp, 48000, 2, 1000, 0.0, 2.5);   /* silence: the iPhone paused */
        taken0 = 0;
        check(!want_at[0], "silent 2 s while taken: the route no longer wanted");
        send_tone(dp, 48000, 2, 1000, 0.5, 0.5);
        check(want_at[0] && wants[0] == w + 1, "the music sounds again (play in CarPlay): 0x315 asked again");
    }
    /* the music's route refused after it was held (the ignition off): the iPhone told, the route given up after 2 s of
     * silence, asked again when the music sounds again */
    {
        const int t = told, w = wants[0];
        send_tone(dp, 48000, 2, 1000, 0.5, 0.5);
        refused0 = 1;
        send_tone(dp, 48000, 2, 1000, 0.5, 0.5);
        check(told == t + 1 && wants[0] == w, "refused after it was held: the iPhone told once");
        send_tone(dp, 48000, 2, 1000, 0.0, 2.8);
        check(!want_at[0], "silent 2 s after the refusal: the route no longer wanted");
        refused0 = 0;
        send_tone(dp, 48000, 2, 1000, 0.5, 0.8);
        check(want_at[0] && wants[0] == w + 1, "the music sounds again: 0x315 asked again");
    }
    silent_prompt();
    mute_pause();
    audio_stop();
    check(stops == 1 && !want_at[0], "audio off: the music's route given back, the source stopped");
    if (!fails)
        printf("AUDIO CAR TEST OK\n");
    return fails ? 1 : 0;
}
