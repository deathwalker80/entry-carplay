/* The iPhone's H.264 frames (NAL units each with their length in front) to Annex B.
 * SPDX-License-Identifier: GPL-3.0-only
 * Modified 2026 by DeathWalkeR: its own file, the lengths and the output bounded. */
#ifndef CP_ANNEXB_H
#define CP_ANNEXB_H

#include <string.h>

/* length-prefixed NAL units to Annex B (into out, up to 4 bytes per NAL unit longer for 1/2-byte lengths) */
static unsigned annexb(const unsigned char* in, unsigned n, unsigned nal_len, unsigned char* out, unsigned room, int* key)
{
    unsigned at = 0, o = 0;
    *key = 0;
    while (at + nal_len <= n) {
        unsigned len = 0, i;
        for (i = 0; i < nal_len; ++i)
            len = len << 8 | in[at + i];
        at += nal_len;
        /* compared this way round: at + len wraps for a length near 2^32 */
        if (!len || len > n - at || o + 4 + (unsigned long long)len > room)
            break;
        if ((in[at] & 0x1f) == 5)
            *key = 1;
        memcpy(out + o, "\0\0\0\1", 4);
        memcpy(out + o + 4, in + at, len);
        o += 4 + len;
        at += len;
    }
    return o;
}

#endif
