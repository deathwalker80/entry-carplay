/* nbt_carplay: the car's Apple authentication chip (ACP 2.0B on I2C bus 0, dev-i2c node below).
 * SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Valentin Radu
 * Modified 2026 by DeathWalkeR for the EntryEvo (Linux): the chip through /dev/i2c-N with I2C_SLAVE (bus and 7 bit
 * address from --acp-bus / --acp-addr, default i2c-0 / 0x10); the register protocol is unchanged. Slow transfers
 * are logged; acp_probe (--i2c-probe) only reads, at the two addresses of the Apple chips, on every bus.
 *
 * Car 2026-11-23 (nbt_carplay_probe acp): registers are read by writing the register number and reading after a
 * pause (an immediate read fails with EIO while the chip wakes up); version 03 = 2.0B, protocol 2.0, RSA-1024 /
 * SHA-1, certificate 908 bytes; a signature takes about 1.5 s. Used by iAP2 (authentication) and AirPlay
 * (auth-setup), one at a time.
 */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <linux/i2c-dev.h>
#include "cp.h"

unsigned g_acp_bus = 0;      /* --acp-bus */
unsigned g_acp_addr = 0x10;  /* --acp-addr, 7 bit; default from oguzkarcan's EntryEvo notes (i2c-0, 0x10), unchecked */

static int g_fd = -1;
static pthread_mutex_t g_m = PTHREAD_MUTEX_INITIALIZER;
static unsigned char g_cert[1280];
static unsigned g_certn;
static unsigned char g_version[4];

/* a transfer slower than this is logged (the bus or the chip held up: a NAK comes back in well under a millisecond) */
#define ACP_SLOW_MS 200

static void slow(const char* what, unsigned reg, long long t0)
{
    const long long ms = ms_now() - t0;
    if (ms >= ACP_SLOW_MS)
        say("acp: %s of register 0x%02x took %lld ms (%s)", what, reg, ms, strerror(errno));
}

static int raw_write(const unsigned char* data, unsigned n)
{
    int tries;
    for (tries = 0; tries < 50; ++tries) {
        const long long t0 = ms_now();
        if (write(g_fd, data, n) == (ssize_t)n)
            return 0;
        slow("write", data[0], t0);
        usleep(1000);
    }
    say("acp: write of register 0x%02x failed: %s", data[0], strerror(errno));
    return -1;
}

static int reg_read(unsigned reg, unsigned char* out, unsigned n)
{
    const unsigned char r = (unsigned char)reg;
    int tries, k;
    for (tries = 0; tries < 5; ++tries) {
        if (raw_write(&r, 1))
            return -1;
        for (k = 0; k < 20; ++k) {
            long long t0;
            usleep(1000);
            t0 = ms_now();
            if (read(g_fd, out, n) == (ssize_t)n)
                return 0;
            slow("read", reg, t0);
        }
    }
    say("acp: read of register 0x%02x (%u bytes) failed: %s", reg, n, strerror(errno));
    return -1;
}

static int reg_write(unsigned reg, const unsigned char* data, unsigned n)
{
    unsigned char b[1 + 128];
    if (n > 128)
        return -1;
    b[0] = (unsigned char)reg;
    memcpy(b + 1, data, n);
    return raw_write(b, n + 1);
}

int acp_open(void)
{
    unsigned char n[2];
    unsigned i;
    int tries;
    pthread_mutex_lock(&g_m);
    if (g_fd >= 0) {
        pthread_mutex_unlock(&g_m);
        return 0;
    }
    {
        char node[32];
        snprintf(node, sizeof(node), "/dev/i2c-%u", g_acp_bus);
        say("acp: opening %s, address 0x%02x", node, g_acp_addr);
        g_fd = open(node, O_RDWR);
        if (g_fd < 0) {
            say("acp: %s: %s", node, strerror(errno));
            goto fail;
        }
        /* I2C_SLAVE, not I2C_SLAVE_FORCE: if a kernel driver owns the address, the chip is left to it */
        if (ioctl(g_fd, I2C_SLAVE, (long)g_acp_addr) < 0) {
            say("acp: %s address 0x%02x: %s", node, g_acp_addr, strerror(errno));
            goto fail;
        }
        say("acp: %s address 0x%02x", node, g_acp_addr);
    }
    /* the first answer after a pause can be ff ff ff ff (car 2026-11-23): asked again */
    for (tries = 0; tries < 3; ++tries)
        if (!reg_read(0x00, g_version, 4) && g_version[0] != 0xff)
            break;
    if (tries == 3)
        goto fail;
    say("acp: version 0x%02x (%s), protocol %u.%u", g_version[0],
        g_version[0] == 0x03 ? "2.0B" : g_version[0] == 0x05 ? "2.0C" : g_version[0] == 0x07 ? "3.0" : "?",
        g_version[2], g_version[3]);
    if (reg_read(0x30, n, 2))
        goto fail;
    g_certn = get16(n);
    if (!g_certn || g_certn > sizeof(g_cert)) {
        say("acp: certificate length %u", g_certn);
        goto fail;
    }
    for (i = 0; i * 128 < g_certn; ++i)
        if (reg_read(0x31 + i, g_cert + i * 128, g_certn - i * 128 < 128 ? g_certn - i * 128 : 128))
            goto fail;
    say("acp: certificate %u bytes", g_certn);
    pthread_mutex_unlock(&g_m);
    return 0;
fail:
    if (g_fd >= 0)
        close(g_fd);
    g_fd = -1;
    pthread_mutex_unlock(&g_m);
    return -1;
}

