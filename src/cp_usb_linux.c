/* entry_carplay: the iPhone on the head unit's USB port, through Linux usbfs (BMW EntryNav2 / EntryEvo).
 * SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Valentin Radu (the QNX version in nbt_carplay: the steps and their order)
 * Copyright (C) 2026 DeathWalkeR (this Linux version)
 *
 * The same steps as the QNX cp_usb.c of nbt_carplay:
 * 1. wait for an Apple device (sysfs, vendor 05ac); read its descriptors from /dev/bus/usb/BBB/DDD
 * 2. if no configuration has both the USB multiplexor (ff/fe/02) and CDC NCM (02/0d): vendor request 0x52 (IN,
 *    value 0, index 4, 1 byte) to the device; the iPhone connects again with more configurations
 * 3. select that configuration (kernel drivers on the old one are detached first; an interface held by another
 *    program through usbfs is NOT taken away: we stop and say which one)
 * 4. claim the multiplexor's interface and open its bulk pipes; claim the NCM control and data interfaces, NTB
 *    parameters as Linux cdc_ncm, data interface alternate setting 1, its bulk pipes; the MAC address from the NCM
 *    function's iMACAddress string
 * Transfers are URBs; one reaper thread collects them (poll on the usbfs file) and wakes the waiting caller, as the
 * QNX completion callback did. An unplug is seen by the reaper (ENODEV / POLLHUP).
 *
 * Kernel 3.x usbfs: one URB is kept at 16384 bytes at most; longer writes go in pieces (the last with a zero length
 * packet if needed), reads ask for 16384 at most (the NTB input size is set to 16384 at most, so one NTB fits).
 *
 * The head unit's own udev rule (99-ipod.rules) puts an Apple device back into configuration 2 when it is in another
 * one (seen by oguzkarcan on an EntryEvo). That is checked after the change and reported; entry_carplay --udev-hold
 * adds a RAM-only rule that stops it (see entry_carplay.c).
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>
#include "cp.h"
#include "cp_usb.h"

#define APPLE 0x05ac
#define URB_MAX 16384
#define SYSFS_USB "/sys/bus/usb/devices"

static volatile int g_gone;
static volatile int g_armed;     /* the iPhone is set up: from now on its removal is an unplug */
static volatile int g_closing;
static volatile int g_reaper_run;
static pthread_t g_reaper;
static int g_reaper_on;
static struct usb* g_u;

int usb_gone(void)
{
    return g_gone;
}

/* ---- sysfs ---- */

static int read_attr(const char* dir, const char* name, char* out, unsigned size)
{
    char p[400];
    FILE* f;
    snprintf(p, sizeof(p), "%s/%s", dir, name);
    f = fopen(p, "r");
    if (!f)
        return -1;
    if (!fgets(out, (int)size, f)) {
        fclose(f);
        return -1;
    }
    fclose(f);
    out[strcspn(out, "\r\n")] = 0;
    return 0;
}

static unsigned attr_num(const char* dir, const char* name, int base)
{
    char b[64];
    if (read_attr(dir, name, b, sizeof(b)))
        return ~0u;
    return (unsigned)strtoul(b, 0, base);
}

/* the first Apple device: its sysfs folder, bus and device number (0 = found) */
static int find_apple(char* dir, unsigned size, unsigned* bus, unsigned* dev)
{
    DIR* d = opendir(SYSFS_USB);
    struct dirent* e;
    int r = -1;
    if (!d)
        return -1;
    while ((e = readdir(d)) != 0) {
        char p[300];
        if (e->d_name[0] == '.' || strchr(e->d_name, ':'))   /* interfaces have a colon */
            continue;
        snprintf(p, sizeof(p), "%s/%s", SYSFS_USB, e->d_name);
        if (attr_num(p, "idVendor", 16) != APPLE)
            continue;
        snprintf(dir, size, "%s", p);
        *bus = attr_num(p, "busnum", 10);
        *dev = attr_num(p, "devnum", 10);
        r = 0;
        break;
    }
    closedir(d);
    return r;
}

