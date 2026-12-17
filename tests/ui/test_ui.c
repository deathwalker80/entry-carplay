/* Host test of cp_ui.c: the state file written whole, "show" and "stop" read from the FIFO, a writer that does not
 * wait. */
#include "../../src/cp.h"

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct cp_options g_opt;
volatile int g_stop;
static volatile int g_back;

void say(const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    putchar('\n');
}
void airplay_screen_back(void) { ++g_back; }
static volatile int g_hidden, g_hides, g_shows;   /* the screen (cp_screen.c): CarPlay's picture hidden or shown */
int screen_hidden(void) { return g_hidden; }
void screen_hide(void) { g_hidden = 1; ++g_hides; }
void screen_show(void) { g_hidden = 0; ++g_shows; }

static int send_line(const char* fifo, const char* l)
{
    int fd = open(fifo, O_WRONLY | O_NONBLOCK), ok;
    if (fd < 0)
        return 0;
    ok = write(fd, l, strlen(l)) == (ssize_t)strlen(l);
    close(fd);
    return ok;
}

static void wait_for(volatile int* v, int want)
{
    int i;
    for (i = 0; i < 50 && *v < want; ++i)
        usleep(20000);
}

static void read_state(const char* dir, char* out)
{
    char p[256];
    FILE* f;
    snprintf(p, sizeof(p), "%s/state", dir);
    out[0] = 0;
    f = fopen(p, "r");
    if (f) {
        if (!fgets(out, 32, f))
            out[0] = 0;
        fclose(f);
    }
}

#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

int main(void)
{
    char dir[] = "/tmp/cp-ui-XXXXXX", st[32], fifo[256];
    int fd, i;
    CHECK(mkdtemp(dir));
    CHECK(!ui_start(dir));
    ui_state("starting");
    read_state(dir, st);
    CHECK(!strcmp(st, "starting\n"));
    ui_state("shown");
    read_state(dir, st);
    CHECK(!strcmp(st, "shown\n"));
    snprintf(fifo, sizeof(fifo), "%s/control", dir);
    /* the plugin's way: no waiting */
    fd = open(fifo, O_WRONLY | O_NONBLOCK);
    CHECK(fd >= 0);
    CHECK(write(fd, "show\n", 5) == 5);
    CHECK(write(fd, "bogus\nsh", 8) == 8);
    CHECK(write(fd, "ow\n", 3) == 3);
    close(fd);
    for (i = 0; i < 50 && g_back < 2; ++i)
        usleep(20000);
    CHECK(g_back == 2);
    CHECK(!g_stop);
    /* reverse gear (zukica's car): CarPlay hidden for the camera, back out of reverse; hidden already (the car icon):
     * left hidden, and "drive" does not bring it back */
    CHECK(send_line(fifo, "reverse\n"));
    wait_for(&g_hides, 1);
    CHECK(g_hides == 1 && g_hidden);
    CHECK(send_line(fifo, "drive\n"));
    wait_for(&g_shows, 1);
    CHECK(g_shows == 1 && !g_hidden);
    screen_hide();
    CHECK(send_line(fifo, "reverse\ndrive\nshow\n"));
    wait_for(&g_back, 3);
    CHECK(g_back == 3 && g_hides == 2 && g_shows == 1 && g_hidden);
    CHECK(send_line(fifo, "drive\n"));
    usleep(200000);
    CHECK(g_shows == 1);
    /* the incoming call popup (oguzkarcan's #12): hidden while it rings, back after; reverse and ringing together:
     * back only when both are over */
    g_hidden = 0;
    CHECK(send_line(fifo, "ring\n"));
    wait_for(&g_hides, 3);
    CHECK(g_hides == 3 && g_hidden);
    CHECK(send_line(fifo, "ring-end\n"));
    wait_for(&g_shows, 2);
    CHECK(g_shows == 2 && !g_hidden);
    CHECK(send_line(fifo, "reverse\nring\n"));
    wait_for(&g_hides, 4);
    usleep(100000);
    CHECK(g_hides == 4 && g_hidden);
    CHECK(send_line(fifo, "drive\n"));
    usleep(200000);
    CHECK(g_shows == 2 && g_hidden);
    CHECK(send_line(fifo, "ring-end\n"));
    wait_for(&g_shows, 3);
    CHECK(g_shows == 3 && !g_hidden);
    /* the menu's "Stop Apple CarPlay": DIR/stopped written, then the session told to end */
    fd = open(fifo, O_WRONLY | O_NONBLOCK);
    CHECK(fd >= 0);
    CHECK(write(fd, "stop\n", 5) == 5);
    close(fd);
    for (i = 0; i < 50 && !g_stop; ++i)
        usleep(20000);
    CHECK(g_stop == 1);
    snprintf(fifo, sizeof(fifo), "%s/stopped", dir);
    {
        FILE* f = fopen(fifo, "r");
        char b[16] = "";
        CHECK(f);
        CHECK(fgets(b, sizeof(b), f) && !strcmp(b, "menu\n"));
        fclose(f);
    }
    CHECK(g_back == 3);
    snprintf(fifo, sizeof(fifo), "%s/control", dir);
    ui_stop();
    /* no reader any more: the plugin's open fails at once (ENXIO), it never waits */
    fd = open(fifo, O_WRONLY | O_NONBLOCK);
    CHECK(fd < 0 && errno == ENXIO);
    puts("UI TEST OK");
    return 0;
}
