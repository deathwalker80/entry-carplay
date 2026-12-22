/* entry_carplay: the CarPlay picture on the EntryEvo's own screen (--display).
 * SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 DeathWalkeR
 *
 * The car's own H.264 decoder does the work: /usr/lib/libxsvideo.so.4, driver type 1, decodes on the IVA-HD and draws
 * on an IVI surface of its own (it talks to Wayland itself). It is fed whole access units in Annex B, each in a
 * dma-buf of omapdrm (libdrm.so.2 + libdrm_omap.so.1). The surface is placed on the HMI's full-screen layer with the
 * car's LayerManagerControl. Everything is opened with dlopen: a missing library or symbol only means "no picture",
 * the session goes on.
 *
 * Checked against the bench's own /usr/lib/libxsvideo.so.4.1.3 (2026-12-08): the symbols below are exported, the frame
 * rate of xsv_configure_stream is read from s0, xsv_receive_event reads 20 bytes, xsv_open logs "type=%d,
 * surface_id=0x%x, title='%s'", xsv_decode_video_frame "dmabuf=%d, length=%d".
 * What is known of these car libraries comes from their exported symbols and from Jiraiya43's public notes on them
 * (entrynav2-android-auto: platform/xsv_api.h, omap_dmabuf.hpp, evo_ilm.hpp); no code of that project is used.
 *   xsv_open(type, ivi_surface_id, title) -> handle; xsv_configure_stream(h, w, h, float fps) (fps in s0, hard float);
 *   xsv_set_output_dimension(h, w, h); xsv_enable_frame_events(h); xsv_update(h); xsv_start(h);
 *   xsv_decode_video_frame(h, dmabuf_fd, length); xsv_get_event_queue_fd(h) + xsv_receive_event(h, int ev[5], 0)
 *   (ev[0] type: 1 playing, 2 stopped, 5 error, 6 watchdog error, 7 aborted, 9 dma-buf free again, 10 frame);
 *   xsv_stop(h); xsv_close(h).
 *   drmOpen("omapdrm", 0) -> omap_device_new(fd) -> omap_bo_new(dev, size, 2 = write-combine) -> omap_bo_dmabuf(bo)
 *   + omap_bo_map(bo).
 *   LayerManagerControl get surface|layer <id>; set surface <id> source|destination region x y w h;
 *   set surface <id> visibility 0|1; set layer <id> render order <id,id,...> (replaces the whole list).
 *   /etc/wayland/compositor.conf genivi-flip-renderorder=1: the first surface of a render order is on top.
 *
 * Safety: nothing is changed before every check passed (layer visible, its render order readable, our surface id
 * free); the layer's list is read back after each change; on close (and atexit) our surface is hidden, taken out of
 * the list with the others kept in their order, and the decoder is closed. A killed process loses its Wayland
 * surface, which the compositor removes.
 */
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include "cp.h"

#define SURFACE_ID 0x7ec00001u   /* our IVI surface: checked free before use */
#define LAYER_ID 0x80000000u     /* the HMI's full-screen layer */
#define BUFS 8
#define BUF_SIZE (1u << 20)
#define MAX_ORDER 64

typedef void* (*xsv_open_t)(int, uint32_t, const char*);
typedef void (*xsv_close_t)(void*);
typedef int (*xsv_configure_stream_t)(void*, uint32_t, uint32_t, float);
typedef int (*xsv_dim_t)(void*, uint32_t, uint32_t);
typedef int (*xsv_h_t)(void*);
typedef int (*xsv_decode_t)(void*, int, uint32_t);
typedef int (*xsv_receive_t)(void*, int*, int);

typedef int (*drm_open_t)(const char*, const char*);
typedef void (*drm_close_t)(int);
typedef void* (*omap_device_new_t)(int);
typedef void (*omap_device_del_t)(void*);
typedef void* (*omap_bo_new_t)(void*, uint32_t, uint32_t);
typedef void (*omap_bo_del_t)(void*);
typedef int (*omap_bo_dmabuf_t)(void*);
typedef void* (*omap_bo_map_t)(void*);

static struct {
    xsv_open_t open;
    xsv_close_t close;
    xsv_configure_stream_t configure;
    xsv_dim_t output;
    xsv_h_t frame_events, update, start, stop;
    xsv_decode_t decode;
    xsv_h_t queue_fd;
    xsv_receive_t receive;
    drm_open_t drm_open;
    drm_close_t drm_close;
    omap_device_new_t dev_new;
    omap_device_del_t dev_del;
    omap_bo_new_t bo_new;
    omap_bo_del_t bo_del;
    omap_bo_dmabuf_t bo_dmabuf;
    omap_bo_map_t bo_map;
} X;

struct buf {
    void* bo;
    int fd;
    unsigned char* map;
    int busy;
    unsigned long long seq;   /* when it was handed to the decoder */
};

