/* host test of the touchscreen datagrams (cp_touch_evo.c's touch_feed): built datagrams, as the notes describe them */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "cp.h"
struct cp_options g_opt;
volatile int g_stop;
void say(const char* fmt, ...) { va_list a; va_start(a, fmt); vprintf(fmt, a); va_end(a); putchar('\n'); }
long long ms_now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000LL + t.tv_nsec / 1000000; }
void airplay_hid(unsigned uid, const unsigned char* r, unsigned n) { (void)uid; (void)r; (void)n; }
void source_input(long long at, int to_idrive) { (void)at; (void)to_idrive; }
static int fails;
static void check(int ok, const char* what) { printf("%s: %s\n", ok ? "ok  " : "FAIL", what); if (!ok) ++fails; }

/* one message of 12 records: record 4 on carry the stream [flags][N][contacts...] */
static unsigned records(unsigned char* out, unsigned char seq0, const unsigned char* stream, unsigned sn, int notouch)
{
    unsigned char data[48];
    unsigned r;
    memset(data, 0, sizeof(data));
    memcpy(data + 16, stream, sn);
    if (notouch)
        data[1 * 4 + 2] = 1;
    for (r = 0; r < 12; ++r) {
        unsigned char* p = out + r * 8;
        p[0] = 0;
        p[1] = r == 0 ? 0xc5 : r == 11 ? 0xc3 : 0xc1;
        p[2] = 0;
        p[3] = (unsigned char)(seq0 + r);
        memcpy(p + 4, data + r * 4, 4);
    }
    return 12 * 8;
}

static unsigned datagram(unsigned char* out, const unsigned char* recs, unsigned n)
{
    out[0] = 0xb0; out[1] = 0x04; out[2] = 0x80; out[3] = 0x02;
    out[4] = 0; out[5] = 0; out[6] = (unsigned char)((16 + n - 8) >> 8); out[7] = (unsigned char)(16 + n - 8);
    memset(out + 8, 0, 8);
    memcpy(out + 16, recs, n);
    return 16 + n;
}

int main(void)
{
    struct touch_dec d;
    struct touch_contact c[TOUCH_MAX_CONTACTS];
    unsigned char recs[200], dg[300];
    /* one finger down at 1000,300 (id 3), then a second at 200,100 (id 5) moving */
    static const unsigned char one[] = {0x40, 1, 0x03, 0xe8, 0x01, 0x2c, 9, 0x13};
    static const unsigned char two[] = {0x80, 2, 0x03, 0xe8, 0x01, 0x2c, 9, 0x23, 0x00, 0xc8, 0x00, 0x64, 7, 0x15};
    unsigned n;
    int got, m;
    touch_reset(&d);
    n = records(recs, 10, one, sizeof(one), 0);
    m = touch_feed(&d, dg, datagram(dg, recs, n), c, TOUCH_MAX_CONTACTS, &got);
    check(m == 1 && got == 1 && c[0].x == 1000 && c[0].y == 300 && c[0].state == 1 && c[0].id == 3 && c[0].size == 9,
          "one datagram, one finger down at 1000,300");
    /* the same message spread over three datagrams: records 0-1, 2-6, 7-11 */
    n = records(recs, 22, two, sizeof(two), 0);
    m = touch_feed(&d, dg, datagram(dg, recs, 16), c, TOUCH_MAX_CONTACTS, &got);
    check(m == 0 && got == -1, "first part: nothing yet");
    m = touch_feed(&d, dg, datagram(dg, recs + 16, 40), c, TOUCH_MAX_CONTACTS, &got);
    check(m == 0 && got == -1, "second part: nothing yet");
    m = touch_feed(&d, dg, datagram(dg, recs + 56, 40), c, TOUCH_MAX_CONTACTS, &got);
    check(m == 1 && got == 2 && c[1].x == 200 && c[1].y == 100 && c[1].id == 5 && c[0].state == 2,
          "three datagrams joined: two fingers, the second one straddling records 6 and 7");
    /* a record lost: the message is dropped, the next one is read */
    n = records(recs, 34, one, sizeof(one), 0);
    m = touch_feed(&d, dg, datagram(dg, recs, 16), c, TOUCH_MAX_CONTACTS, &got);
    m = touch_feed(&d, dg, datagram(dg, recs + 24, 72), c, TOUCH_MAX_CONTACTS, &got);
    check(m == 0 && got == -1 && d.broken > 0, "a record lost: message dropped");
    n = records(recs, 60, one, sizeof(one), 0);
    m = touch_feed(&d, dg, datagram(dg, recs, n), c, TOUCH_MAX_CONTACTS, &got);
    check(m == 1 && got == 1, "the next whole message is read again");
    /* a message without touch data, as the HMI ignores it */
    n = records(recs, 80, one, sizeof(one), 1);
    m = touch_feed(&d, dg, datagram(dg, recs, n), c, TOUCH_MAX_CONTACTS, &got);
    check(m == 1 && got == -1 && d.empty == 1, "message without touch data: no contacts");
    /* not the touchscreen's */
    dg[0] = 0;
    check(touch_feed(&d, dg, 112, c, TOUCH_MAX_CONTACTS, &got) == -1, "another datagram: refused");
    if (!fails)
        printf("TOUCH TEST OK\n");
    return fails ? 1 : 0;
}
