/* entry_carplay: the EntryEvo's touchscreen to CarPlay (--touch), and a read-only look at it (--touch-probe).
 * SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 DeathWalkeR
 *
 * The touchscreen is a unit of its own on the car's Ethernet: it sends its touches by UDP to the head unit's port 30567,
 * where the BMW HMI (HmiMain3D) listens on 0.0.0.0. There is no evdev device. What is known of these datagrams comes
 * from Jiraiya43's public notes (entrynav2-android-auto: platform/evo_touch.hpp, evo_touch_frame.hpp); no code of that
 * project is used here:
 *   a datagram: 16 bytes of header ([0..3] B0 04 80 02, [4..7] big-endian size - 8), then 8-byte records
 *   [00][type][flags][seq][4 data bytes]; type C5 opens a message (bit 2), C1 continues it, C3 closes it (bit 1); seq counts records
 *   across datagrams. A message is 12 records, in one datagram or spread over several. The data bytes of records 4 and on
 *   are the touch stream: [0] flags and counter, [1] contact count N, then N contacts of 6 bytes: x hi, x lo, y hi, y lo,
 *   size, then one byte with the state in bits 4-5 (1 down, 2 move, 3 up) and the finger id in bits 0-3. A message
 *   whose record 1 data byte 2, or record 2 data byte 0, is not 0 carries no touch data (the HMI ignores it too).
 *   x and y are in the panel's pixels.
 *
 * Reading: a packet socket (cooked IPv4) with a filter on UDP port 30567 copies each datagram and takes nothing from
 * the HMI. The first touchscreen datagram fixes the interface and the sender (a bridge or VLAN twin is ignored).
 * Taking: while CarPlay is on the screen, a UDP socket on port 30567 connected to the touchscreen's address: the kernel
 * hands a datagram to the most specific socket, so the hidden HMI stops getting the touches; closed at the end, and the
 * HMI has them back. When that socket cannot be had (the HMI's socket refuses sharing the port: the EntryEvo bench,
 * 2026-12-09), the copies are used and a firewall rule drops the touchscreen's datagrams before the HMI (taken away at
 * the end; Entry CarPlay Test takes away any left by a killed run). Without iptables, CarPlay gets the touches and so
 * does the HMI under it ("shared" in the log).
 *
 * To CarPlay: a touchscreen HID device (xcertplay's report layout, GPL-3.0: two contacts of [id][tip][x u16][y u16]),
 * the panel's pixels scaled to the screen offered to the iPhone (--touch-panel W H, else the screen's own size).
 */
#include <arpa/inet.h>
#include <errno.h>
#include <linux/filter.h>
#include <linux/if_ether.h>
#include <linux/if_packet.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#include "cp.h"

#ifndef SO_REUSEPORT
#define SO_REUSEPORT 15
#endif

#define TOUCH_PORT 30567
#define TOUCH_SENDER "160.48.199.115"   /* the touchscreen of an EntryNav2, as Jiraiya43's notes give it */
#define TOUCH_SENDER_PORT 30501

/* ---- the datagrams (pure: test_touch_host.c) ---- */

void touch_reset(struct touch_dec* d)
{
    memset(d, 0, sizeof(*d));
}

/* one complete message: its contacts, or -1 when it carries no touch data */
static int message(const struct touch_dec* d, struct touch_contact* out, int max)
{
    const unsigned char* s;
    unsigned avail, n, i;
    int k;
    if (d->recs < 5)
        return -1;
    if (d->data[1 * 4 + 2] || d->data[2 * 4 + 0])
        return -1;
    s = d->data + 4 * 4;
    avail = (unsigned)(d->recs - 4) * 4;
    if (avail < 2)
        return -1;
    n = s[1];
    if (2 + n * 6 > avail)
        n = (avail - 2) / 6;
    for (i = 0, k = 0; i < n && k < max; ++i) {
        const unsigned char* c = s + 2 + i * 6;
        if (!((c[5] >> 4) & 3))   /* no state: not a contact */
            continue;
        out[k].x = (c[0] << 8) | c[1];
        out[k].y = (c[2] << 8) | c[3];
        out[k].size = c[4];
        out[k].state = (c[5] >> 4) & 3;
        out[k].id = c[5] & 0x0f;
        ++k;
    }
    return k;
}