static pthread_mutex_t g_m = PTHREAD_MUTEX_INITIALIZER;
static pthread_t g_events;
static int g_events_on, g_on, g_shown, g_attached, g_top_first, g_drm = -1, g_have_key;
static volatile int g_events_stop;
static volatile int g_aborted;   /* the decoder gave its stream up: only a new one plays again */
#define GAVE_UP 3                /* the helper's exit status then */
static void* g_dev;
static void* g_h;
static struct buf g_buf[BUFS];
static unsigned long long g_sent, g_dropped, g_done, g_reused;
static unsigned g_screen_w, g_screen_h;
static char g_lmc[64];

/* ---- LayerManagerControl ---- */

/* runs LayerManagerControl with args (no shell), output into out; at most 5 s. 0 = exit status 0 */
static int lmc(char* out, unsigned size, const char* a1, const char* a2, const char* a3, const char* a4,
               const char* a5, const char* a6, const char* a7, const char* a8, const char* a9)
{
    const char* argv[11] = {g_lmc, a1, a2, a3, a4, a5, a6, a7, a8, a9, 0};
    int p[2], status = -1;
    unsigned n = 0;
    pid_t pid;
    long long end;
    if (out && size)
        out[0] = 0;
    if (pipe(p))
        return -1;
    pid = fork();
    if (pid < 0) {
        close(p[0]);
        close(p[1]);
        return -1;
    }
    if (pid == 0) {
        dup2(p[1], 1);
        dup2(p[1], 2);
        close(p[0]);
        close(p[1]);
        execv(g_lmc, (char* const*)argv);
        _exit(127);
    }
    close(p[1]);
    fcntl(p[0], F_SETFL, O_NONBLOCK);
    end = ms_now() + 5000;
    for (;;) {
        struct pollfd f = {p[0], POLLIN, 0};
        int r = poll(&f, 1, 100);
        if (r > 0) {
            char tmp[512];
            ssize_t k = read(p[0], tmp, sizeof(tmp));
            if (k > 0) {
                if (out && n + 1 < size) {
                    unsigned c = (unsigned)k < size - 1 - n ? (unsigned)k : size - 1 - n;
                    memcpy(out + n, tmp, c);
                    n += c;
                    out[n] = 0;
                }
                continue;
            }
            if (k == 0)
                break;
        }
        if (ms_now() > end) {
            kill(pid, SIGKILL);
            say("display: LayerManagerControl %s %s %s did not answer in 5 s", a1, a2 ? a2 : "", a3 ? a3 : "");
            break;
        }
    }
    close(p[0]);
    if (waitpid(pid, &status, 0) < 0)
        return -1;
    return WIFEXITED(status) && WEXITSTATUS(status) == 0 ? 0 : -1;
}

static void hex(char* b, unsigned size, uint32_t v)
{
    snprintf(b, size, "%u", v);
}

/* the surface ids on the "render order" line of "get layer": every "(0x...)" on it, in order. -1: no such line */
static int render_order(uint32_t layer, uint32_t* ids, unsigned max, unsigned* n)
{
    char out[4096], l[16];
    const char* line;
    const char* end;
    hex(l, sizeof(l), layer);
    *n = 0;
    if (lmc(out, sizeof(out), "get", "layer", l, 0, 0, 0, 0, 0, 0))
        return -1;
    line = strstr(out, "render order");
    if (!line)
        return -1;
    end = strchr(line, '\n');
    if (!end)
        end = line + strlen(line);
    while (line < end) {
        const char* x = strstr(line, "(0x");
        if (!x || x >= end)
            break;
        if (*n < max)
            ids[(*n)++] = (uint32_t)strtoul(x + 1, 0, 16);
        line = x + 3;
    }
    return 0;
}

static int layer_visible(uint32_t layer, unsigned* w, unsigned* h)
{
    char out[4096], l[16];
    const char* v;
    const char* d;
    hex(l, sizeof(l), layer);
    if (lmc(out, sizeof(out), "get", "layer", l, 0, 0, 0, 0, 0, 0)) {
        say("display: get layer 0x%08x failed: %.300s", layer, out);
        return -1;
    }
    say("display: layer 0x%08x:\n%s", layer, out);
    v = strstr(out, "visibility:");
    if (!v || atoi(v + 11) != 1) {
        say("display: layer 0x%08x is not visible: not used", layer);
        return -1;
    }
    d = strstr(out, "destination region:");
    if (d) {
        const char* pw = strstr(d, "w=");
        const char* ph = strstr(d, "h=");
        if (pw && ph) {
            *w = (unsigned)atoi(pw + 2);
            *h = (unsigned)atoi(ph + 2);
        }
    }
    return 0;
}

static int surface_exists(uint32_t id)
{
    char out[2048], s[16];
    hex(s, sizeof(s), id);
    if (lmc(out, sizeof(out), "get", "surface", s, 0, 0, 0, 0, 0, 0))
        return 0;
    return strstr(out, "surface") && !strstr(out, "failed") && !strstr(out, "not found") && !strstr(out, "Error");
}

