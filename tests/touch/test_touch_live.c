/* live test of cp_touch_evo.c on the host's loopback: a fake HMI socket on UDP 30567 (SO_REUSEADDR, as the head unit's),
 * a fake touchscreen sending from a fixed port. Checks: the probe reads the touches without taking them; --touch takes
 * them from the HMI while on, gives CarPlay the reports scaled to the screen, and gives them back at the end. Root. */
#include <arpa/inet.h>
#include <linux/if_ether.h>
#include <linux/if_packet.h>
#include <net/if.h>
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
static char logbuf[1 << 16];
void say(const char* fmt, ...)
{
    va_list a;
    char line[512];
    va_start(a, fmt);
    vsnprintf(line, sizeof(line), fmt, a);
    va_end(a);
    printf("      %s\n", line);
    fflush(stdout);
    if (strlen(logbuf) + strlen(line) + 2 < sizeof(logbuf)) {
        strcat(logbuf, line);
        strcat(logbuf, "\n");
    }
}
long long ms_now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000LL + t.tv_nsec / 1000000; }
void source_input(long long at, int to_idrive) { (void)at; (void)to_idrive; }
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
    /* MINI 8.8 inch, the factory's: CarPlay 1180x480 inside the round bezel, 50 px left out on each side */
    g_opt.width = 1180; g_opt.margin_x = 50;
    touch_start();
    usleep(200000);
    send_touch(640, 240, 1);
    usleep(300000);
    check(last_x == 590 && last_y == 240, "MINI: the screen's middle (640) is the picture's middle (590)");
    send_touch(50, 240, 2);
    usleep(200000);
    check(last_x == 0, "MINI: the bezel's inner edge (50) is the picture's left edge");
    send_touch(10, 240, 2);
    usleep(200000);
    check(last_x == 0, "MINI: a touch under the left margin goes to the picture's edge");
    send_touch(1279, 240, 2);
    usleep(200000);
    check(last_x == 1179, "MINI: a touch under the right margin goes to the picture's right edge (1179)");
    send_touch(1279, 240, 3);
    usleep(300000);
    touch_stop();
    /* MINI 6.5 inch, the factory's: CarPlay 711x480 from 44 on the 800x480 screen (45 left out on the right) */
    g_opt.screen_w = 800; g_opt.width = 711; g_opt.margin_x = 44;
    touch_start();
    usleep(200000);
    send_touch(640, 240, 1);
    usleep(300000);
    check(last_x == 356 && last_y == 240, "MINI 6.5: the panel's middle (640 of 1280) is the screen's 400, the picture's 356");
    send_touch(1279, 240, 2);
    usleep(200000);
    check(last_x == 710, "MINI 6.5: a touch under the right margin goes to the picture's right edge (710)");
    send_touch(30, 240, 2);
    usleep(200000);
    check(last_x == 0, "MINI 6.5: a touch under the left margin goes to the picture's left edge");
    send_touch(30, 240, 3);
    usleep(300000);
    touch_stop();
    g_opt.screen_w = 0; g_opt.width = 800; g_opt.margin_x = 0;
    hmi_got();
    send_touch(10, 10, 1);
    usleep(200000);
    check(hmi_got() == 1, "touch off: the HMI has its touches again");
    check(system("iptables -S INPUT | grep -q -e '--dport 30567'") != 0, "no firewall rule left");
    /* --touch-sniff: the touches on UDP 30567 and a TCP connection to 30502, every packet listed, the HMI untouched */
    {
        int ls = socket(AF_INET, SOCK_STREAM, 0), cs = socket(AF_INET, SOCK_STREAM, 0), one = 1, as;
        struct sockaddr_in a;
        memset(&a, 0, sizeof(a));
        a.sin_family = AF_INET;
        a.sin_port = htons(30502);
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
        bind(ls, (struct sockaddr*)&a, sizeof(a));
        listen(ls, 1);
        logbuf[0] = 0;
        pthread_create(&t, 0, sender, 0);
        {
            pthread_t st;
            pthread_create(&st, 0, (void* (*)(void*))touch_sniff, (void*)2);
            usleep(300000);
            connect(cs, (struct sockaddr*)&a, sizeof(a));
            as = accept(ls, 0, 0);
            send(cs, "\xb0\x04\x80\x02touch", 9, 0);
            {   /* other traffic: not listed (the kernel filter); IPv6 to 30567: listed */
                struct sockaddr_in o;
                struct sockaddr_in6 o6;
                int u = socket(AF_INET, SOCK_DGRAM, 0), u6 = socket(AF_INET6, SOCK_DGRAM, 0);
                memset(&o, 0, sizeof(o));
                o.sin_family = AF_INET;
                o.sin_port = htons(40000);
                o.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
                sendto(u, "other", 5, 0, (struct sockaddr*)&o, sizeof(o));
                {   /* the host may have no IPv6: the packet put on the loopback by a packet socket of our own */
                    unsigned char v6[40 + 8 + 3];
                    struct sockaddr_ll ll;
                    int ps6 = socket(AF_PACKET, SOCK_DGRAM, htons(ETH_P_IPV6));
                    memset(v6, 0, sizeof(v6));
                    v6[0] = 0x60;
                    v6[5] = 11;      /* payload length */
                    v6[6] = 17;      /* UDP */
                    v6[7] = 64;
                    v6[23] = 1;      /* ::1 */
                    v6[39] = 1;      /* ::1 */
                    v6[40] = 0xa0; v6[41] = 0x28;   /* port 41000 */
                    v6[42] = 0x77; v6[43] = 0x67;   /* port 30567 */
                    v6[45] = 11;
                    memcpy(v6 + 48, "six", 3);
                    memset(&ll, 0, sizeof(ll));
                    ll.sll_family = AF_PACKET;
                    ll.sll_protocol = htons(ETH_P_IPV6);
                    ll.sll_ifindex = (int)if_nametoindex("lo");
                    ll.sll_halen = 6;
                    if (sendto(ps6, v6, sizeof(v6), 0, (struct sockaddr*)&ll, sizeof(ll)) < 0)
                        perror("ipv6 inject");
                    close(ps6);
                }
                (void)o6;
                close(u);
                close(u6);
            }
            pthread_join(t, 0);
            pthread_join(st, 0);
        }
        close(cs);
        close(as);
        close(ls);
        n = hmi_got();
        check(n == 10, "sniff: the HMI got all 10 touches");
        check(strstr(logbuf, "UDP 127.0.0.1:") && strstr(logbuf, "-> 127.0.0.1:30567 len 112: b0 04 80 02"),
              "sniff: the touch datagrams listed with their first bytes");
        check(strstr(logbuf, "-> 127.0.0.1:30502 SYN") && strstr(logbuf, "len 9: b0 04 80 02 74 6f 75 63 68"),
              "sniff: the TCP connection to 30502 listed (SYN, then the data)");
        check(!strstr(logbuf, ":40000"), "sniff: other traffic left out by the kernel filter");
        check(strstr(logbuf, "UDP6 ::1:") && strstr(logbuf, "-> ::1:30567 len 3: 73 69 78"), "sniff: IPv6 to 30567 listed");
        check(strstr(logbuf, "UDP to 30567:") && strstr(logbuf, "finger contacts decoded") && !strstr(logbuf, " 0 finger contacts"),
              "sniff: the summary, the touches decoded");
    }
    if (!fails)
        printf("TOUCH LIVE TEST OK\n");
    return fails ? 1 : 0;
}
