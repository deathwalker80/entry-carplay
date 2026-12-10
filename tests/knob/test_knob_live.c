/* the controller reader with a fake vMOST library (fake_vmost.c): protocol choice, decoding, the key lines to
 * CarPlay, registrations given back, one disconnection only */
#include <dlfcn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>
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
static void check(int ok, const char* what) { printf("%s: %s\n", ok ? "ok  " : "FAIL", what); if (!ok) ++fails; }
static int has(const char* l) { int i; for (i = 0; i < nlines; ++i) if (!strcmp(lines[i], l)) return 1; return 0; }

static int wfd;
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

    /* the older protocol (an F-series controller): CCS35up silent, then C10 / C20 */
    knob_start();
    usleep(300000);
    wfd = wfn();
    check(*regs == 4 && *sends == 4, "three copies of the controller and one of the audio routing on, CCS35up and the routing table read");
    usleep(2200000);
    check(*sends == 6, "silent CCS35up: the older functions read too");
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
    check(*deregs == 4 && *discs == 1, "four copies given back, one disconnection");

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
    check(*sends == 4, "CCS35up answered: the older protocol not read");
    knob_stop();
    {
        int i;
        for (i = 0; i < nlines; ++i)
            printf("      line: %s\n", lines[i]);
    }
    check(has("R 65536 1") && has("K 23 1") && has("K 23 0") && has("K 21 1") && has("K 3 1") && has("K 3 0"),
          "CCS35up: turn, push, tilt left (clock 10), MENU down and up (4 = finger resting: up)");
    check(*deregs == 4 && *discs == 1, "four copies given back, one disconnection");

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
    /* --vmost-watch: 109 copies on, nothing sent, all given back, one disconnection */
    vmost_watch(1);
    check(*regs == 109 && *sends == 0 && *deregs == 109 && *discs == 1, "watch: 109 copies, nothing sent, given back");
    if (!fails)
        printf("KNOB LIVE TEST OK\n");
    unlink("/tmp/vmost_sockstream");
    return fails ? 1 : 0;
}