static int set_order(uint32_t layer, const uint32_t* ids, unsigned n)
{
    char list[MAX_ORDER * 12], l[16];
    unsigned i, k = 0;
    list[0] = 0;
    for (i = 0; i < n; ++i)
        k += (unsigned)snprintf(list + k, sizeof(list) - k, "%s%u", i ? "," : "", ids[i]);
    hex(l, sizeof(l), layer);
    say("display: render order of layer 0x%08x -> %s", layer, list);
    return lmc(0, 0, "set", "layer", l, "render", "order", list, 0, 0, 0);
}

static int find_lmc(void)
{
    static const char* where[] = {"/usr/bin/LayerManagerControl", "/usr/sbin/LayerManagerControl",
                                  "/bin/LayerManagerControl", "/opt/app/usr/bin/LayerManagerControl"};
    unsigned i;
    for (i = 0; i < sizeof(where) / sizeof(where[0]); ++i)
        if (!access(where[i], X_OK)) {
            snprintf(g_lmc, sizeof(g_lmc), "%s", where[i]);
            return 0;
        }
    say("display: LayerManagerControl not found");
    return -1;
}

/* genivi-flip-renderorder in the compositor's configuration: 1 = the first surface of a list is on top */
static void read_flip(void)
{
    FILE* f = fopen("/etc/wayland/compositor.conf", "r");
    char line[256];
    g_top_first = 0;
    if (!f) {
        say("display: /etc/wayland/compositor.conf not readable: standard order (last on top)");
        return;
    }
    while (fgets(line, sizeof(line), f)) {
        const char* k = strstr(line, "genivi-flip-renderorder");
        if (k && line[0] != '#' && line[0] != ';') {
            const char* e = strchr(k, '=');
            if (e)
                g_top_first = atoi(e + 1) == 1;
        }
    }
    fclose(f);
    say("display: compositor render order: %s", g_top_first ? "first on top (flipped)" : "last on top");
}

/* ---- the volume bar's surface (cp_volume_wl.c, in its own process): placed on top while it shows ---- */

/* before the surface is made: LayerManagerControl there, the layer visible, the id free */
int display_bar_ready(uint32_t id)
{
    unsigned w = 0, h = 0;
    setenv("XDG_RUNTIME_DIR", "/run/system/0", 0);
    setenv("WAYLAND_DISPLAY", "wayland-0", 0);
    if (find_lmc() || layer_visible(LAYER_ID, &w, &h) || surface_exists(id))
        return -1;
    read_flip();
    return 0;
}

/* the surface's id taken out of the layer's list, or put on top of it */
static int bar_order(uint32_t id, int on)
{
    uint32_t ids[MAX_ORDER], order[MAX_ORDER];
    unsigned n = 0, k = 0, i;
    if (render_order(LAYER_ID, ids, MAX_ORDER, &n) || n + 1 > MAX_ORDER)
        return -1;
    if (on && g_top_first)
        order[k++] = id;
    for (i = 0; i < n; ++i)
        if (ids[i] != id)
            order[k++] = ids[i];
    if (on && !g_top_first)
        order[k++] = id;
    return set_order(LAYER_ID, order, k);
}

int display_bar_place(uint32_t id, int x, int y, int w, int h)
{
    char s[16], xs[16], ys[16], ws[16], hs[16];
    hex(s, sizeof(s), id);
    snprintf(xs, sizeof(xs), "%d", x);
    snprintf(ys, sizeof(ys), "%d", y);
    snprintf(ws, sizeof(ws), "%d", w);
    snprintf(hs, sizeof(hs), "%d", h);
    lmc(0, 0, "set", "surface", s, "source", "region", "0", "0", ws, hs);
    lmc(0, 0, "set", "surface", s, "destination", "region", xs, ys, ws, hs);
    if (bar_order(id, 1))
        return -1;
    return lmc(0, 0, "set", "surface", s, "visibility", "1", 0, 0, 0, 0);
}

void display_bar_remove(uint32_t id)
{
    char s[16];
    hex(s, sizeof(s), id);
    lmc(0, 0, "set", "surface", s, "visibility", "0", 0, 0, 0, 0);
    bar_order(id, 0);
}

/* ---- the libraries ---- */

static void* sym(void* lib, const char* name, int* missing)
{
    void* p = dlsym(lib, name);
    if (!p) {
        say("display: %s missing", name);
        *missing = 1;
    }
    return p;
}