int touch_feed(struct touch_dec* d, const unsigned char* p, unsigned n, struct touch_contact* out, int max, int* got)
{
    unsigned at;
    int msgs = 0;
    *got = -1;
    if (n < 16 || p[0] != 0xb0 || p[1] != 0x04 || p[2] != 0x80 || p[3] != 0x02)
        return -1;
    for (at = 16; at + 8 <= n; at += 8) {
        const unsigned char* r = p + at;
        const unsigned type = r[1], seq = r[3];
        if (r[0] || (type & 0xc0) != 0xc0) {   /* not a record */
            d->open = 0;
            continue;
        }
        if (type & 0x04) {   /* a message opens (0xc5) */
            d->recs = 0;
            d->open = 1;
        } else if (!d->open || ((d->seq + 1) & 0xff) != seq) {   /* a record lost: wait for the next opening */
            d->open = 0;
            ++d->broken;
            continue;
        }
        d->seq = seq;
        if (d->recs < TOUCH_MAX_RECS) {
            memcpy(d->data + d->recs * 4, r + 4, 4);
            ++d->recs;
        }
        if (type & 0x02) {   /* closed (0xc3): the message is whole */
            int k;
            d->open = 0;
            ++msgs;
            k = message(d, out, max);
            if (k >= 0)
                *got = k;   /* the last message with touch data wins: the newest state */
            else
                ++d->empty;
        }
    }
    return msgs;
}

/* ---- the packet copy ---- */

static int packet_socket(void)
{
    /* cooked IPv4 packets (from the network header, whatever the link layer): UDP, not a fragment, destination port
     * 30567; the classic filter, as tcpdump compiles "udp dst port 30567" with the network header at offset 0 */
    static struct sock_filter code[] = {
        {BPF_LD | BPF_B | BPF_ABS, 0, 0, 9},          {BPF_JMP | BPF_JEQ | BPF_K, 0, 6, 17},
        {BPF_LD | BPF_H | BPF_ABS, 0, 0, 6},          {BPF_JMP | BPF_JSET | BPF_K, 4, 0, 0x3fff},
        {BPF_LDX | BPF_B | BPF_MSH, 0, 0, 0},         {BPF_LD | BPF_H | BPF_IND, 0, 0, 2},
        {BPF_JMP | BPF_JEQ | BPF_K, 0, 1, TOUCH_PORT}, {BPF_RET | BPF_K, 0, 0, 0xffff},
        {BPF_RET | BPF_K, 0, 0, 0},
    };
    struct sock_fprog prog;
    const int s = socket(AF_PACKET, SOCK_DGRAM, htons(ETH_P_IP));
    if (s < 0)
        return -1;
    prog.len = sizeof(code) / sizeof(code[0]);
    prog.filter = code;
    if (setsockopt(s, SOL_SOCKET, SO_ATTACH_FILTER, &prog, sizeof(prog))) {
        close(s);
        return -1;
    }
    return s;
}

/* one copied packet: the UDP payload, its sender and interface; 0 when it is not one for port 30567 (packets queued
 * before the filter was attached are checked again here) */
static unsigned packet_read(int s, unsigned char* buf, unsigned size, const unsigned char** payload, uint32_t* ip,
                            uint16_t* port, int* ifindex)
{
    struct sockaddr_ll from;
    socklen_t fl = sizeof(from);
    unsigned ihl, ulen;
    const ssize_t n = recvfrom(s, buf, size, 0, (struct sockaddr*)&from, &fl);
    if (n < 20 + 8 || from.sll_pkttype == PACKET_OUTGOING || (buf[0] >> 4) != 4 || buf[9] != 17)
        return 0;
    if (((buf[6] << 8) | buf[7]) & 0x3fff)   /* a fragment */
        return 0;
    ihl = (unsigned)(buf[0] & 0x0f) * 4;
    if (ihl < 20 || ihl + 8 > (unsigned)n || ((buf[ihl + 2] << 8) | buf[ihl + 3]) != TOUCH_PORT)
        return 0;
    ulen = (unsigned)((buf[ihl + 4] << 8) | buf[ihl + 5]);
    if (ulen < 8 || ihl + ulen > (unsigned)n)
        return 0;
    memcpy(ip, buf + 12, 4);
    *port = (uint16_t)((buf[ihl] << 8) | buf[ihl + 1]);
    *ifindex = from.sll_ifindex;
    *payload = buf + ihl + 8;
    return ulen - 8;
}

static const char* ifname(int index, char* b)
{
    if (!if_indextoname((unsigned)index, b))
        snprintf(b, IF_NAMESIZE, "%d", index);
    return b;
}

