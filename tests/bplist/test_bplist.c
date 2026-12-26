/* The property list decoder against hostile input (host, AddressSanitizer): a count that wraps, shared references
 * that expand without end, one large data object referenced many times. SPDX-License-Identifier: GPL-3.0-only */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cp_bplist.h"

static int g_failed;
static void check(const char* what, int ok)
{
    printf("%s: %s\n", ok ? "ok" : "FAIL", what);
    g_failed += !ok;
}

static unsigned char b[400000];
static unsigned at, off[64], objs;
static void be4(unsigned v)
{
    b[at++] = (unsigned char)(v >> 24);
    b[at++] = (unsigned char)(v >> 16);
    b[at++] = (unsigned char)(v >> 8);
    b[at++] = (unsigned char)v;
}
static void start(void)
{
    memcpy(b, "bplist00", 8);
    at = 8;
    objs = 0;
}
static void object(void) { off[objs++] = at; }
/* offset table (4 bytes each) and trailer; object 0 is the top one, references are 2 bytes */
static struct bp* decode(void)
{
    const unsigned table = at;
    unsigned i;
    struct bp* v;
    unsigned char* exact;
    for (i = 0; i < objs; ++i)
        be4(off[i]);
    memset(b + at, 0, 32);
    b[at + 6] = 4;
    b[at + 7] = 2;
    b[at + 15] = (unsigned char)objs;
    at += 28;
    be4(table);
    exact = (unsigned char*)malloc(at);   /* so a read past the end is seen */
    memcpy(exact, b, at);
    v = bp_decode(exact, at);
    free(exact);
    return v;
}
static void big_data(unsigned refs, unsigned size)
{
    unsigned i;
    start();
    object();
    b[at++] = 0xaf; b[at++] = 0x11; b[at++] = (unsigned char)(refs >> 8); b[at++] = (unsigned char)refs;
    for (i = 0; i < refs; ++i) { b[at++] = 0; b[at++] = 1; }
    object();
    b[at++] = 0x4f; b[at++] = 0x12;
    be4(size);
    memset(b + at, 0x5a, size);
    at += size;
}

int main(void)
{
    struct bp* v;
    unsigned i;

    start();   /* data whose 4-byte count wraps p + count */
    object();
    b[at++] = 0x4f; b[at++] = 0x12;
    be4(0xfffffff8u);
    v = decode();
    check("a count larger than the data is refused", !v);
    bp_free(v);

    start();   /* 30 arrays, each holding the next one twice: 2^30 objects */
    for (i = 0; i < 30; ++i) {
        object();
        b[at++] = 0xa2; b[at++] = 0; b[at++] = (unsigned char)(i + 1); b[at++] = 0; b[at++] = (unsigned char)(i + 1);
    }
    object();
    b[at++] = 0x09;
    v = decode();
    check("shared references that expand without end are refused", !v);
    bp_free(v);

    big_data(20000, 2000);   /* 42 KB of plist, 40 MB once expanded */
    v = decode();
    check("shared references to a large data object are refused", !v);
    bp_free(v);

    big_data(1, 200000);
    v = decode();
    check("one 200 KB data object still decodes", v && v->type == BP_ARRAY && v->n == 1 && v->items[0]->n == 200000);
    bp_free(v);

    printf("%s\n", g_failed ? "FAILED" : "all passed");
    return g_failed != 0;
}