static int load(void)
{
    static const char* xsv_names[] = {"libxsvideo.so.4", "/usr/lib/libxsvideo.so.4", "libxsvideo.so"};
    void *xsv = 0, *drm, *omap;
    int missing = 0;
    unsigned i;
    for (i = 0; i < sizeof(xsv_names) / sizeof(xsv_names[0]) && !xsv; ++i)
        xsv = dlopen(xsv_names[i], RTLD_NOW);
    drm = dlopen("libdrm.so.2", RTLD_NOW);
    omap = dlopen("libdrm_omap.so.1", RTLD_NOW);
    if (!xsv || !drm || !omap) {
        say("display: libraries: libxsvideo %s, libdrm %s, libdrm_omap %s (%s)", xsv ? "ok" : "missing",
            drm ? "ok" : "missing", omap ? "ok" : "missing", dlerror());
        return -1;
    }
    X.open = (xsv_open_t)sym(xsv, "xsv_open", &missing);
    X.close = (xsv_close_t)sym(xsv, "xsv_close", &missing);
    X.configure = (xsv_configure_stream_t)sym(xsv, "xsv_configure_stream", &missing);
    X.output = (xsv_dim_t)sym(xsv, "xsv_set_output_dimension", &missing);
    X.frame_events = (xsv_h_t)sym(xsv, "xsv_enable_frame_events", &missing);
    X.update = (xsv_h_t)sym(xsv, "xsv_update", &missing);
    X.start = (xsv_h_t)sym(xsv, "xsv_start", &missing);
    X.stop = (xsv_h_t)sym(xsv, "xsv_stop", &missing);
    X.decode = (xsv_decode_t)sym(xsv, "xsv_decode_video_frame", &missing);
    X.queue_fd = (xsv_h_t)sym(xsv, "xsv_get_event_queue_fd", &missing);
    X.receive = (xsv_receive_t)sym(xsv, "xsv_receive_event", &missing);
    X.drm_open = (drm_open_t)sym(drm, "drmOpen", &missing);
    X.drm_close = (drm_close_t)sym(drm, "drmClose", &missing);
    X.dev_new = (omap_device_new_t)sym(omap, "omap_device_new", &missing);
    X.dev_del = (omap_device_del_t)sym(omap, "omap_device_del", &missing);
    X.bo_new = (omap_bo_new_t)sym(omap, "omap_bo_new", &missing);
    X.bo_del = (omap_bo_del_t)sym(omap, "omap_bo_del", &missing);
    X.bo_dmabuf = (omap_bo_dmabuf_t)sym(omap, "omap_bo_dmabuf", &missing);
    X.bo_map = (omap_bo_map_t)sym(omap, "omap_bo_map", &missing);
    return missing ? -1 : 0;
}

/* ---- decoder events: which dma-buf is free again ---- */

static void* events(void* arg)
{
    int fd = X.queue_fd(g_h);
    (void)arg;
    say("display: decoder event queue fd %d", fd);
    while (!g_events_stop) {
        int ev[5] = {0, 0, 0, 0, 0};
        if (fd >= 0) {
            struct pollfd p = {fd, POLLIN, 0};
            if (poll(&p, 1, 200) <= 0)
                continue;
        } else
            sleep_ms(20);
        if (X.receive(g_h, ev, 0) < 0)
            continue;
        if (ev[0] == 9) {   /* the dma-buf in ev[1] is free */
            unsigned i;
            pthread_mutex_lock(&g_m);
            for (i = 0; i < BUFS; ++i)
                if (g_buf[i].fd == ev[1] && g_buf[i].busy) {
                    g_buf[i].busy = 0;
                    ++g_done;
                }
            pthread_mutex_unlock(&g_m);
        } else if (ev[0] == 1)
            say("display: decoder playing");
        else if (ev[0] == 5 || ev[0] == 6 || ev[0] == 7) {
            say("display: decoder event %d (%s), code %d", ev[0],
                ev[0] == 5 ? "error" : ev[0] == 6 ? "watchdog" : "aborted", ev[1]);
            if (ev[0] == 7)   /* XSV_EVENT_ABORTED: seen with the reversing camera, on the same hardware */
                g_aborted = 1;
        }
        else if (ev[0] == 2)
            say("display: decoder stopped");
    }
    return 0;
}

/* ---- open / frames / close ---- */

static void release(void)
{
    unsigned i;
    for (i = 0; i < BUFS; ++i) {
        if (g_buf[i].bo)
            X.bo_del(g_buf[i].bo);
        if (g_buf[i].fd >= 0)
            close(g_buf[i].fd);
        g_buf[i].bo = 0;
        g_buf[i].fd = -1;
        g_buf[i].map = 0;
        g_buf[i].busy = 0;
    }
    if (g_dev)
        X.dev_del(g_dev);
    g_dev = 0;
    if (g_drm >= 0)
        X.drm_close(g_drm);
    g_drm = -1;
}

/* our surface out of the layer's list, the others kept in their order */
static void detach(void)
{
    uint32_t ids[MAX_ORDER], keep[MAX_ORDER];
    unsigned n = 0, k = 0, i;
    char s[16];
    hex(s, sizeof(s), SURFACE_ID);
    if (g_shown) {
        lmc(0, 0, "set", "surface", s, "visibility", "0", 0, 0, 0, 0);
        g_shown = 0;
    }
    if (!g_attached)
        return;
    g_attached = 0;
    if (render_order(LAYER_ID, ids, MAX_ORDER, &n))
        return;
    for (i = 0; i < n; ++i)
        if (ids[i] != SURFACE_ID)
            keep[k++] = ids[i];
    if (k != n)
        set_order(LAYER_ID, keep, k);
}

