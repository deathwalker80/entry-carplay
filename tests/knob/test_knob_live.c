/* the controller reader with a fake vMOST library (fake_vmost.c): protocol choice, decoding, the key lines to
 * CarPlay, registrations given back, one disconnection only */
#include <dlfcn.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>
#include <stdint.h>
#include "cp.h"
struct cp_options g_opt;
volatile int g_stop;
static int fails;
static char lines[64][32];
static int nlines;
void say(const char* fmt, ...) { va_list a; va_start(a, fmt); printf("      "); vprintf(fmt, a); va_end(a); putchar('\n'); fflush(stdout); }
long long ms_now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000LL + t.tv_nsec / 1000000; }
void input_line(const char* l) { if (nlines < 64) snprintf(lines[nlines++], 32, "%s", l); }
static int backs;
void airplay_screen_back(void) { ++backs; knob_forward(1); }
static int bars, bar_pct, bar_word, bar_muted, in_call, prompting, on_screen = 1;
int airplay_in_call(void) { return in_call; }
int audio_prompt_sounding(void) { return prompting; }
int screen_picture(void) { return on_screen; }
void volume_bar_show(int pct, int word, int muted) { ++bars; bar_pct = pct; bar_word = word; bar_muted = muted; }
int file_read(const char* path, void* buf, unsigned cap)
{
    FILE* f = fopen(path, "rb");
    int n;
    if (!f)
        return -1;
    n = (int)fread(buf, 1, cap, f);
    fclose(f);
    return n;
}
static void check(int ok, const char* what) { printf("%s: %s\n", ok ? "ok  " : "FAIL", what); if (!ok) ++fails; }
static int has(const char* l) { int i; for (i = 0; i < nlines; ++i) if (!strcmp(lines[i], l)) return 1; return 0; }

static int wfd;
static void msg2(unsigned fb, unsigned inst, unsigned fkt, unsigned op, const unsigned char* d, unsigned n)
{
    unsigned char h[6] = {(unsigned char)fb, (unsigned char)inst, (unsigned char)fkt, (unsigned char)(fkt >> 8), (unsigned char)op,
                          (unsigned char)n};
    if (write(wfd, h, 6) != 6 || (n && write(wfd, d, n) != (ssize_t)n))
        exit(2);
    usleep(150000);
}
/* the last send of that function since index from, or -1 */
static int sent_fkt(void* lib, int from, unsigned fkt)
{
    int* sends = dlsym(lib, "fake_sends");
    uint16_t* f = dlsym(lib, "fake_fkt");
    int i, at = -1;
    for (i = from; i < *sends && i < 512; ++i)
        if (f[i] == fkt)
            at = i;
    return at;
}
static void msg(unsigned inst, unsigned fkt, const unsigned char* d, unsigned n)
{
    unsigned char h[6] = {0xe5, (unsigned char)inst, (unsigned char)fkt, (unsigned char)(fkt >> 8), 0xc, (unsigned char)n};
    if (write(wfd, h, 6) != 6 || write(wfd, d, n) != (ssize_t)n)
        exit(2);
    usleep(30000);
}