/* wait for an Apple device whose device number is not `old` (0: any); seconds; 0 = there */
static int wait_apple(struct usb* u, unsigned old, unsigned seconds)
{
    unsigned t;
    for (t = 0; t < seconds * 10 && !g_stop; ++t) {
        unsigned bus, dev;
        if (!find_apple(u->sysfs, sizeof(u->sysfs), &bus, &dev) && dev != old) {
            u->busnum = bus;
            u->devnum = dev;
            return 0;
        }
        usleep(100000);
    }
    return -1;
}

/* ---- descriptors (the whole set as usbfs gives it: device descriptor, then every configuration) ---- */

static unsigned char g_desc[16384];
static unsigned g_descn;

static int read_descriptors(struct usb* u)
{
    char p[64];
    int fd, n;
    snprintf(p, sizeof(p), "/dev/bus/usb/%03u/%03u", u->busnum, u->devnum);
    fd = open(p, O_RDONLY);
    if (fd < 0) {
        say("usb: %s: %s", p, strerror(errno));
        return -1;
    }
    n = (int)read(fd, g_desc, sizeof(g_desc));
    close(fd);
    if (n < 18) {
        say("usb: %s: descriptors not readable (%d)", p, n);
        return -1;
    }
    g_descn = (unsigned)n;
    return 0;
}

/* the configuration descriptor with this value: start and length, 0 = found */
static int config_at(unsigned value, unsigned* start, unsigned* len)
{
    unsigned at = g_desc[0];   /* after the device descriptor */
    while (at + 9 <= g_descn) {
        const unsigned total = g_desc[at + 2] | (g_desc[at + 3] << 8);
        if (g_desc[at + 1] != 2 || total < 9 || at + total > g_descn)
            return -1;
        if (g_desc[at + 5] == value) {
            *start = at;
            *len = total;
            return 0;
        }
        at += total;
    }
    return -1;
}

/* the interface descriptor (ifc, alt) inside a configuration: its offset, 0 = not there */
static unsigned interface_at(unsigned cfg, unsigned ifc, unsigned alt)
{
    unsigned start, len, at;
    if (config_at(cfg, &start, &len))
        return 0;
    for (at = start + g_desc[start]; at + 2 <= start + len && g_desc[at]; at += g_desc[at])
        if (g_desc[at + 1] == 4 && g_desc[at] >= 9 && g_desc[at + 2] == ifc && g_desc[at + 3] == alt)
            return at;
    return 0;
}

/* the end of an interface's block (the next interface descriptor or the end of the configuration) */
static unsigned interface_end(unsigned cfg, unsigned at)
{
    unsigned start, len;
    if (config_at(cfg, &start, &len))
        return at;
    for (at += g_desc[at]; at + 2 <= start + len && g_desc[at]; at += g_desc[at])
        if (g_desc[at + 1] == 4)
            return at;
    return start + len;
}

static void log_configurations(const struct usb* u)
{
    const unsigned n = g_desc[17];
    unsigned c;
    say("usb: %04x:%04x on bus %u device %u (%s), %u configuration(s), active %u", g_desc[8] | (g_desc[9] << 8),
        g_desc[10] | (g_desc[11] << 8), u->busnum, u->devnum, u->sysfs, n, attr_num(u->sysfs, "bConfigurationValue", 10));
    for (c = 1; c <= 16; ++c) {
        unsigned start, len, at;
        char line[400];
        int k = 0;
        if (config_at(c, &start, &len))
            continue;
        k += snprintf(line + k, sizeof(line) - k, "usb: configuration %u:", c);
        for (at = start + g_desc[start]; at + 2 <= start + len && g_desc[at] && k < (int)sizeof(line) - 24;
             at += g_desc[at])
            if (g_desc[at + 1] == 4 && g_desc[at + 3] == 0)
                k += snprintf(line + k, sizeof(line) - k, " %u=%02x/%02x/%02x", g_desc[at + 2], g_desc[at + 5],
                              g_desc[at + 6], g_desc[at + 7]);
        say("%s", line);
    }
}