void display_close(void)
{
    pthread_mutex_lock(&g_m);
    if (!g_on) {
        pthread_mutex_unlock(&g_m);
        return;
    }
    g_on = 0;
    pthread_mutex_unlock(&g_m);
    detach();
    if (g_h) {
        X.stop(g_h);
        g_events_stop = 1;
        if (g_events_on)
            pthread_join(g_events, 0);
        g_events_on = 0;
        X.close(g_h);
        g_h = 0;
    }
    release();
    say("display: closed (%llu pictures sent, %llu given back, %llu dropped, %llu buffers taken back by age)", g_sent,
        g_done, g_dropped, g_reused);
}

/* The screen's size, read only: 800x480 (6.5 inch), 1280x480 (8.8), 1440x540 (10.25) on the EntryNav2 units; the
 * stream offered to the iPhone is made the same, else the picture is stretched (8.8 inch screen, 2026-12-14) */
int display_screen_size(unsigned* w, unsigned* h)
{
    char out[4096], l[16];
    const char* d;
    const char* pw;
    const char* ph;
    setenv("XDG_RUNTIME_DIR", "/run/system/0", 0);
    setenv("WAYLAND_DISPLAY", "wayland-0", 0);
    if (find_lmc())
        return -1;
    hex(l, sizeof(l), LAYER_ID);
    if (lmc(out, sizeof(out), "get", "layer", l, 0, 0, 0, 0, 0, 0)) {
        say("display: screen size: get layer 0x%08x failed: %.300s", LAYER_ID, out);
        return -1;
    }
    d = strstr(out, "destination region:");
    pw = d ? strstr(d, "w=") : 0;
    ph = d ? strstr(d, "h=") : 0;
    if (!pw || !ph || atoi(pw + 2) < 320 || atoi(pw + 2) > 1920 || atoi(ph + 2) < 240 || atoi(ph + 2) > 1080) {
        say("display: screen size not read from layer 0x%08x:\n%s", LAYER_ID, out);
        return -1;
    }
    *w = (unsigned)atoi(pw + 2);
    *h = (unsigned)atoi(ph + 2);
    return 0;
}