int main(void)
{
    void* lib;
    int s, *sends, *regs, *deregs, *discs;
    uint16_t* last;
    struct sockaddr_un a;
    int (*wfn)(void);
    setvbuf(stdout, 0, _IOLBF, 0);
    /* vmostd's socket, as on the unit (only looked at) */
    unlink("/tmp/vmost_sockstream");
    s = socket(AF_UNIX, SOCK_STREAM, 0);
    memset(&a, 0, sizeof(a));
    a.sun_family = AF_UNIX;
    strcpy(a.sun_path, "/tmp/vmost_sockstream");
    if (bind(s, (struct sockaddr*)&a, sizeof(a))) { perror("bind"); return 1; }
    lib = dlopen("libvmostclient.so.1", RTLD_NOW | RTLD_GLOBAL);
    if (!lib) { printf("%s\n", dlerror()); return 1; }
    sends = dlsym(lib, "fake_sends"); regs = dlsym(lib, "fake_registers");
    deregs = dlsym(lib, "fake_deregisters"); discs = dlsym(lib, "fake_disconnects");
    wfn = (int (*)(void))dlsym(lib, "fake_write_fd");
    last = dlsym(lib, "fake_last_fkt");

    /* the older protocol (an F-series controller): CCS35up silent, then C10 / C20 */
    knob_start();
    usleep(300000);
    wfd = wfn();
    check(*regs == 8 && *sends == 12, "the copies on (controller, routing, f3.08, volume level, radio panel, wheel); CCS35up, the routing table, the level, two keys and five of the wheel read");
    usleep(2200000);
    check(*sends == 14, "silent CCS35up: the older functions read too");
    {
        static const unsigned char r0[] = {1, 0x1d, 5, 0x10, 0x00, 0x1e, 0};   /* first position: the base */
        static const unsigned char r1[] = {1, 0x1d, 6, 0x10, 0x02, 0x1e, 0};   /* +2 */
        static const unsigned char r2[] = {1, 0x1d, 7, 0x0f, 0xff, 0x1e, 0};   /* -3, across the byte */
        static const unsigned char push[] = {1, 0x1d, 8, 1, 0, 0x1e, 1}, rel[] = {1, 0x1d, 9, 0, 0, 0x1e, 1};
        static const unsigned char up[] = {1, 0x1d, 10, 1, 1, 0x1d, 0}, upr[] = {1, 0x1d, 11, 0, 0, 0x1d, 0};
        static const unsigned char back[] = {1, 0x1d, 12, 1, 0, 0x00, 0x02}, backr[] = {1, 0x1d, 13, 0, 0, 0x00, 0x02};
        static const unsigned char c46[] = {1, 0x00, 0x20, 1, 0, 0, 0, 0xff};   /* the other protocol: ignored now */
        msg(1, 0xc10, r0, 7); msg(1, 0xc10, r1, 7); msg(1, 0xc10, r2, 7);
        msg(1, 0xc20, push, 7); msg(1, 0xc20, rel, 7); msg(1, 0xc20, up, 7); msg(1, 0xc20, upr, 7);
        msg(1, 0xc20, back, 7); msg(1, 0xc20, backr, 7); msg(3, 0xc46, c46, 8);
    }
    usleep(200000);
    knob_stop();
    {
        int i;
        for (i = 0; i < nlines; ++i)
            printf("      line: %s\n", lines[i]);
    }
    check(has("R 65536 2") && has("R 65536 -3"), "turns +2 and -3 (16-bit position)");
    check(has("K 23 1") && has("K 23 0") && has("K 19 1") && has("K 19 0") && has("K 4 1") && has("K 4 0"),
          "push, tilt up, BACK to CarPlay");
    check(nlines == 8, "nothing from the protocol not kept, nothing twice");
    check(*deregs == 8 && *discs == 1, "eight copies given back, one disconnection");

    /* CCS35up (a G controller): answers at once, the older protocol never read */
    nlines = 0;
    knob_start();
    usleep(300000);
    wfd = wfn();
    {
        static const unsigned char p0[] = {1, 0x01, 0x00, 0, 0, 0, 0, 0xff}, p1[] = {2, 0x01, 0x01, 0, 0, 0, 0, 0xff};
        static const unsigned char push[] = {3, 0x01, 0x01, 1, 0, 0, 0, 0xff}, tl[] = {4, 0x01, 0x01, 0, 10, 0, 0, 0xff};
        static const unsigned char c0[] = {0, 0, 0, 0, 0, 0, 0}, menu[] = {1, 0, 0, 0, 0, 0, 0}, rest[] = {4, 7, 7, 7, 7, 7, 7};
        msg(3, 0xc46, p0, 8); msg(3, 0xc46, p1, 8); msg(3, 0xc46, push, 8); msg(3, 0xc46, tl, 8);
        msg(3, 0xc47, c0, 7); msg(3, 0xc47, menu, 7); msg(3, 0xc47, rest, 7);
    }
    usleep(2300000);
    check(*sends == 12, "CCS35up answered: the older protocol not read");
    knob_stop();
    {
        int i;
        for (i = 0; i < nlines; ++i)
            printf("      line: %s\n", lines[i]);
    }
    check(has("R 65536 1") && has("K 23 1") && has("K 23 0") && has("K 21 1") && has("K 3 1") && has("K 3 0"),
          "CCS35up: turn, push, tilt left (clock 10), MENU down and up (4 = finger resting: up)");
    check(*deregs == 8 && *discs == 1, "eight copies given back, one disconnection");

    /* CarPlay hidden: nothing to CarPlay; the push held 2 s brings it back, a short push does not */
    nlines = 0;
    knob_start();
    usleep(300000);
    wfd = wfn();
    knob_forward(0);
    {
        static const unsigned char r0[] = {1, 0x1d, 5, 0x10, 0x00, 0x1e, 0}, r1[] = {1, 0x1d, 6, 0x10, 0x02, 0x1e, 0};
        static const unsigned char push[] = {1, 0x1d, 8, 1, 0, 0x1e, 1}, rel[] = {1, 0x1d, 9, 0, 0, 0x1e, 1};
        msg(1, 0xc10, r0, 7); msg(1, 0xc10, r1, 7);
        usleep(2300000);   /* the older protocol read after 2 s of silence; these came before: CCS35up silent */
        msg(1, 0xc10, r0, 7); msg(1, 0xc10, r1, 7);
        msg(1, 0xc20, push, 7);
        usleep(500000);
        msg(1, 0xc20, rel, 7);   /* short */
        usleep(300000);
        check(backs == 0 && nlines == 0, "hidden: turns and a short push go nowhere");
        msg(1, 0xc20, push, 7);
        usleep(2400000);
        check(backs == 1, "hidden: the push held 2 s brings CarPlay back");
        msg(1, 0xc20, rel, 7);
        usleep(200000);
    }
    knob_stop();

    /* the library drops the connection itself: no deregistration, no second disconnection (it would abort) */
    knob_start();
    usleep(300000);
    *(int*)dlsym(lib, "connected") = 0;
    usleep(300000);
    knob_stop();
    check(*deregs == 0 && *discs == 0, "connection dropped by the library: nothing more called on it");
    /* --vmost-watch: 121 copies on (0x24.0x70 and 0xF3 up to instance 0x10 among them), the ConnectionMaster's table
     * read at the start and at the end only (one second), all given back, one disconnection */
    vmost_watch(1);
    check(*regs == 121 && *sends == 2 && *deregs == 121 && *discs == 1,
          "watch: 121 copies, two table reads, given back");
    check(last[0] == 0xc03 && last[1] == 0xc03, "watch: the reads are of the table 0xC03");
    /* the car's sound: the source registered on the reader, the screen's controller joining and leaving it, the
     * music's route asked, granted, given back to the source it replaced, the source deregistered */
    {
        int* oregs = dlsym(lib, "fake_owner_regs");
        int* oderegs = dlsym(lib, "fake_owner_deregs");
        int* ofb = dlsym(lib, "fake_owner_fb");
        int* oinst = dlsym(lib, "fake_owner_inst");
        unsigned char (*fd4)[4] = dlsym(lib, "fake_data");
        static const unsigned char t001[] = {0, 0, 0x00, 0x01, 1}, t315[] = {0, 0, 0x03, 0x15, 1}, nr2[] = {2},
                                   sasm[] = {0x24, 0x70, 2, 4, 0x10, 0x11, 0x12, 0x13};
        int at, from;
        car_audio_start();
        usleep(400000);
        wfd = wfn();
        check(*oregs == 1 && *ofb == 0x24 && *oinst == 0x70, "sound: registered as the owner of 24.70");
        knob_start();
        usleep(200000);
        knob_stop();
        usleep(200000);
        check(*discs == 0 && *oderegs == 0, "sound: the screen's controller came and went, the reader stayed");
        from = *sends;
        source_want(0, 1);
        usleep(300000);
        check(sent_fkt(lib, from, 0xc03) >= 0, "sound: the table read before 0x315");
        msg2(0x03, 0x00, 0xc03, 0xc, t001, 5);
        usleep(200000);
        at = sent_fkt(lib, from, 0x053);
        check(at >= 0 && fd4[at][2] == 0x03 && fd4[at][3] == 0x15, "sound: BuildHighSyncConnection 0x315 sent");
        msg2(0x24, 0x70, 0x101, 0x2, nr2, 1);
        check(sent_fkt(lib, from, 0x200) >= 0, "sound: the car's Allocate 2 asks the audio stream manager");
        msg2(0xf3, 0x08, 0x200, 0xc, sasm, 8);
        at = sent_fkt(lib, from, 0x101);
        check(at >= 0 && fd4[at][0] == 2 && fd4[at][2] == 0x10, "sound: the channels given to the car");
        {
            unsigned char ack[2] = {fd4[sent_fkt(lib, from, 0x053)][0], fd4[sent_fkt(lib, from, 0x053)][1]};
            msg2(0x03, 0x00, 0x053, 0xd, ack, 2);
        }
        check(source_held(0), "sound: 0x315 granted");
        {   /* the volume level and the radio panel's keys, CarPlay the source playing */
            static const unsigned char a[] = {1, 0, 20, 0, 60}, b[] = {1, 0, 30, 0, 60}, c[] = {1, 0, 36, 0, 60},
                                       ph[] = {1, 0, 45, 25, 60}, one[] = {1}, two[] = {2}, none[] = {0};
            knob_start();
            usleep(1500000);
            nlines = 0;
            msg2(0x20, 0x00, 0xc08, 0xc, a, 5);
            check(bars == 1 && bar_pct == 33 && bar_word == VOL_ENTERTAINMENT, "volume: a level shows the bar");
            prompting = 1;
            msg2(0x20, 0x00, 0xc08, 0xc, b, 5);
            check(bars == 2 && bar_pct == 50 && bar_word == VOL_NAVIGATION, "volume: a prompt sounding: Navigation");
            in_call = 1;
            msg2(0x20, 0x00, 0xc08, 0xc, ph, 5);
            check(bars == 3 && bar_word == VOL_PHONE, "volume: in a call: Phone call");
            in_call = prompting = 0;
            msg2(0x15, 0x0c, 0xc04, 0xc, one, 1);
            msg2(0x15, 0x0c, 0xc04, 0xc, none, 1);
            check(bars == 4 && bar_muted && bar_pct == 0, "volume: the audio knob pressed: muted");
            on_screen = 0;
            msg2(0x20, 0x00, 0xc08, 0xc, c, 5);
            check(bars == 4, "volume: CarPlay off the screen: no bar (iDrive's own)");
            on_screen = 1;
            msg2(0x15, 0x0c, 0xc07, 0xc, two, 1);
            msg2(0x15, 0x0c, 0xc07, 0xc, none, 1);
            msg2(0x15, 0x0c, 0xc07, 0xc, one, 1);
            msg2(0x15, 0x0c, 0xc07, 0xc, one, 1);
            msg2(0x15, 0x0c, 0xc07, 0xc, none, 1);
            check(nlines == 4 && has("K 87 1") && has("K 87 0") && has("K 88 1") && has("K 88 0"),
                  "radio panel: next and previous to CarPlay, once each");
            {   /* the thumbwheel */
                static const unsigned char n1[] = {0x7d}, n2[] = {0x7e}, rest[] = {0x7f}, noinfo[] = {0xff}, pv[] = {0x81};
                nlines = 0;
                msg2(0x15, 0x02, 0xc30, 0xc, rest, 1);
                msg2(0x15, 0x02, 0xc30, 0xc, noinfo, 1);
                check(nlines == 0, "wheel: at rest and no information: nothing");
                msg2(0x15, 0x02, 0xc30, 0xc, n1, 1);
                msg2(0x15, 0x02, 0xc30, 0xc, rest, 1);
                msg2(0x15, 0x02, 0xc30, 0xc, n2, 1);
                check(nlines == 2 && has("K 87 1") && has("K 87 0"), "wheel: one turn, several statuses: next once");
                usleep(450000);
                nlines = 0;
                msg2(0x15, 0x02, 0xc30, 0xc, pv, 1);
                check(nlines == 2 && has("K 88 1") && has("K 88 0"), "wheel: still, then the other way: previous");
                usleep(450000);
                nlines = 0;
                in_call = 1;
                msg2(0x15, 0x02, 0xc30, 0xc, n1, 1);
                in_call = 0;
                check(nlines == 0, "wheel: in a call: nothing");
                usleep(450000);
                msg2(0x15, 0x02, 0x400, 0xc, one, 1);
                msg2(0x15, 0x02, 0xc30, 0xc, n1, 1);
                usleep(450000);
                msg2(0x15, 0x02, 0xc30, 0xc, n1, 1);
                check(nlines == 0, "wheel: after the phone button it scrolls the car's list: nothing");
                /* tried again and again: the phone's list closes 4 s after the last turn inside it, and a turn that
                 * finds it closed does not keep it open */
                usleep(3200000);
                msg2(0x15, 0x02, 0xc30, 0xc, n1, 1);
                check(nlines == 0, "wheel: 3.2 s later the list is still open: nothing");
                usleep(4200000);
                msg2(0x15, 0x02, 0xc30, 0xc, n1, 1);
                check(nlines == 0, "wheel: just as the list closes: still no track");
                usleep(600000);
                msg2(0x15, 0x02, 0xc30, 0xc, n1, 1);
                check(nlines == 2 && has("K 87 1"), "wheel: the list closed: next again");
                {   /* MODE's list: 10 s; its release opens nothing */
                    static const unsigned char up[] = {0};
                    usleep(450000);
                    nlines = 0;
                    msg2(0x15, 0x02, 0x513, 0xc, up, 1);
                    msg2(0x15, 0x02, 0xc30, 0xc, n1, 1);
                    check(nlines == 2, "wheel: a button's release alone opens no list");
                }
            }
            knob_stop();
        }
        msg2(0x03, 0x00, 0xc03, 0xc, t315, 5);   /* 0x001 left: what 0x315 replaced */
        from = *sends;
        {   /* the session's end: 0x001 built again, then the table shows 0x315 gone */
            pthread_t t;
            pthread_create(&t, 0, (void* (*)(void*))car_audio_stop, 0);
            usleep(500000);
            at = sent_fkt(lib, from, 0x053);
            check(at >= 0 && fd4[at][2] == 0x00 && fd4[at][3] == 0x01, "sound given back: 0x001 built again");
            if (at >= 0) {
                unsigned char ack[2] = {fd4[at][0], fd4[at][1]};
                msg2(0x03, 0x00, 0x053, 0xd, ack, 2);
            }
            msg2(0x03, 0x00, 0xc03, 0xc, t001, 5);
            pthread_join(t, 0);
        }
        check(*oderegs == 1 && *discs == 1, "sound: 24.70 deregistered, the reader stopped, one disconnection");
    }
    if (!fails)
        printf("KNOB LIVE TEST OK\n");
    unlink("/tmp/vmost_sockstream");
    return fails ? 1 : 0;
}