static void print_ip(uint32_t ip, char* b, unsigned n)
{
    const unsigned char* q = (const unsigned char*)&ip;
    snprintf(b, n, "%u.%u.%u.%u", q[0], q[1], q[2], q[3]);
}

/* --touch-probe SECONDS: read only, every touch logged with the range seen */
int touch_probe(int seconds)
{
    static unsigned char buf[2048];
    struct touch_dec d;
    struct touch_contact c[TOUCH_MAX_CONTACTS];
    int s, iface = 0, minx = 1 << 30, miny = 1 << 30, maxx = -1, maxy = -1;
    unsigned long long frames = 0, touches = 0, logged = 0;
    uint32_t sip = 0;
    uint16_t sport = 0;
    long long end = ms_now() + seconds * 1000LL;
    char nb[IF_NAMESIZE + 8], ib[20];
    touch_reset(&d);
    s = packet_socket();
    if (s < 0) {
        say("touch: no packet socket: %s", strerror(errno));
        return -1;
    }
    say("touch: listening to UDP port %d for %d s (read only: the head unit keeps its touches)", TOUCH_PORT, seconds);
    while (!g_stop && ms_now() < end) {
        struct pollfd pf;
        const unsigned char* pl;
        uint32_t ip;
        uint16_t port;
        int ifi, got = -1, i;
        unsigned n;
        pf.fd = s;
        pf.events = POLLIN;
        if (poll(&pf, 1, 200) <= 0)
            continue;
        n = packet_read(s, buf, sizeof(buf), &pl, &ip, &port, &ifi);
        if (!n)
            continue;
        if (iface && ifi != iface)   /* the same datagram seen on a bridge or VLAN twin */
            continue;
        if (touch_feed(&d, pl, n, c, TOUCH_MAX_CONTACTS, &got) < 0)
            continue;
        if (!iface) {
            iface = ifi;
            sip = ip;
            sport = port;
            print_ip(ip, ib, sizeof(ib));
            say("touch: the touchscreen is %s:%u, on %s", ib, port, ifname(ifi, nb));
        }
        ++frames;
        for (i = 0; i < got; ++i) {
            ++touches;
            if (c[i].x < minx)
                minx = c[i].x;
            if (c[i].x > maxx)
                maxx = c[i].x;
            if (c[i].y < miny)
                miny = c[i].y;
            if (c[i].y > maxy)
                maxy = c[i].y;
            if (logged < 200 && (c[i].state != 2 || logged % 10 == 0))
                say("touch: finger %d %s at %d,%d (size %d)", c[i].id,
                    c[i].state == 1 ? "down" : c[i].state == 3 ? "up" : "move", c[i].x, c[i].y, c[i].size);
            ++logged;
        }
    }
    close(s);
    print_ip(sip, ib, sizeof(ib));
    if (!touches)
        say("touch: no touch in %d s (%llu datagrams)", seconds, frames);
    else
        say("touch: panel range x %d..%d, y %d..%d (%llu contacts in %llu datagrams, %u messages without touch "
            "data, %u broken), from %s:%u", minx, maxx, miny, maxy, touches, frames, d.empty, d.broken, ib, sport);
    return 0;
}

/* ---- --touch: to CarPlay while the session runs ---- */

static pthread_t g_thread;
static volatile int g_run;
static int g_on;
static struct {
    int id, down, x, y;
} g_slot[2];

static void report(void)
{
    unsigned char r[12];
    int i;
    memset(r, 0, sizeof(r));
    for (i = 0; i < 2; ++i) {
        unsigned char* p = r + i * 6;
        p[0] = (unsigned char)i;
        p[1] = (unsigned char)(g_slot[i].down ? 1 : 0);
        p[2] = (unsigned char)g_slot[i].x;
        p[3] = (unsigned char)(g_slot[i].x >> 8);
        p[4] = (unsigned char)g_slot[i].y;
        p[5] = (unsigned char)(g_slot[i].y >> 8);
    }
    airplay_hid(HID_TOUCH, r, sizeof(r));
}

static int scale(int v, int panel, int screen)
{
    long long s = panel > 0 ? (long long)v * screen / panel : v;
    if (s < 0)
        s = 0;
    if (s > screen - 1)
        s = screen - 1;
    return (int)s;
}