/* the highest configuration with the multiplexor and NCM (as the QNX version) */
static int find_carplay(struct usb* u)
{
    unsigned cfg, ifc, found = 0;
    for (cfg = 1; cfg <= 16; ++cfg) {
        unsigned mux = 99, ctrl = 99, data = 99, start, len;
        if (config_at(cfg, &start, &len))
            continue;
        for (ifc = 0; ifc < 16; ++ifc) {
            const unsigned at = interface_at(cfg, ifc, 0);
            if (!at)
                continue;
            if (g_desc[at + 5] == 0xff && g_desc[at + 6] == 0xfe && g_desc[at + 7] == 0x02)
                mux = ifc;
            if (g_desc[at + 5] == 0x02 && g_desc[at + 6] == 0x0d && ctrl == 99)
                ctrl = ifc;
            if (g_desc[at + 5] == 0x0a && ctrl != 99 && data == 99 && ifc == ctrl + 1)
                data = ifc;
        }
        if (mux != 99 && ctrl != 99 && data != 99) {
            u->cfg = cfg;
            u->mux_ifc = mux;
            u->ncm_ctrl = ctrl;
            u->ncm_data = data;
            found = 1;
        }
    }
    return found ? 0 : -1;
}

/* the endpoints of (cfg, ifc, alt): bulk in / out, interrupt in (0 if none) */
static void endpoints(unsigned cfg, unsigned ifc, unsigned alt, unsigned char* bin, unsigned char* bout,
                      unsigned char* intr)
{
    const unsigned at = interface_at(cfg, ifc, alt);
    unsigned e, end;
    *bin = *bout = *intr = 0;
    if (!at)
        return;
    end = interface_end(cfg, at);
    for (e = at + g_desc[at]; e + 4 <= end && g_desc[e]; e += g_desc[e]) {
        if (g_desc[e + 1] != 5 || g_desc[e] < 7)
            continue;
        if ((g_desc[e + 3] & 3) == 2) {
            if (g_desc[e + 2] & 0x80)
                *bin = g_desc[e + 2];
            else
                *bout = g_desc[e + 2];
        } else if ((g_desc[e + 3] & 3) == 3 && (g_desc[e + 2] & 0x80))
            *intr = g_desc[e + 2];
    }
}

/* ---- control transfers ---- */

static int control(int fd, unsigned type, unsigned request, unsigned value, unsigned index, void* data, unsigned n,
                   unsigned ms)
{
    struct usbdevfs_ctrltransfer c;
    memset(&c, 0, sizeof(c));
    c.bRequestType = (unsigned char)type;
    c.bRequest = (unsigned char)request;
    c.wValue = (unsigned short)value;
    c.wIndex = (unsigned short)index;
    c.wLength = (unsigned short)n;
    c.timeout = ms;
    c.data = data;
    return ioctl(fd, USBDEVFS_CONTROL, &c);
}

/* a string descriptor as ASCII (English), 0 = done */
static int string_of(int fd, unsigned index, char* out, unsigned size)
{
    unsigned char b[256];
    int n, i, k = 0;
    n = control(fd, 0x80, 6, 0x0300 | index, 0x0409, b, sizeof(b), 1000);
    if (n < 2 || b[1] != 3)
        return -1;
    for (i = 2; i + 1 < n && b[0] > i && k + 1 < (int)size; i += 2)
        out[k++] = b[i + 1] ? '?' : (char)b[i];
    out[k] = 0;
    return 0;
}

/* the NCM function's MAC address: the CDC Ethernet functional descriptor (24 / 0F) of its control interface */
static void read_mac(struct usb* u)
{
    const unsigned at = interface_at(u->cfg, u->ncm_ctrl, 0);
    unsigned d, end;
    if (!at)
        return;
    end = interface_end(u->cfg, at);
    for (d = at + g_desc[at]; d + 4 <= end && g_desc[d]; d += g_desc[d]) {
        char s[64];
        unsigned i, v;
        if (g_desc[d + 1] != 0x24 || g_desc[d + 2] != 0x0f || !g_desc[d + 3])
            continue;
        if (string_of(u->fd, g_desc[d + 3], s, sizeof(s)) || strlen(s) < 12)
            break;
        for (i = 0; i < 6; ++i) {
            if (sscanf(s + 2 * i, "%2x", &v) != 1)
                return;
            u->mac[i] = (unsigned char)v;
        }
        u->have_mac = 1;
        say("usb: NCM MAC address %s", s);
        return;
    }
    say("usb: no NCM MAC address in the descriptors");
}

/* ---- interfaces ---- */

