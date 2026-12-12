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
    CHECK(g_back == 2);
    snprintf(fifo, sizeof(fifo), "%s/control", dir);
    ui_stop();
    /* no reader any more: the plugin's open fails at once (ENXIO), it never waits */
    fd = open(fifo, O_WRONLY | O_NONBLOCK);
    CHECK(fd < 0 && errno == ENXIO);
    puts("UI TEST OK");
    return 0;
}