/* the contacts of one message into the two slots, then one report */
static void apply(const struct touch_contact* c, int n)
{
    int i, k;
    for (k = 0; k < 2; ++k) {   /* a finger the message no longer lists is up */
        int listed = 0;
        for (i = 0; i < n; ++i)
            listed |= c[i].id == g_slot[k].id;
        if (!listed)
            g_slot[k].down = 0;
    }
    for (i = 0; i < n; ++i) {
        int slot = -1;
        for (k = 0; k < 2; ++k)
            if (g_slot[k].down && g_slot[k].id == c[i].id)
                slot = k;
        if (slot < 0 && c[i].state != 3)
            for (k = 0; k < 2 && slot < 0; ++k)
                if (!g_slot[k].down)
                    slot = k;
        if (slot < 0)
            continue;   /* a third finger, or the up of one never seen */
        g_slot[slot].id = c[i].id;
        g_slot[slot].down = c[i].state != 3;
        g_slot[slot].x = scale(c[i].x, g_opt.touch_panel_w, g_opt.width);
        g_slot[slot].y = scale(c[i].y, g_opt.touch_panel_h, g_opt.height);
    }
    report();
}

static void release_all(void)
{
    if (g_slot[0].down || g_slot[1].down) {
        g_slot[0].down = g_slot[1].down = 0;
        report();
    }
}

/* the firewall rule that keeps the touchscreen's datagrams from the HMI while the packet copies still come to us (a
 * packet socket gets each frame before the IP layer, where the rule drops it): first in INPUT, before the rule that
 * accepts established flows. "-I" to add, "-D" to take away; 0 when iptables said so. */
static char g_fw_if[IF_NAMESIZE + 8], g_fw_ip[20], g_fw_port[8];
static int g_fw_on;

static int iptables(const char* op)
{
    static const char* const where[] = {"iptables", "/usr/sbin/iptables", "/sbin/iptables"};
    char* argv[20];
    int st = -1, k = 0;
    unsigned i;
    pid_t pid;
    argv[k++] = (char*)"iptables";
    argv[k++] = (char*)op;
    argv[k++] = (char*)"INPUT";
    if (op[1] == 'I')
        argv[k++] = (char*)"1";
    argv[k++] = (char*)"-i";
    argv[k++] = g_fw_if;
    argv[k++] = (char*)"-s";
    argv[k++] = g_fw_ip;
    argv[k++] = (char*)"-p";
    argv[k++] = (char*)"udp";
    argv[k++] = (char*)"--sport";
    argv[k++] = g_fw_port;
    argv[k++] = (char*)"--dport";
    argv[k++] = (char*)"30567";
    argv[k++] = (char*)"-j";
    argv[k++] = (char*)"DROP";
    argv[k] = 0;
    pid = fork();
    if (pid == 0) {
        for (i = 0; i < sizeof(where) / sizeof(where[0]); ++i)
            execvp(where[i], argv);
        _exit(127);
    }
    if (pid < 0)
        return -1;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR)
        ;
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static int firewall_on(const char* ifn, const char* ip, unsigned port)
{
    int rc;
    snprintf(g_fw_if, sizeof(g_fw_if), "%s", ifn);
    snprintf(g_fw_ip, sizeof(g_fw_ip), "%s", ip);
    snprintf(g_fw_port, sizeof(g_fw_port), "%u", port);
    rc = iptables("-I");
    g_fw_on = rc == 0;
    say("touch: firewall rule (INPUT 1: -i %s -s %s -p udp --sport %s --dport 30567 -j DROP): %s (%d)", g_fw_if,
        g_fw_ip, g_fw_port, g_fw_on ? "on" : "refused", rc);
    return g_fw_on ? 0 : -1;
}

static void firewall_off(void)
{
    int rc;
    if (!g_fw_on)
        return;
    rc = iptables("-D");
    say("touch: firewall rule taken away: %s (%d)", rc ? "FAILED" : "done", rc);
    g_fw_on = 0;
}

/* the touchscreen's datagrams for us alone: 0 = taken */
static int take(uint32_t ip, uint16_t port, int* fd)
{
    struct sockaddr_in a;
    int one = 1;
    const int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0)
        return -1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    setsockopt(s, SOL_SOCKET, SO_REUSEPORT, &one, sizeof(one));
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(TOUCH_PORT);
    if (bind(s, (struct sockaddr*)&a, sizeof(a))) {
        say("touch: port %d not shared by the head unit's HMI (%s)", TOUCH_PORT, strerror(errno));
        close(s);
        return -1;
    }
    a.sin_port = htons(port);
    memcpy(&a.sin_addr, &ip, 4);
    if (connect(s, (struct sockaddr*)&a, sizeof(a))) {
        say("touch: not connected to the touchscreen (%s): the touches stay shared with its HMI", strerror(errno));
        close(s);
        return -1;
    }
    *fd = s;
    return 0;
}