/* the driver bound to an interface of the active configuration ("" = none) */
static void driver_of(int fd, unsigned ifc, char* out, unsigned size)
{
    struct usbdevfs_getdriver g;
    memset(&g, 0, sizeof(g));
    g.interface = ifc;
    out[0] = 0;
    if (ioctl(fd, USBDEVFS_GETDRIVER, &g) == 0)
        snprintf(out, size, "%s", g.driver);
}

/* a kernel driver on the interface is detached; usbfs (another program) is left alone: -1 */
static int free_interface(struct usb* u, unsigned ifc)
{
    char drv[260];
    struct usbdevfs_ioctl cmd;
    if (u->claimed & (1u << ifc))
        return 0;
    driver_of(u->fd, ifc, drv, sizeof(drv));
    if (!drv[0])
        return 0;
    if (!strcmp(drv, "usbfs")) {
        say("usb: interface %u is held by another program through usbfs", ifc);
        return -1;
    }
    memset(&cmd, 0, sizeof(cmd));
    cmd.ifno = (int)ifc;
    cmd.ioctl_code = USBDEVFS_DISCONNECT;
    if (ioctl(u->fd, USBDEVFS_IOCTL, &cmd) < 0) {
        say("usb: interface %u: kernel driver %s not detached: %s", ifc, drv, strerror(errno));
        return -1;
    }
    say("usb: interface %u: kernel driver %s detached", ifc, drv);
    return 0;
}

static int claim(struct usb* u, unsigned ifc)
{
    unsigned i = ifc;
    if (u->claimed & (1u << ifc))
        return 0;
    if (free_interface(u, ifc))
        return -1;
    if (ioctl(u->fd, USBDEVFS_CLAIMINTERFACE, &i) < 0) {
        say("usb: claim of interface %u: %s", ifc, strerror(errno));
        return -1;
    }
    u->claimed |= 1u << ifc;
    return 0;
}

static void release_all(struct usb* u)
{
    unsigned i;
    for (i = 0; i < 32; ++i)
        if (u->claimed & (1u << i)) {
            unsigned k = i;
            ioctl(u->fd, USBDEVFS_RELEASEINTERFACE, &k);
        }
    u->claimed = 0;
}

/* every interface of the active configuration made free (kernel drivers detached), 0 = done */
static int free_active(struct usb* u)
{
    const unsigned active = attr_num(u->sysfs, "bConfigurationValue", 10);
    unsigned ifc;
    if (active == ~0u || active == 0)
        return 0;
    for (ifc = 0; ifc < 16; ++ifc)
        if (interface_at(active, ifc, 0) && free_interface(u, ifc))
            return -1;
    return 0;
}

/* the configuration written into sysfs, as the head unit's own udev rule 99-ipod.rules does ("echo 2 > ...") */
static int write_config(const struct usb* u, unsigned cfg)
{
    char p[400], v[16];
    int fd, n, ok;
    snprintf(p, sizeof(p), "%s/bConfigurationValue", u->sysfs);
    n = snprintf(v, sizeof(v), "%u\n", cfg);
    fd = open(p, O_WRONLY);
    if (fd < 0)
        return -1;
    ok = write(fd, v, (size_t)n) == n;
    close(fd);
    return ok ? 0 : -1;
}

static int select_config(struct usb* u)
{
    unsigned cfg = u->cfg, now;
    if (attr_num(u->sysfs, "bConfigurationValue", 10) == cfg)
        return 0;
    if (free_active(u)) {
        /* an interface held by another program through usbfs: the head unit's DDPServer, left running (bench
         * 2026-12-08: with it stopped, the unit restarted or lost its network about 35-60 s later). The kernel takes
         * the interfaces back from it as at an unplug, the way the head unit's udev rule changes the configuration. */
        if (write_config(u, cfg)) {
            say("usb: select configuration %u through sysfs: %s", cfg, strerror(errno));
            return -1;
        }
        say("usb: configuration %u written into sysfs (an interface was held by another program)", cfg);
    } else if (ioctl(u->fd, USBDEVFS_SETCONFIGURATION, &cfg) < 0) {
        say("usb: select configuration %u: %s", cfg, strerror(errno));
        return -1;
    }
    usleep(300000);
    now = attr_num(u->sysfs, "bConfigurationValue", 10);
    say("usb: select configuration %u: OK, active now %u", cfg, now);
    sleep(1);   /* the head unit's udev rule acts within ~40 ms: after 1 s it has */
    now = attr_num(u->sysfs, "bConfigurationValue", 10);
    if (now != cfg) {
        say("usb: the configuration went back to %u (the head unit's udev rule 99-ipod.rules?); try --udev-hold", now);
        return -1;
    }
    return 0;
}

