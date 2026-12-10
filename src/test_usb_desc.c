/* entry_carplay: host test of the descriptor parsing in cp_usb_linux.c (no device: the descriptor set of an iPhone
 * after the CarPlay request, built here as usbfs would give it).
 * SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 DeathWalkeR
 */
#include "cp_usb_linux.c"

struct cp_options g_opt;
volatile int g_stop;

static unsigned char* g_at;

static void put(const unsigned char* b, unsigned n)
{
    memcpy(g_at, b, n);
    g_at += n;
}

static void ifc(unsigned n, unsigned alt, unsigned eps, unsigned cls, unsigned sub, unsigned proto)
{
    const unsigned char d[9] = {9, 4, (unsigned char)n, (unsigned char)alt, (unsigned char)eps, (unsigned char)cls,
                                (unsigned char)sub, (unsigned char)proto, 0};
    put(d, 9);
}

static void ep(unsigned addr, unsigned attr)
{
    const unsigned char d[7] = {7, 5, (unsigned char)addr, (unsigned char)attr, 0x00, 0x02, 0};
    put(d, 7);
}

/* one configuration; full = with the multiplexor and NCM */
static void config(unsigned value, int full)
{
    unsigned char* start = g_at;
    const unsigned char head[9] = {9, 2, 0, 0, 0, (unsigned char)value, 0, 0xc0, 250};
    unsigned n = 0;
    put(head, 9);
    ifc(0, 0, 3, 0x06, 0x01, 0x01);   /* PTP */
    ep(0x81, 2);
    ep(0x02, 2);
    ep(0x83, 3);
    ++n;
    ifc(1, 0, 2, 0xff, 0xfe, 0x02);   /* Apple USB multiplexor */
    ep(0x84, 2);
    ep(0x05, 2);
    ++n;
    if (full) {
        const unsigned char header[5] = {5, 0x24, 0x00, 0x10, 0x01};
        const unsigned char unio[5] = {5, 0x24, 0x06, 3, 4};
        const unsigned char ether[13] = {13, 0x24, 0x0f, 7, 0, 0, 0, 0, 0xea, 0x05, 0, 0, 0};
        const unsigned char ncm[6] = {6, 0x24, 0x1a, 0x00, 0x01, 0x00};
        ifc(2, 0, 2, 0xff, 0xfd, 0x01);   /* Apple USB Ethernet */
        ep(0x86, 2);
        ep(0x07, 2);
        ifc(3, 0, 1, 0x02, 0x0d, 0x00);   /* NCM control */
        put(header, 5);
        put(unio, 5);
        put(ether, 13);
        put(ncm, 6);
        ep(0x88, 3);
        ifc(4, 0, 0, 0x0a, 0x00, 0x01);   /* NCM data, alternate 0: no pipes */
        ifc(4, 1, 2, 0x0a, 0x00, 0x01);   /* alternate 1 */
        ep(0x89, 2);
        ep(0x0a, 2);
        n += 3;
    }
    start[2] = (unsigned char)((g_at - start) & 0xff);
    start[3] = (unsigned char)((g_at - start) >> 8);
    start[4] = (unsigned char)n;
}

static int g_fail;

static void expect(int ok, const char* what)
{
    printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        g_fail = 1;
}

int main(void)
{
    const unsigned char dev[18] = {18, 1, 0x00, 0x02, 0, 0, 0, 64, 0xac, 0x05, 0xa8, 0x12, 0, 0, 1, 2, 3, 6};
    struct usb u;
    unsigned char bin, bout, intr;
    unsigned at, end, d, mac_index = 0;
    g_at = g_desc;
    put(dev, 18);
    config(1, 0);
    config(2, 0);
    config(3, 0);
    config(4, 0);
    config(5, 1);
    config(6, 1);
    g_descn = (unsigned)(g_at - g_desc);
    memset(&u, 0, sizeof(u));
    expect(find_carplay(&u) == 0, "a CarPlay configuration is found");
    expect(u.cfg == 6, "the highest one (6) is taken");
    expect(u.mux_ifc == 1 && u.ncm_ctrl == 3 && u.ncm_data == 4, "multiplexor 1, NCM control 3, NCM data 4");
    endpoints(6, 1, 0, &bin, &bout, &intr);
    expect(bin == 0x84 && bout == 0x05 && !intr, "multiplexor pipes 84 / 05");
    endpoints(6, 3, 0, &bin, &bout, &intr);
    expect(!bin && !bout && intr == 0x88, "NCM notifications 88");
    endpoints(6, 4, 0, &bin, &bout, &intr);
    expect(!bin && !bout, "NCM data alternate 0 has no pipes");
    endpoints(6, 4, 1, &bin, &bout, &intr);
    expect(bin == 0x89 && bout == 0x0a, "NCM data alternate 1 pipes 89 / 0a");
    endpoints(5, 4, 1, &bin, &bout, &intr);
    expect(bin == 0x89 && bout == 0x0a, "configuration 5 is read on its own");
    at = interface_at(6, 3, 0);
    end = interface_end(6, at);
    for (d = at + g_desc[at]; d + 4 <= end && g_desc[d]; d += g_desc[d])
        if (g_desc[d + 1] == 0x24 && g_desc[d + 2] == 0x0f)
            mac_index = g_desc[d + 3];
    expect(mac_index == 7, "the iMACAddress string index (7) is found in the NCM control interface");
    memset(&u, 0, sizeof(u));
    g_at = g_desc;
    put(dev, 18);
    config(1, 0);
    config(2, 0);
    g_descn = (unsigned)(g_at - g_desc);
    expect(find_carplay(&u) != 0, "no CarPlay configuration before the request");
    expect(interface_at(9, 0, 0) == 0, "a configuration that is not there");
    g_descn = 40;   /* cut in the middle of the first configuration */
    expect(find_carplay(&u) != 0 && interface_at(1, 1, 0) == 0, "a cut descriptor set is refused");
    printf(g_fail ? "USB DESCRIPTOR TEST FAILED\n" : "USB DESCRIPTOR TEST OK\n");
    return g_fail;
}