int display_open(unsigned w, unsigned h)
{
    static int registered;
    uint32_t ids[MAX_ORDER], order[MAX_ORDER];
    unsigned n = 0, i, k;
    char s[16], ws[16], hs[16], sw[16], sh[16];
    if (g_on)
        return 0;
    say("display: opening (%ux%u stream onto the head unit's screen)", w, h);
    /* the Wayland session of the HMI: libxsvideo connects to it, LayerManagerControl too (without these it answers
     * "XDG_RUNTIME_DIR not set in the environment", bench 2026-12-08); values already set are kept */
    setenv("XDG_RUNTIME_DIR", "/run/system/0", 0);
    setenv("WAYLAND_DISPLAY", "wayland-0", 0);
    if (find_lmc() || load())
        return -1;
    read_flip();
    g_screen_w = w;
    g_screen_h = h;
    if (layer_visible(LAYER_ID, &g_screen_w, &g_screen_h))
        return -1;
    if (render_order(LAYER_ID, ids, MAX_ORDER, &n)) {
        say("display: render order of layer 0x%08x not readable: nothing changed", LAYER_ID);
        return -1;
    }
    for (i = 0; i < n; ++i)
        if (ids[i] == SURFACE_ID) {
            say("display: surface 0x%08x is already on the layer: nothing changed", SURFACE_ID);
            return -1;
        }
    if (surface_exists(SURFACE_ID)) {
        say("display: surface id 0x%08x is taken: nothing changed", SURFACE_ID);
        return -1;
    }
    say("display: layer 0x%08x %ux%u, %u surface(s) on it", LAYER_ID, g_screen_w, g_screen_h, n);
    for (i = 0; i < BUFS; ++i)
        g_buf[i].fd = -1;
    g_drm = X.drm_open("omapdrm", 0);
    g_dev = g_drm >= 0 ? X.dev_new(g_drm) : 0;
    if (!g_dev) {
        say("display: omapdrm not opened (%s)", strerror(errno));
        release();
        return -1;
    }
    for (i = 0; i < BUFS; ++i) {
        g_buf[i].bo = X.bo_new(g_dev, BUF_SIZE, 2);
        g_buf[i].fd = g_buf[i].bo ? X.bo_dmabuf(g_buf[i].bo) : -1;
        g_buf[i].map = g_buf[i].bo ? (unsigned char*)X.bo_map(g_buf[i].bo) : 0;
        if (!g_buf[i].bo || g_buf[i].fd < 0 || !g_buf[i].map) {
            say("display: dma-buf %u not made", i);
            release();
            return -1;
        }
    }
    g_h = X.open(1, SURFACE_ID, "entry-carplay");
    if (!g_h) {
        say("display: xsv_open(1, 0x%08x) failed", SURFACE_ID);
        release();
        return -1;
    }
    if (X.configure(g_h, w, h, 30.0f) || X.output(g_h, w, h) || X.frame_events(g_h) || X.update(g_h) || X.start(g_h)) {
        say("display: the decoder did not take the stream settings");
        X.close(g_h);
        g_h = 0;
        release();
        return -1;
    }
    g_events_stop = 0;
    g_aborted = 0;
    g_events_on = !pthread_create(&g_events, 0, events, 0);
    g_on = 1;
    g_have_key = 0;
    g_sent = g_dropped = g_done = g_reused = 0;
    if (!registered) {
        atexit(display_close);
        registered = 1;
    }
    /* the decoder makes the surface: wait for it, then put it on the layer, hidden until the first picture */
    for (i = 0; i < 30 && !surface_exists(SURFACE_ID); ++i)
        sleep_ms(100);
    if (!surface_exists(SURFACE_ID)) {
        say("display: the decoder's surface 0x%08x did not appear", SURFACE_ID);
        display_close();
        return -1;
    }
    hex(s, sizeof(s), SURFACE_ID);
    snprintf(ws, sizeof(ws), "%u", w);
    snprintf(hs, sizeof(hs), "%u", h);
    snprintf(sw, sizeof(sw), "%u", g_screen_w);
    snprintf(sh, sizeof(sh), "%u", g_screen_h);
    lmc(0, 0, "set", "surface", s, "source", "region", "0", "0", ws, hs);
    if (g_opt.margin_x > 0 && g_opt.width > 0 &&
        (unsigned)g_opt.margin_x + (unsigned)g_opt.width <= g_screen_w) {   /* MINI: inside the round bezel */
        char mx[16];
        snprintf(mx, sizeof(mx), "%d", g_opt.margin_x);
        snprintf(sw, sizeof(sw), "%d", g_opt.width);
        lmc(0, 0, "set", "surface", s, "destination", "region", mx, "0", sw, sh);
    } else
        lmc(0, 0, "set", "surface", s, "destination", "region", "0", "0", sw, sh);
    /* the list is read again right before the change: our surface on top, the others as they were */
    if (render_order(LAYER_ID, ids, MAX_ORDER, &n) || n + 1 > MAX_ORDER) {
        display_close();
        return -1;
    }
    k = 0;
    if (g_top_first)
        order[k++] = SURFACE_ID;
    for (i = 0; i < n; ++i)
        order[k++] = ids[i];
    if (!g_top_first)
        order[k++] = SURFACE_ID;
    g_attached = 1;
    if (set_order(LAYER_ID, order, k) || render_order(LAYER_ID, ids, MAX_ORDER, &n)) {
        say("display: render order not set: our surface is not shown");
        display_close();
        return -1;
    }
    for (i = 0; i < n && ids[i] != SURFACE_ID; ++i) {
    }
    if (i == n) {
        say("display: our surface is not in the layer's list after the change: not shown");
        display_close();
        return -1;
    }
    say("display: on the layer (%u surfaces), waiting for the first key frame", n);
    return 0;
}

/* one access unit (Annex B); params (SPS/PPS) go before a key frame */
void display_au(const unsigned char* params, unsigned pn, const unsigned char* au, unsigned an, int key)
{
    int b = -1;
    unsigned i, n = (key ? pn : 0) + an;
    long long until = ms_now() + 100;
    if (!g_on || !g_h)
        return;
    if (!g_have_key && !key) {
        ++g_dropped;
        return;
    }
    if (n == 0 || n > BUF_SIZE) {
        ++g_dropped;
        return;
    }
    while (b < 0) {
        pthread_mutex_lock(&g_m);
        for (i = 0; i < BUFS && b < 0; ++i)
            if (!g_buf[i].busy)
                b = (int)i;
        if (b >= 0)
            g_buf[b].busy = 1;
        pthread_mutex_unlock(&g_m);
        if (b >= 0)
            break;
        if (ms_now() > until) {
            /* no buffer came back in 100 ms: the oldest one handed over is taken again (the decoder has long
             * consumed it at 30 pictures/s; if the event that says so is not the one expected, the picture still
             * goes on instead of stopping after 8 frames) */
            unsigned long long oldest = ~0ULL;
            pthread_mutex_lock(&g_m);
            for (i = 0; i < BUFS; ++i)
                if (g_buf[i].seq < oldest) {
                    oldest = g_buf[i].seq;
                    b = (int)i;
                }
            g_buf[b].busy = 1;
            pthread_mutex_unlock(&g_m);
            if (!(g_reused++ % 100))
                say("display: no buffer given back in 100 ms: the oldest is used again (%llu times)", g_reused);
            break;
        }
        sleep_ms(2);
    }
    if (key && pn)
        memcpy(g_buf[b].map, params, pn);
    memcpy(g_buf[b].map + (key ? pn : 0), au, an);
    if (X.decode(g_h, g_buf[b].fd, n)) {
        pthread_mutex_lock(&g_m);
        g_buf[b].busy = 0;
        pthread_mutex_unlock(&g_m);
        if (!(g_dropped++ % 30))
            say("display: the decoder refused a picture of %u bytes", n);
        return;
    }
    g_buf[b].seq = ++g_sent;
    if (key)
        g_have_key = 1;
    if (!g_shown && g_have_key) {
        char s[16];
        hex(s, sizeof(s), SURFACE_ID);
        g_shown = !lmc(0, 0, "set", "surface", s, "visibility", "1", 0, 0, 0, 0);
        say("display: %s", g_shown ? "the picture is on the screen" : "visibility not set");
    }
}