/* ---- URBs ---- */

static void finish(struct usb_pipe* p, int status, unsigned actual)
{
    pthread_mutex_lock(&p->m);
    p->status = (unsigned)(status < 0 ? -status : status);
    p->actual = actual;
    p->done = 1;
    pthread_cond_broadcast(&p->c);
    pthread_mutex_unlock(&p->m);
}

static void fail_pending(struct usb* u, int err)
{
    struct usb_pipe* all[5];
    unsigned i;
    all[0] = &u->mux_in;
    all[1] = &u->mux_out;
    all[2] = &u->ncm_in;
    all[3] = &u->ncm_out;
    all[4] = &u->ncm_int;
    for (i = 0; i < 5; ++i)
        if (all[i]->ready && all[i]->pending && !all[i]->done)
            finish(all[i], err, 0);
}

static void* reaper(void* arg)
{
    struct usb* u = (struct usb*)arg;
    while (g_reaper_run) {
        struct pollfd pf;
        int n;
        pf.fd = u->fd;
        pf.events = POLLOUT;
        pf.revents = 0;
        n = poll(&pf, 1, 200);
        if (n < 0 && errno == EINTR)
            continue;
        if (n > 0 && (pf.revents & POLLOUT)) {
            for (;;) {
                struct usbdevfs_urb* urb = 0;
                if (ioctl(u->fd, USBDEVFS_REAPURBNDELAY, &urb) < 0) {
                    if (errno == ENODEV)
                        pf.revents |= POLLHUP;
                    break;
                }
                if (urb && urb->usercontext)
                    finish((struct usb_pipe*)urb->usercontext, urb->status, (unsigned)urb->actual_length);
            }
        }
        if (n > 0 && (pf.revents & (POLLERR | POLLHUP))) {
            if (g_armed && !g_gone) {
                g_gone = 1;
                say("usb: the iPhone was unplugged");
            }
            fail_pending(u, ENODEV);
            break;
        }
    }
    return 0;
}

static int open_pipe(struct usb_pipe* p, unsigned char ep, int in, int interrupt, unsigned size)
{
    memset(p, 0, sizeof(*p));
    p->ep = ep;
    p->in = in;
    p->interrupt = interrupt;
    p->size = size;
    p->buf = (unsigned char*)malloc(size < URB_MAX ? size : URB_MAX);
    p->urb = (struct usbdevfs_urb*)calloc(1, sizeof(struct usbdevfs_urb));
    if (!p->buf || !p->urb)
        return -1;
    pthread_mutex_init(&p->m, 0);
    pthread_cond_init(&p->c, 0);
    p->ready = 1;
    return 0;
}

static int submit(struct usb_pipe* p, unsigned n, int zero)
{
    memset(p->urb, 0, sizeof(*p->urb));
    p->urb->type = p->interrupt ? USBDEVFS_URB_TYPE_INTERRUPT : USBDEVFS_URB_TYPE_BULK;
    p->urb->endpoint = p->ep;
    p->urb->buffer = p->buf;
    p->urb->buffer_length = (int)n;
    p->urb->usercontext = p;
#ifdef USBDEVFS_URB_ZERO_PACKET
    if (zero && !p->in)
        p->urb->flags |= USBDEVFS_URB_ZERO_PACKET;
#else
    (void)zero;
#endif
    p->done = 0;
    if (ioctl(g_u->fd, USBDEVFS_SUBMITURB, p->urb) < 0) {
        const int e = errno ? errno : EIO;
        if (++p->refused <= 5)
            say("usb: endpoint %02x: transfer of %u bytes refused by the kernel: %s (configuration %u)", p->ep, n,
                strerror(e), attr_num(g_u->sysfs, "bConfigurationValue", 10));
        return e;
    }
    return 0;
}