static void* touch_thread(void* arg)
{
    static unsigned char buf[2048];
    struct touch_dec d;
    struct touch_contact c[TOUCH_MAX_CONTACTS];
    int ps, us = -1, iface = 0;
    unsigned long long msgs = 0;
    char ib[20], nb[IF_NAMESIZE + 8];
    (void)arg;
    touch_reset(&d);
    ps = packet_socket();
    if (ps < 0) {   /* the sender cannot be seen: the touchscreen's address from Jiraiya43's notes */
        uint32_t ip;
        int fd;
        say("touch: no packet socket (%s): trying the touchscreen at %s:%d", strerror(errno), TOUCH_SENDER, TOUCH_SENDER_PORT);
        if (inet_pton(AF_INET, TOUCH_SENDER, &ip) != 1 || take(ip, TOUCH_SENDER_PORT, &fd))
            return 0;
        us = fd;
        say("touch: the touches from %s go to CarPlay only (nothing comes if that is not the touchscreen's address)",
            TOUCH_SENDER);
    }
    while (g_run && !g_stop) {
        struct pollfd pf;
        const unsigned char* pl = buf;
        int got = 0;
        unsigned n = 0;
        pf.fd = us >= 0 ? us : ps;
        pf.events = POLLIN;
        if (poll(&pf, 1, 200) <= 0)
            continue;
        if (us >= 0) {
            const ssize_t r = recv(us, buf, sizeof(buf), 0);
            if (r <= 0)
                continue;
            n = (unsigned)r;
        } else {
            uint32_t ip;
            uint16_t port;
            int ifi;
            n = packet_read(ps, buf, sizeof(buf), &pl, &ip, &port, &ifi);
            if (!n || (iface && ifi != iface))
                continue;
            if (!iface) {
                int fd;
                if (n < 4 || pl[0] != 0xb0 || pl[1] != 0x04 || pl[2] != 0x80 || pl[3] != 0x02)
                    continue;
                iface = ifi;
                print_ip(ip, ib, sizeof(ib));
                say("touch: the touchscreen is %s:%u, on %s", ib, port, ifname(ifi, nb));
                if (!take(ip, port, &fd)) {
                    us = fd;
                    close(ps);
                    ps = -1;
                    say("touch: the touches go to CarPlay only (the head unit's HMI gets them back at the end)");
                } else if (!firewall_on(nb, ib, port)) {   /* the HMI's socket refuses sharing: the copies, the HMI cut off */
                    say("touch: the touches go to CarPlay only (firewall; the head unit's HMI gets them back at the end)");
                } else {
                    say("touch: the touches stay shared with its HMI");
                }
            }
        }
        if (touch_feed(&d, pl, n, c, TOUCH_MAX_CONTACTS, &got) > 0 && got >= 0) {
            ++msgs;
            if (got > 0 || g_slot[0].down || g_slot[1].down)   /* nothing to say while no finger is down */
                apply(c, got);
            if (msgs <= 5 && got > 0)
                say("touch: finger %d at %d,%d -> %d,%d on the CarPlay screen", c[0].id, c[0].x, c[0].y,
                    scale(c[0].x, g_opt.touch_panel_w, g_opt.width), scale(c[0].y, g_opt.touch_panel_h, g_opt.height));
        }
    }
    release_all();
    firewall_off();
    if (us >= 0)
        close(us);
    if (ps >= 0)
        close(ps);
    say("touch: off (%llu touch messages; the head unit's HMI has its touches again)", msgs);
    return 0;
}

void touch_start(void)
{
    if (g_on)
        return;
    memset(g_slot, 0, sizeof(g_slot));
    g_run = 1;
    g_on = !pthread_create(&g_thread, 0, touch_thread, 0);
    if (g_on)
        say("touch: on (panel %dx%d to the screen's %dx%d)", g_opt.touch_panel_w, g_opt.touch_panel_h, g_opt.width,
            g_opt.height);
}

void touch_stop(void)
{
    if (!g_on)
        return;
    g_run = 0;
    pthread_join(g_thread, 0);
    g_on = 0;
}
