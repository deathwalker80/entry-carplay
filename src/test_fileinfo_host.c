/* entry_carplay: host check of CurrentAudioFileInfo 0xC9D (cp_source_evo.c), the bytes iDrive gets for the cluster.
 * SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "cp.h"

void say(const char* fmt, ...) { (void)fmt; }
void knob_key(const char* line) { (void)line; }

static struct source_msg g_last;
static uint8_t g_data[1024];
static int g_sent;

static int capture(const struct source_msg* m)
{
    g_last = *m;
    memcpy(g_data, m->data, m->len);
    ++g_sent;
    return 0;
}

static void get_c9d(void)
{
    struct source_msg m = {0x0100, 0x24, 0x70, 0xc9d, 0x1, 0, 0};
    source_message(&m, 0);
}

int main(void)
{
    static const uint8_t empty[] = {0, 1, 1, 0x2a, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    /* "Aé" "€" "😀": 1-, 2-, 3- and 4-byte UTF-8, the last a surrogate pair */
    static const uint8_t track[] = {0, 1, 1, 0x2a, 0, 0, 'A', 0, 0xe9, 0, 0, 0, 0x20, 0xac, 0, 0,
                                    0, 0xd8, 0x3d, 0xde, 0x00, 0, 0};
    char longer[100];
    source_init(capture);

    get_c9d();   /* before any track: three empty texts, a Status to the asker */
    assert(g_sent == 1 && g_last.addr == 0x0100 && g_last.fkt == 0xc9d && g_last.op == 0xc);
    assert(g_last.len == sizeof(empty) && !memcmp(g_data, empty, sizeof(empty)));

    source_track("A\xc3\xa9", "\xe2\x82\xac", "\xf0\x9f\x98\x80");
    get_c9d();
    assert(g_last.len == sizeof(track) && !memcmp(g_data, track, sizeof(track)));

    source_tick(5000);   /* the music not on the car's route: nothing sent */
    assert(g_sent == 2);

    memset(longer, 'x', sizeof(longer) - 1);   /* 99 characters: 60 kept; a broken byte becomes '?' */
    longer[99] = 0;
    longer[0] = (char)0xc3;
    source_track(longer, "", "");
    get_c9d();
    assert(g_last.len == 4 + (3 + 120) + 3 + 3 && g_data[5] == 0 && g_data[6] == '?' && g_data[126] == 0);

    puts("test_fileinfo_host: ok");
    return 0;
}