/* acp_open, asked again up to tries times pause_ms apart: the chip is the unit's too, and at a plug-in its own iAP2 can be
 * reading it at the same moment (Lino's bench 2026-12-17: writes refused, then a certificate length of 35888) */
int acp_open_wait(unsigned tries, unsigned pause_ms)
{
    unsigned t;
    for (t = 1; acp_open(); ++t) {
        if (t >= tries)
            return -1;
        say("acp: the chip does not answer (try %u of %u): the unit may be using it, asked again in %u ms", t, tries,
            pause_ms);
        usleep(pause_ms * 1000u);
    }
    return 0;
}

int acp_cert(const unsigned char** cert, unsigned* n)
{
    if (acp_open())
        return -1;
    *cert = g_cert;
    *n = g_certn;
    return 0;
}

int acp_major(void)
{
    return g_version[2] ? g_version[2] : 2;
}

/* challenge length, challenge, start; the status polled until "signature ready" (0x10), up to 5 s */
int acp_sign(const unsigned char* challenge, unsigned clen, unsigned char* sig, unsigned* slen)
{
    unsigned char b[2];
    unsigned i, status = 0, n;
    const long long t0 = ms_now();
    int r = -1;
    if (clen == 0 || clen > 128 || acp_open())
        return -1;
    pthread_mutex_lock(&g_m);
    put16(b, clen);
    if (reg_write(0x20, b, 2) || reg_write(0x21, challenge, clen))
        goto out;
    b[0] = 1;
    if (reg_write(0x10, b, 1))
        goto out;
    for (i = 0; i < 250; ++i) {
        usleep(20000);
        if (reg_read(0x10, b, 1) == 0) {
            status = b[0];
            if ((status & 0x70) == 0x10 || (status & 0x80))
                break;
        }
    }
    if ((status & 0x70) != 0x10) {
        say("acp: signing ended with status 0x%02x after %lld ms", status, ms_now() - t0);
        if (reg_read(0x05, b, 1) == 0)
            say("acp: error code 0x%02x", b[0]);
        goto out;
    }
    if (reg_read(0x11, b, 2))
        goto out;
    n = get16(b);
    if (n == 0 || n > 128 || reg_read(0x12, sig, n))
        goto out;
    *slen = n;
    say("acp: signed %u bytes in %lld ms", clen, ms_now() - t0);
    r = 0;
out:
    pthread_mutex_unlock(&g_m);
    return r;
}

/* --i2c-probe: on every /dev/i2c-N, the two addresses of the Apple chips (0x10, 0x11), read only. No register is
 * written (not even the register number): a plain read of 4 bytes, which on an Apple chip starts at register 0x00
 * (version). An address owned by a kernel driver is not touched (I2C_SLAVE refuses it). Returns how many answered. */
int acp_probe(void)
{
    static const unsigned addrs[] = {0x10, 0x11};
    unsigned bus, a;
    int found = 0;
    for (bus = 0; bus < 8; ++bus) {
        char node[32];
        int fd;
        snprintf(node, sizeof(node), "/dev/i2c-%u", bus);
        if (access(node, F_OK))
            continue;
        for (a = 0; a < sizeof(addrs) / sizeof(addrs[0]); ++a) {
            unsigned char b[4];
            int k, ok = 0, err = 0;
            long long t0, worst = 0;
            fd = open(node, O_RDWR);
            if (fd < 0) {
                say("probe: %s: %s", node, strerror(errno));
                break;
            }
            if (ioctl(fd, I2C_SLAVE, (long)addrs[a]) < 0) {
                say("probe: %s 0x%02x: %s (a kernel driver has it: not touched)", node, addrs[a], strerror(errno));
                close(fd);
                continue;
            }
            for (k = 0; k < 20 && !ok; ++k) {   /* an Apple chip that sleeps does not answer the first read */
                t0 = ms_now();
                if (read(fd, b, 4) == 4)
                    ok = 1;
                else
                    err = errno;
                if (ms_now() - t0 > worst)
                    worst = ms_now() - t0;
                if (!ok)
                    usleep(2000);
            }
            if (ok) {
                ++found;
                say("probe: %s 0x%02x answers after %d read(s): %02x %02x %02x %02x%s (slowest read %lld ms)", node,
                    addrs[a], k, b[0], b[1], b[2], b[3],
                    b[0] == 0x03 || b[0] == 0x05 || b[0] == 0x07 ? " = Apple chip version byte" : "", worst);
            } else
                say("probe: %s 0x%02x no answer (%s, slowest read %lld ms)", node, addrs[a], strerror(err), worst);
            close(fd);
        }
    }
    say("probe: %d address(es) answered", found);
    return found;
}