static int wait_done(struct usb_pipe* p, unsigned ms)
{
    struct timespec t;
    int r = 0, d;
    clock_gettime(CLOCK_REALTIME, &t);
    t.tv_sec += ms / 1000;
    t.tv_nsec += (long)(ms % 1000) * 1000000L;
    if (t.tv_nsec >= 1000000000L) {
        t.tv_sec++;
        t.tv_nsec -= 1000000000L;
    }
    pthread_mutex_lock(&p->m);
    while (!p->done && (r == 0 || r == EINTR))
        r = pthread_cond_timedwait(&p->c, &p->m, &t);
    d = p->done;
    pthread_mutex_unlock(&p->m);
    return d;
}

/* one URB that was not finished in time: discarded and waited for; 0 = it ended */
static int discard(struct usb_pipe* p)
{
    ioctl(g_u->fd, USBDEVFS_DISCARDURB, p->urb);
    return wait_done(p, 2000) ? 0 : -1;
}

/* A send that does not end in time is left with the kernel, not discarded: on the EntryEvo (bench 2026-12-08, twice)
 * the discard of the first NCM send that timed out was followed at once by every later transfer of the iPhone refused
 * (EINVAL on the multiplexor, ENOENT on NCM), and the run ended there. On the NBT Evo the first NCM send failed too
 * and did no harm (car 2026-11-26, "1 send error at the start"). The next send on the pipe first waits for it. */
static int write_pipe(struct usb_pipe* p, const unsigned char* data, unsigned n, unsigned ms, unsigned* actual)
{
    unsigned at = 0;
    if (p->pending) {
        if (!wait_done(p, ms))
            return EBUSY;   /* still with the kernel: this one is not sent */
        p->pending = 0;
        say("usb: endpoint %02x: the transfer that had timed out ended %lld ms later (status %u, %u bytes)", p->ep,
            ms_now() - p->late_since, p->status, p->actual);
    }
    do {
        const unsigned part = n - at > URB_MAX ? URB_MAX : n - at;
        int rc;
        memcpy(p->buf, data + at, part);
        rc = submit(p, part, at + part == n);
        if (rc)
            return rc;
        p->pending = 1;
        if (!wait_done(p, ms)) {
            p->late_since = ms_now();
            *actual = at;
            return ETIMEDOUT;
        }
        p->pending = 0;
        if (p->status) {
            *actual = at + p->actual;
            return (int)p->status;
        }
        at += p->actual;
        if (p->actual < part)
            break;
    } while (at < n);
    *actual = at;
    return 0;
}

int usb_xfer(struct usb_pipe* p, void* data, unsigned n, unsigned ms, unsigned* actual)
{
    int rc;
    *actual = 0;
    if (!p->ready || n > p->size || g_closing || (g_gone && !p->pending)) {
        if (p->ready && !g_closing && !g_gone && ++p->refused <= 5)
            say("usb: endpoint %02x: %u bytes asked, at most %u", p->ep, n, p->size);
        return EINVAL;
    }
    if (!p->in)
        return write_pipe(p, (const unsigned char*)data, n, ms, actual);
    if (!p->pending) {
        rc = submit(p, n < URB_MAX ? n : URB_MAX, 0);
        if (rc)
            return rc;
        p->pending = 1;
    }
    if (!wait_done(p, ms))
        return ETIMEDOUT;   /* still with the kernel: the next call waits for the same transfer */
    p->pending = 0;
    *actual = p->actual;
    if (p->actual)
        memcpy(data, p->buf, p->actual);
    rc = 0;
    if (p->status && !p->actual) {
        rc = ETIMEDOUT;   /* a read that ends with a status and nothing in it: as "nothing came" */
        usleep(50000);
    }
    return rc;
}

/* ---- NCM set-up ---- */

static int ncm_request(struct usb* u, int in, unsigned request, unsigned value, unsigned char* data, unsigned n)
{
    const int r = control(u->fd, in ? 0xa1 : 0x21, request, value, u->ncm_ctrl, data, n, 1000);
    if (r < 0)
        say("usb: NCM request %02x: %s", request, strerror(errno));
    return r;
}