/* ---- --show FILE: a recorded H.264 stream on the screen, without the iPhone ---- */

/* next start code at or after i: its position, the length of the code in *sc (3 or 4); n when none */
static unsigned next_start(const unsigned char* d, unsigned n, unsigned i, unsigned* sc)
{
    for (; i + 3 < n; ++i)
        if (d[i] == 0 && d[i + 1] == 0) {
            if (d[i + 2] == 1) {
                *sc = 3;
                return i;
            }
            if (d[i + 2] == 0 && d[i + 3] == 1) {
                *sc = 4;
                return i;
            }
        }
    *sc = 0;
    return n;
}

/* Annex B file (an access unit delimiter between pictures, as --dump and the test clip have) on the screen at 30
 * pictures/s, looped until seconds have passed. 0: shown. */
int display_file(const char* path, unsigned w, unsigned h, int seconds)
{
    FILE* f = fopen(path, "rb");
    unsigned char* d;
    long size;
    unsigned n, i, sc, start, aus = 0, keys = 0, loops = 0;
    long long t0, next;
    if (!f) {
        say("display: %s: %s", path, strerror(errno));
        return -1;
    }
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size <= 0 || size > 64L * 1024 * 1024 || !(d = (unsigned char*)malloc((size_t)size))) {
        fclose(f);
        say("display: %s: size %ld not usable", path, size);
        return -1;
    }
    n = (unsigned)fread(d, 1, (size_t)size, f);
    fclose(f);
    if (display_open(w, h)) {
        free(d);
        return -1;
    }
    say("display: showing %s (%u bytes) for %d s", path, n, seconds);
    t0 = ms_now();
    next = t0;
    while (!g_stop && ms_now() - t0 < seconds * 1000LL) {
        /* one pass over the file: access units cut at each delimiter (NAL type 9) */
        start = next_start(d, n, 0, &sc);
        while (start < n && !g_stop && ms_now() - t0 < seconds * 1000LL) {
            unsigned end = start, key = 0;
            /* the access unit runs from this delimiter to the next one */
            i = start;
            for (;;) {
                unsigned nal = i + sc;
                unsigned s2;
                unsigned j = next_start(d, n, nal, &s2);
                const unsigned type = nal < n ? d[nal] & 0x1f : 0;
                if (type == 5)
                    key = 1;
                end = j;
                if (j >= n)
                    break;
                if ((d[j + s2] & 0x1f) == 9)
                    break;
                i = j;
                sc = s2;
            }
            while (ms_now() < next)
                sleep_ms(2);
            next += 33;
            display_au(0, 0, d + start, end - start, (int)key);
            ++aus;
            keys += key;
            start = end;
            next_start(d, n, start, &sc);
        }
        ++loops;
    }
    say("display: %u pictures (%u key) shown in %u pass(es) of the file", aus, keys, loops);
    free(d);
    display_close();
    return 0;
}

/* ---- the picture through a process of its own (--display in a session) ----
 * In the session process, xsv_open failed (bench 2026-12-08, 0.0.9: "xsv_open(1, 0x7ec00001) failed" after 0.5 s,
 * CarPlay's stream arriving well), while the same code in a process of its own (--show) works every time. So the
 * session starts this program again with --show-pipe: a clean process (only stdin, stdout and stderr, signals as at
 * start) that opens the screen and shows each access unit it reads from its standard input. The session writes
 * "CPAU", the parameter sets' length, the access unit's length, the key flag (each 4 bytes, little endian), then the
 * parameter sets and the access unit. A dead helper only means no picture: the session goes on. */

static int g_pipe = -1;
static pid_t g_child = -1;

static int write_all(int fd, const unsigned char* p, size_t n)
{
    while (n) {
        const ssize_t w = write(fd, p, n);
        if (w < 0 && errno == EINTR)
            continue;
        if (w <= 0)
            return -1;
        p += w;
        n -= (size_t)w;
    }
    return 0;
}

