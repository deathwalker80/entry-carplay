/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 DeathWalkeR
 *
 * Host test of cp_acp.c's opening with the chip the unit is using too (acp_open_wait): a fake chip behind open, ioctl,
 * read and write (linked with -Wl,--wrap), busy for the first BUSY openings as on Lino's bench (2026-12-17): the
 * version's register refused, then a certificate length of 35888; free afterwards (version 05, 908 bytes).
 */
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/time.h>
#include <sys/types.h>

#include "cp.h"

int __real_open(const char* path, int flags, ...);
int __real_close(int fd);
ssize_t __real_read(int fd, void* b, size_t n);
ssize_t __real_write(int fd, const void* b, size_t n);
int __real_ioctl(int fd, unsigned long req, ...);

#define FAKE_FD 77

static int g_busy;          /* openings during which the unit uses the chip */
static int g_opens;         /* openings so far */
static unsigned g_reg;      /* the register last written */
static int g_refused;       /* writes refused in this opening */

unsigned get16(const unsigned char* p)
{
    return (unsigned)p[0] << 8 | p[1];
}

void put16(unsigned char* p, unsigned v)
{
    p[0] = (unsigned char)(v >> 8);
    p[1] = (unsigned char)v;
}

long long ms_now(void)
{
    struct timeval tv;
    gettimeofday(&tv, 0);
    return (long long)tv.tv_sec * 1000 + tv.tv_usec / 1000;
}

void say(const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    putchar('\n');
}

int __wrap_open(const char* path, int flags, ...)
{
    if (!strcmp(path, "/dev/i2c-0")) {
        ++g_opens;
        g_refused = 0;
        return FAKE_FD;
    }
    return __real_open(path, flags);
}

int __wrap_close(int fd)
{
    return fd == FAKE_FD ? 0 : __real_close(fd);
}

int __wrap_ioctl(int fd, unsigned long req, ...)
{
    va_list ap;
    long arg;
    va_start(ap, req);
    arg = va_arg(ap, long);
    va_end(ap);
    if (fd == FAKE_FD)
        return 0;
    return __real_ioctl(fd, req, arg);
}

static int busy(void)
{
    return g_opens <= g_busy;
}

ssize_t __wrap_write(int fd, const void* b, size_t n)
{
    if (fd != FAKE_FD)
        return __real_write(fd, b, n);
    g_reg = ((const unsigned char*)b)[0];
    if (busy() && g_reg == 0x00 && g_refused < 100) {   /* the unit talks to the chip: 100 writes refused */
        ++g_refused;
        errno = EREMOTEIO;
        return -1;
    }
    return (ssize_t)n;
}

ssize_t __wrap_read(int fd, void* b, size_t n)
{
    unsigned char* o = b;
    size_t i;
    if (fd != FAKE_FD)
        return __real_read(fd, b, n);
    memset(o, 0, n);
    if (g_reg == 0x00 && n == 4) {
        o[0] = 0x05;
        o[2] = 2;
    } else if (g_reg == 0x30 && n == 2) {
        o[0] = busy() ? 0x8c : 0x03;   /* 35888 while the unit reads it, 908 when free */
        o[1] = busy() ? 0x30 : 0x8c;
    } else if (g_reg >= 0x31 && g_reg < 0x31 + 8) {
        for (i = 0; i < n; ++i)
            o[i] = (unsigned char)(g_reg + i);
    }
    return (ssize_t)n;
}

static int g_fail;

static void check(int ok, const char* what)
{
    printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        g_fail = 1;
}

/* argv[1]: "busy3" (the unit uses the chip for the first 3 openings) or "always" (for all of them) */
int main(int argc, char** argv)
{
    const unsigned char* cert;
    unsigned n;
    if (argc > 1 && !strcmp(argv[1], "always")) {
        g_busy = 1000;
        check(acp_open_wait(10, 1) == -1 && g_opens == 10, "chip busy all along: given up after 10 tries");
        check(acp_cert(&cert, &n) == -1, "and no certificate");
    } else {
        g_busy = 3;
        check(acp_open_wait(10, 1) == 0 && g_opens == 4, "chip busy 3 times: opened at the 4th try");
        check(acp_cert(&cert, &n) == 0 && n == 908 && cert[0] == 0x31 && cert[907] == (unsigned char)(0x38 + 11),
              "then the certificate is the chip's 908 bytes");
        check(acp_open_wait(10, 1) == 0 && g_opens == 4, "opened already: not opened again");
    }
    printf(g_fail ? "acp: FAILED\n" : "acp: all passed\n");
    return g_fail;
}