/* as the QNX version (and Linux cdc_ncm): parameters, 16 bit format, input size (at most 16384 here) */
static void ncm_parameters(struct usb* u)
{
    unsigned char p[28], v[4];
    unsigned in_max = 0;
    const int n = ncm_request(u, 1, 0x80, 0, p, sizeof(p));
    u->ntb_in = 16384;
    if (n >= 28) {
        in_max = get32le(p + 4);
        say("usb: NCM formats %04x, in: max %u, divisor %u, remainder %u, alignment %u; out: max %u, divisor %u, "
            "remainder %u, alignment %u, %u datagrams",
            get16le(p + 2), in_max, get16le(p + 8), get16le(p + 10), get16le(p + 12), get32le(p + 16),
            get16le(p + 20), get16le(p + 22), get16le(p + 24), get16le(p + 26));
    } else
        say("usb: no NCM parameters (%d bytes)", n);
    if (n >= 28 && (get16le(p + 2) & 2))
        say("usb: NCM 16 bit format: %s", ncm_request(u, 0, 0x84, 0, v, 0) >= 0 ? "set" : "not set");
    if (in_max && in_max < u->ntb_in)
        u->ntb_in = in_max;
    put32le(v, u->ntb_in);
    say("usb: NCM input size %u: %s", u->ntb_in, ncm_request(u, 0, 0x86, 0, v, 4) >= 0 ? "set" : "not set");
}

/* ---- open / scan / close ---- */

static int open_device(struct usb* u)
{
    char p[64];
    snprintf(p, sizeof(p), "/dev/bus/usb/%03u/%03u", u->busnum, u->devnum);
    u->fd = open(p, O_RDWR);
    if (u->fd < 0) {
        say("usb: %s: %s", p, strerror(errno));
        return -1;
    }
    return 0;
}

/* only what is there: no request, no claim, no change (the drivers come from sysfs) */
int usb_scan(unsigned wait_s)
{
    struct usb u;
    unsigned c, ifc;
    memset(&u, 0, sizeof(u));
    say("usb: waiting up to %u s for an Apple device (nothing will be changed)", wait_s);
    if (wait_apple(&u, 0, wait_s) || read_descriptors(&u)) {
        say("usb: no Apple device");
        return -1;
    }
    log_configurations(&u);
    c = attr_num(u.sysfs, "bConfigurationValue", 10);
    for (ifc = 0; ifc < 16; ++ifc) {
        char link[700], target[300];
        const char* port = strrchr(u.sysfs, '/') + 1;
        ssize_t n;
        snprintf(link, sizeof(link), "%s/%s:%u.%u/driver", u.sysfs, port, c, ifc);
        n = readlink(link, target, sizeof(target) - 1);
        if (n > 0) {
            target[n] = 0;
            say("usb: interface %u of configuration %u: driver %s", ifc, c, strrchr(target, '/') + 1);
        } else if (interface_at(c, ifc, 0))
            say("usb: interface %u of configuration %u: no driver", ifc, c);
    }
    if (!find_carplay(&u))
        say("usb: CarPlay configuration %u is offered already (multiplexor %u, NCM %u / %u)", u.cfg, u.mux_ifc,
            u.ncm_ctrl, u.ncm_data);
    else
        say("usb: no CarPlay configuration offered yet (the vendor request 0x52 would add it)");
    return 0;
}