/* stops too when the program is asked to end (SIGTERM restarts read(): poll first, 200 ms at a time) */
static int read_all(int fd, unsigned char* p, size_t n)
{
    while (n) {
        struct pollfd pf;
        ssize_t r;
        pf.fd = fd;
        pf.events = POLLIN;
        pf.revents = 0;
        if (g_stop || g_aborted)
            return -1;
        if (poll(&pf, 1, 200) <= 0)
            continue;
        r = read(fd, p, n);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            return -1;
        p += r;
        n -= (size_t)r;
    }
    return 0;
}

static void put32le_(unsigned char* p, uint32_t v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
}

static uint32_t get32le_(const unsigned char* p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

int display_child_open(unsigned w, unsigned h)
{
    int fds[2];
    char ws[16], hs[16], ls[16], exe[512];
    ssize_t en;
    if (g_pipe >= 0)
        return 0;
    en = readlink("/proc/self/exe", exe, sizeof(exe) - 1);   /* this program's own file, for the helper */
    if (en <= 0)
        return -1;
    exe[en] = 0;
    if (pipe(fds))
        return -1;
    snprintf(ws, sizeof(ws), "%u", w);
    snprintf(hs, sizeof(hs), "%u", h);
    snprintf(ls, sizeof(ls), "%d", g_opt.margin_x > 0 ? g_opt.margin_x : 0);   /* MINI: the picture's left edge */
    g_child = fork();
    if (g_child < 0) {
        close(fds[0]);
        close(fds[1]);
        return -1;
    }
    if (g_child == 0) {
        sigset_t none;
        int fd;
        dup2(fds[0], 0);
        for (fd = 3; fd < 1024; ++fd)
            close(fd);
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, 0);
        signal(SIGPIPE, SIG_DFL);
        signal(SIGTERM, SIG_DFL);
        signal(SIGINT, SIG_DFL);
        execl(exe, "entry_carplay", "--show-pipe", "--width", ws, "--height", hs, "--left", ls, (char*)0);
        _exit(127);
    }
    close(fds[0]);
    g_pipe = fds[1];
    fcntl(g_pipe, F_SETFD, FD_CLOEXEC);
    say("display: helper process %d started for the picture", (int)g_child);
    return 0;
}

void display_child_au(const unsigned char* params, unsigned pn, const unsigned char* au, unsigned an, int key)
{
    unsigned char head[16];
    if (g_pipe < 0)
        return;
    memcpy(head, "CPAU", 4);
    put32le_(head + 4, pn);
    put32le_(head + 8, an);
    put32le_(head + 12, (uint32_t)(key != 0));
    if (write_all(g_pipe, head, sizeof(head)) || (pn && write_all(g_pipe, params, pn)) || write_all(g_pipe, au, an)) {
        say("display: the helper process does not take pictures any more (%s): no picture", strerror(errno));
        close(g_pipe);
        g_pipe = -1;
    }
}

void display_child_close(void)
{
    int i, st = 0;
    if (g_pipe >= 0) {
        close(g_pipe);   /* end of the stream: the helper closes the screen and ends */
        g_pipe = -1;
    }
    if (g_child <= 0)
        return;
    for (i = 0; i < 100; ++i) {   /* 5 s */
        if (waitpid(g_child, &st, WNOHANG) == g_child) {
            g_child = -1;
            return;
        }
        usleep(50000);
    }
    kill(g_child, SIGTERM);
    waitpid(g_child, &st, 0);
    say("display: the helper process had to be stopped");
    g_child = -1;
}

int display_pipe(unsigned w, unsigned h)
{
    static unsigned char params[4096];
    unsigned char head[16];
    unsigned char* au = 0;
    unsigned cap = 0;
    unsigned long long n = 0;
    if (display_open(w, h))
        return -1;
    while (!g_stop) {
        uint32_t pn, an;
        if (read_all(0, head, sizeof(head)) || memcmp(head, "CPAU", 4))
            break;
        pn = get32le_(head + 4);
        an = get32le_(head + 8);
        if (pn > sizeof(params) || an > (8u << 20))
            break;
        if (an > cap) {
            unsigned char* b = (unsigned char*)realloc(au, an);
            if (!b)
                break;
            au = b;
            cap = an;
        }
        if ((pn && read_all(0, params, pn)) || read_all(0, au, an))
            break;
        display_au(params, pn, au, an, (int)get32le_(head + 12));
        ++n;
    }
    free(au);
    say("display: helper: %llu pictures read, stream ended", n);
    display_close();
    return g_aborted ? GAVE_UP : 0;
}

/* 1, once: the helper ended because its decoder gave up (a new one can be started) */
int display_child_gave_up(void)
{
    int st = 0;
    if (g_child <= 0 || waitpid(g_child, &st, WNOHANG) != g_child)
        return 0;
    g_child = -1;
    if (g_pipe >= 0) {
        close(g_pipe);
        g_pipe = -1;
    }
    return WIFEXITED(st) && WEXITSTATUS(st) == GAVE_UP;
}
