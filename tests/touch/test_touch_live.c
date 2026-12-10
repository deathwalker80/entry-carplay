/* live test of cp_touch_evo.c on the host's loopback: a fake HMI socket on UDP 30567 (SO_REUSEADDR, as the head unit's),
 * a fake touchscreen sending from a fixed port. Checks: the probe reads the touches without taking them; --touch takes
 * them from the HMI while on, gives CarPlay the reports scaled to the screen, and gives them back at the end. Root. */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include "cp.h"
struct cp_options g_opt;
volatile int g_stop;
static int fails, reports, last_x = -1, last_y = -1, last_tip = -1;
void say(const char* fmt, ...) { va_list a; va_start(a, fmt); printf("      "); vprintf(fmt, a); va_end(a); putchar('\n'); fflush(stdout); }
long long ms_now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000LL + t.tv_nsec / 1000000; }
void airplay_hid(unsigned uid, const unsigned char* r, unsigned n)
{
    if (uid != HID_TOUCH || n != 12)
        return;
    ++reports;
    last_tip = r[1];
    last_x = r[2] | (r[3] << 8);
    last_y = r[4] | (r[5] << 8);
}
static void check(int ok, const char* what) { printf("%s: %s\n", ok ? "ok  " : "FAIL", what); if (!ok) ++fails; }

static int hmi, screen;
static unsigned char seq;
static void send_touch(int x, int y, int state)
{
    unsigned char p[16 + 96], data[48];
    struct sockaddr_in a;
    int r;
    memset(p, 0, sizeof(p));
    memset(data, 0, sizeof(data));
    p[0] = 0xb0; p[1] = 0x04; p[2] = 0x80; p[3] = 0x02; p[7] = sizeof(p) - 8;
    data[16] = 0; data[17] = 1;
    data[18] = (unsigned char)(x >> 8); data[19] = (unsigned char)x; data[20] = (unsigned char)(y >> 8); data[21] = (unsigned char)y;
    data[22] = 5; data[23] = (unsigned char)((state << 4) | 2);
    for (r = 0; r < 12; ++r) {
        unsigned char* q = p + 16 + r * 8;
        q[1] = r == 0 ? 0xc5 : r == 11 ? 0xc3 : 0xc1;
        q[3] = seq++;
        memcpy(q + 4, data + r * 4, 4);
    }
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(30567);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sendto(screen, p, sizeof(p), 0, (struct sockaddr*)&a, sizeof(a));
}
static int hmi_got(void)
{
    unsigned char b[512];
    int n = 0;
    struct pollfd pf = {hmi, POLLIN, 0};
    while (poll(&pf, 1, 100) > 0 && recv(hmi, b, sizeof(b), 0) > 0) {
        ++n;
        if (getenv("SHOW"))
            printf("      HMI: x %d state %d\n", (b[16 + 2 * 8 + 4 + 2] << 8) | b[16 + 4 * 8 + 4 + 3], b[16 + 5 * 8 + 4 + 3] >> 4);
    }
    return n;
}
static void* sender(void* arg)
{
    int i;
    (void)arg;
    usleep(500000);
    for (i = 0; i < 10; ++i) {
        send_touch(i == 9 ? 1279 : 0, i == 9 ? 479 : 0, i == 0 ? 1 : 2);
        usleep(100000);
    }
    return 0;
}

int main(void)
{
    struct sockaddr_in a;
    int one = 1, n;
    pthread_t t;
    setvbuf(stdout, 0, _IOLBF, 0);
    hmi = socket(AF_INET, SOCK_DGRAM, 0);
    const int shared = getenv("NOREUSE") != 0;   /* an HMI socket that refuses sharing the port */
    if (!shared)
        setsockopt(hmi, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(30567);
    if (bind(hmi, (struct sockaddr*)&a, sizeof(a))) { perror("hmi bind"); return 1; }
    screen = socket(AF_INET, SOCK_DGRAM, 0);
    a.sin_port = htons(30501);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(screen, (struct sockaddr*)&a, sizeof(a))) { perror("screen bind"); return 1; }
    g_opt.width = 800; g_opt.height = 480; g_opt.touch_panel_w = 1280; g_opt.touch_panel_h = 480;

    /* the probe: reads, the HMI keeps everything */
    pthread_create(&t, 0, sender, 0);
    touch_probe(2);
    pthread_join(t, 0);
    n = hmi_got();
    check(n == 10, "probe: the HMI got all 10 touches");

    /* --touch: taken */
    reports = 0;
    touch_start();
    usleep(200000);
    send_touch(640, 240, 1);   /* the first one shows the sender: the HMI gets it too */
    usleep(300000);
    hmi_got();
    send_touch(1279, 479, 1);
    usleep(200000);
    send_touch(640, 240, 2);
    usleep(200000);
    send_touch(640, 240, 3);
    usleep(300000);
    n = hmi_got();
    printf("      HMI got %d while taken, %d reports, last %d,%d tip %d\n", n, reports, last_x, last_y, last_tip);
    if (shared)
        check(n == 0, "touch, port not shared: the firewall rule keeps the touches from the HMI (copies to CarPlay)");
    else
        check(n == 0, "touch: the HMI gets nothing while CarPlay has the touches");
    check(reports >= 3, "touch: CarPlay got the reports");
    check(last_tip == 0 && last_x == 400 && last_y == 240, "touch: 640,240 of 1280x480 is 400,240 of 800x480, then up");
    touch_stop();
    send_touch(10, 10, 1);
    usleep(200000);
    check(hmi_got() == 1, "touch off: the HMI has its touches again");
    check(system("iptables -S INPUT | grep -q -e '--dport 30567'") != 0, "no firewall rule left");
    if (!fails)
        printf("TOUCH LIVE TEST OK\n");
    return fails ? 1 : 0;
}