int usb_open(struct usb* u, unsigned wait_s)
{
    unsigned char bin, bout, intr;
    unsigned tries;
    memset(u, 0, sizeof(*u));
    u->fd = -1;
    g_u = u;
    say("usb: waiting up to %u s for an iPhone", wait_s);
    if (wait_apple(u, 0, wait_s) || read_descriptors(u)) {
        say("usb: no iPhone");
        return -1;
    }
    log_configurations(u);
    if (open_device(u))
        return -1;
    if (find_carplay(u)) {   /* not yet: the CarPlay configurations */
        unsigned char b[8];
        const unsigned old = u->devnum;
        const int r = control(u->fd, 0xc0, 0x52, 0, 4, b, 1, 1000);
        say("usb: CarPlay request (vendor 0x52): %s", r >= 0 ? "sent" : strerror(errno));
        close(u->fd);
        u->fd = -1;
        if (wait_apple(u, old, 15) || read_descriptors(u) || find_carplay(u)) {
            say("usb: no CarPlay configuration (multiplexor + NCM) after the request");
            return -1;
        }
        log_configurations(u);
        if (open_device(u))
            return -1;
    }
    say("usb: CarPlay configuration %u: multiplexor interface %u, NCM interfaces %u / %u", u->cfg, u->mux_ifc,
        u->ncm_ctrl, u->ncm_data);
    read_mac(u);
    u->first_cfg = attr_num(u->sysfs, "bConfigurationValue", 10);
    if (select_config(u))
        return -1;
    for (tries = 0; tries < 10 && claim(u, u->mux_ifc); ++tries)
        usleep(200000);
    if (!(u->claimed & (1u << u->mux_ifc)) || claim(u, u->ncm_ctrl) || claim(u, u->ncm_data))
        return -1;
    g_reaper_run = 1;
    if (pthread_create(&g_reaper, 0, reaper, u))
        return -1;
    g_reaper_on = 1;
    endpoints(u->cfg, u->mux_ifc, 0, &bin, &bout, &intr);
    if (!bin || !bout) {
        say("usb: the multiplexor interface %u has no bulk pipes", u->mux_ifc);
        return -1;
    }
    if (open_pipe(&u->mux_in, bin, 1, 0, 16384) || open_pipe(&u->mux_out, bout, 0, 0, 16384))
        return -1;
    say("usb: interface %u pipes %02x in / %02x out: open", u->mux_ifc, bin, bout);
    ncm_parameters(u);
    endpoints(u->cfg, u->ncm_ctrl, 0, &bin, &bout, &intr);
    if (intr && !open_pipe(&u->ncm_int, intr, 1, 1, 64)) {
        u->have_int = 1;
        say("usb: NCM notifications %02x: open", intr);
    }
    u->ncm_alt = 1;
    {
        struct usbdevfs_setinterface si;
        si.interface = u->ncm_data;
        si.altsetting = u->ncm_alt;
        if (ioctl(u->fd, USBDEVFS_SETINTERFACE, &si) < 0) {
            say("usb: NCM data interface %u alternate %u: %s", u->ncm_data, u->ncm_alt, strerror(errno));
            return -1;
        }
        say("usb: NCM data interface %u alternate %u: OK", u->ncm_data, u->ncm_alt);
    }
    endpoints(u->cfg, u->ncm_data, u->ncm_alt, &bin, &bout, &intr);
    if (!bin || !bout || open_pipe(&u->ncm_in, bin, 1, 0, u->ntb_in + 2048) ||
        open_pipe(&u->ncm_out, bout, 0, 0, u->ntb_in + 2048)) {
        say("usb: the NCM data interface has no bulk pipes");
        return -1;
    }
    say("usb: interface %u pipes %02x in / %02x out: open", u->ncm_data, bin, bout);
    if (!u->have_mac) {   /* our own, locally administered */
        cp_random(u->mac, 6);
        u->mac[0] = (unsigned char)((u->mac[0] & 0xfe) | 0x02);
    }
    g_armed = 1;
    return 0;
}

void usb_close(struct usb* u)
{
    struct usb_pipe* all[5];
    unsigned i, left = 0;
    all[0] = &u->mux_in;
    all[1] = &u->mux_out;
    all[2] = &u->ncm_in;
    all[3] = &u->ncm_out;
    all[4] = &u->ncm_int;
    g_closing = 1;   /* no new transfers */
    if (u->fd >= 0)
        for (i = 0; i < 5; ++i) {
            struct usb_pipe* p = all[i];
            if (!p->ready || !p->pending || p->done)
                continue;
            if (discard(p))
                ++left;
        }
    if (left)
        say("usb: %u transfer(s) did not end before the close", left);
    g_reaper_run = 0;
    if (g_reaper_on) {
        pthread_join(g_reaper, 0);
        g_reaper_on = 0;
    }
    if (u->fd >= 0) {
        release_all(u);
        /* the iPhone back in the configuration it had (the head unit's: 2), so that the head unit's iPod service can
         * have it again without the cable being pulled out (bench 2026-12-08: left in 6, the music stopped until then) */
        if (!g_gone && u->first_cfg && u->first_cfg != ~0u && u->cfg && u->first_cfg != u->cfg) {
            unsigned cfg = u->first_cfg;
            int r = ioctl(u->fd, USBDEVFS_SETCONFIGURATION, &cfg);
            if (r < 0 && errno == EBUSY)   /* an interface held by another program: as the head unit's udev rule */
                r = write_config(u, cfg);
            say("usb: configuration %u put back: %s", cfg, r < 0 ? strerror(errno) : "OK");
        }
        close(u->fd);
        u->fd = -1;
    }
}
