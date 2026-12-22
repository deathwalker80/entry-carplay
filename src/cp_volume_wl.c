/* entry_carplay: the volume bar on the screen (cp_volume.c draws it). A process of its own, as the picture's
 * (cp_display_evo.c): this program again with --volume-pipe, told on its standard input what to show; if it fails or
 * dies there is no bar, nothing else. It is a plain Wayland client with a shared memory buffer on an IVI surface of its
 * own, put on top of the HMI's layer with LayerManagerControl. The car's libwayland-client and libivi-application are
 * opened at run time; without them, no bar.
 * SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 DeathWalkeR */
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#include "cp.h"

#define BAR_SURFACE 0x7ec00003u
#define SHOW_MS 2500

/* what the session writes to the helper */
struct bar_cmd {
    unsigned char magic, show, pct, word, muted;
};
#define MAGIC 0xB4

/* ---- the session's side ---- */

static pthread_mutex_t g_m = PTHREAD_MUTEX_INITIALIZER;
static int g_pipe = -1, g_failed, g_w, g_h;
static pid_t g_child = -1;

/* the whole screen's size; 0 x 0: no bar */
void volume_bar_screen(int w, int h)
{
    pthread_mutex_lock(&g_m);
    g_w = w;
    g_h = h;
    g_failed = 0;
    pthread_mutex_unlock(&g_m);
}

static int spawn(void)
{
    int fds[2];
    char exe[512], ws[16], hs[16];
    const ssize_t n = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    if (n <= 0 || pipe(fds))
        return -1;
    exe[n] = 0;
    snprintf(ws, sizeof(ws), "%d", g_w);
    snprintf(hs, sizeof(hs), "%d", g_h);
    signal(SIGPIPE, SIG_IGN);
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
        execl(exe, "entry_carplay", "--volume-pipe", "--width", ws, "--height", hs, (char*)0);
        _exit(127);
    }
    close(fds[0]);
    g_pipe = fds[1];
    fcntl(g_pipe, F_SETFD, FD_CLOEXEC);
    fcntl(g_pipe, F_SETFL, O_NONBLOCK);   /* never holds the car's messages */
    say("volume: helper process %d started for the bar", (int)g_child);
    return 0;
}

static void send_cmd(int show, int pct, int word, int muted)
{
    struct bar_cmd c = {MAGIC, (unsigned char)show, (unsigned char)pct, (unsigned char)word, (unsigned char)muted};
    if (g_pipe >= 0 && write(g_pipe, &c, sizeof(c)) < 0 && errno != EAGAIN) {
        say("volume: the helper process is gone (%s): no bar until the next session", strerror(errno));
        close(g_pipe);
        g_pipe = -1;
        g_failed = 1;
    }
}

void volume_bar_show(int pct, int word, int muted)
{
    pthread_mutex_lock(&g_m);
    if (g_w > 0 && g_h > 0 && !g_failed) {
        if (g_pipe < 0 && spawn())
            g_failed = 1;
        send_cmd(1, pct, word, muted);
    }
    pthread_mutex_unlock(&g_m);
}

/* CarPlay off the screen: iDrive shows its own */
void volume_bar_hide(void)
{
    pthread_mutex_lock(&g_m);
    send_cmd(0, 0, 0, 0);
    pthread_mutex_unlock(&g_m);
}

void volume_bar_close(void)
{
    int i, st;
    pthread_mutex_lock(&g_m);
    g_w = g_h = 0;
    if (g_pipe >= 0) {
        close(g_pipe);   /* end of the input: the helper takes its surface away and ends */
        g_pipe = -1;
    }
    if (g_child > 0) {
        for (i = 0; i < 40 && waitpid(g_child, &st, WNOHANG) != g_child; ++i)
            usleep(50000);
        if (i == 40) {
            kill(g_child, SIGKILL);
            waitpid(g_child, &st, 0);
        }
        g_child = -1;
    }
    pthread_mutex_unlock(&g_m);
}

/* ---- the helper: Wayland ---- */

/* request numbers of wayland.xml and ivi-application.xml */
enum { DISPLAY_GET_REGISTRY = 1, REGISTRY_BIND = 0, COMPOSITOR_CREATE_SURFACE = 0, SHM_CREATE_POOL = 0,
       POOL_CREATE_BUFFER = 0, SURFACE_ATTACH = 1, SURFACE_DAMAGE = 2, SURFACE_COMMIT = 6, IVI_SURFACE_CREATE = 0 };

struct wl_name {   /* the start of a wl_interface */
    const char* name;
};

static struct {
    void* (*connect)(const char*);
    void (*disconnect)(void*);
    int (*roundtrip)(void*);
    void (*marshal)(void*, uint32_t, ...);
    void* (*construct)(void*, uint32_t, const void*, ...);
    int (*listen)(void*, void (**)(void), void*);
    const void *registry, *compositor, *surface, *shm, *pool, *buffer, *ivi_app, *ivi_surface;
} W;

static void *g_display, *g_compositor, *g_shm, *g_ivi, *g_surface, *g_buffers[2];
static uint32_t* g_px;

static void global(void* data, void* reg, uint32_t name, const char* iface, uint32_t version)
{
    void** slot = 0;
    const void* want = 0;
    (void)data;
    (void)version;
    if (!strcmp(iface, "wl_compositor"))
        slot = &g_compositor, want = W.compositor;
    else if (!strcmp(iface, "wl_shm"))
        slot = &g_shm, want = W.shm;
    else if (!strcmp(iface, "ivi_application"))
        slot = &g_ivi, want = W.ivi_app;
    if (slot && !*slot)
        *slot = W.construct(reg, REGISTRY_BIND, want, name, ((const struct wl_name*)want)->name, 1u, (void*)0);
}

static void global_remove(void* data, void* reg, uint32_t name)
{
    (void)data;
    (void)reg;
    (void)name;
}

static int sym(void* lib, const char* name, void* out)
{
    void* p = lib ? dlsym(lib, name) : 0;
    memcpy(out, &p, sizeof(p));
    return p != 0;
}

static int load(void)
{
    void* wl = dlopen("libwayland-client.so.0", RTLD_NOW | RTLD_LOCAL);
    void* ivi = dlopen("libivi-application.so.0", RTLD_NOW | RTLD_LOCAL);
    int ok = wl && ivi;
    ok = ok && sym(wl, "wl_display_connect", &W.connect) && sym(wl, "wl_display_disconnect", &W.disconnect);
    ok = ok && sym(wl, "wl_display_roundtrip", &W.roundtrip) && sym(wl, "wl_proxy_marshal", &W.marshal);
    ok = ok && sym(wl, "wl_proxy_marshal_constructor", &W.construct) && sym(wl, "wl_proxy_add_listener", &W.listen);
    ok = ok && sym(wl, "wl_registry_interface", &W.registry) && sym(wl, "wl_compositor_interface", &W.compositor);
    ok = ok && sym(wl, "wl_surface_interface", &W.surface) && sym(wl, "wl_shm_interface", &W.shm);
    ok = ok && sym(wl, "wl_shm_pool_interface", &W.pool) && sym(wl, "wl_buffer_interface", &W.buffer);
    ok = ok && sym(ivi, "ivi_application_interface", &W.ivi_app) && sym(ivi, "ivi_surface_interface", &W.ivi_surface);
    return ok ? 0 : -1;
}

static int wayland_open(const struct volume_box* b)
{
    static void (*listener[2])(void) = {(void (*)(void))global, (void (*)(void))global_remove};
    const size_t one = (size_t)b->w * (size_t)b->h * 4, all = one * 2;
    char path[128];
    const char* dir = getenv("XDG_RUNTIME_DIR");
    void *reg, *pool;
    int fd, i;
    if (load()) {
        say("volume: libwayland-client or libivi-application not usable: no bar");
        return -1;
    }
    g_display = W.connect(0);
    if (!g_display) {
        say("volume: the compositor refused the connection: no bar");
        return -1;
    }
    reg = W.construct(g_display, DISPLAY_GET_REGISTRY, W.registry, (void*)0);
    if (!reg || W.listen(reg, listener, 0) || W.roundtrip(g_display) < 0 || !g_compositor || !g_shm || !g_ivi) {
        say("volume: the compositor lacks an interface: no bar");
        return -1;
    }
    snprintf(path, sizeof(path), "%s/entry-carplay-bar-XXXXXX", dir && *dir ? dir : "/tmp");
    fd = mkstemp(path);
    if (fd < 0) {
        say("volume: no shared memory (%s): no bar", strerror(errno));
        return -1;
    }
    unlink(path);
    /* the pages taken now: a full tmpfs fails here and not with SIGBUS while drawing */
    if (posix_fallocate(fd, 0, (off_t)all)
        || (g_px = (uint32_t*)mmap(0, all, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0)) == (uint32_t*)MAP_FAILED) {
        say("volume: no shared memory: no bar");
        close(fd);
        return -1;
    }
    pool = W.construct(g_shm, SHM_CREATE_POOL, W.pool, (void*)0, fd, (int32_t)all);
    close(fd);
    for (i = 0; pool && i < 2; ++i)
        g_buffers[i] = W.construct(pool, POOL_CREATE_BUFFER, W.buffer, (void*)0, (int32_t)(one * i), (int32_t)b->w,
                                   (int32_t)b->h, (int32_t)(b->w * 4), 0u /* ARGB8888 */);
    g_surface = W.construct(g_compositor, COMPOSITOR_CREATE_SURFACE, W.surface, (void*)0);
    if (!pool || !g_buffers[0] || !g_buffers[1] || !g_surface
        || !W.construct(g_ivi, IVI_SURFACE_CREATE, W.ivi_surface, BAR_SURFACE, g_surface, (void*)0)
        || W.roundtrip(g_display) < 0) {
        say("volume: the surface 0x%08x was not made: no bar", BAR_SURFACE);
        return -1;
    }
    return 0;
}

static int draw(const struct volume_box* b, const struct bar_cmd* c)
{
    static int next;
    volume_paint(g_px + (size_t)next * b->w * b->h, b, c->pct, c->word, c->muted);
    W.marshal(g_surface, SURFACE_ATTACH, g_buffers[next], 0, 0);
    W.marshal(g_surface, SURFACE_DAMAGE, 0, 0, b->w, b->h);
    W.marshal(g_surface, SURFACE_COMMIT);
    next ^= 1;
    return W.roundtrip(g_display) < 0 ? -1 : 0;
}

/* --volume-pipe: the commands from stdin until it ends */
int volume_bar_pipe(int w, int h)
{
    struct volume_box b;
    struct bar_cmd c;
    long long until = 0;
    int shown = 0;
    if (w < 320 || h < 240 || display_bar_ready(BAR_SURFACE))
        return -1;
    volume_layout(w, h, &b);
    if (wayland_open(&b))
        return -1;
    say("volume: bar %dx%d at %d,%d", b.w, b.h, b.x, b.y);
    while (!g_stop) {
        struct pollfd p = {0, POLLIN, 0};
        if (poll(&p, 1, 100) > 0) {
            if (read(0, &c, sizeof(c)) != (ssize_t)sizeof(c) || c.magic != MAGIC)
                break;
            if (c.show) {
                if (draw(&b, &c))
                    break;
                if (!shown)
                    shown = !display_bar_place(BAR_SURFACE, b.x, b.y, b.w, b.h);
                until = ms_now() + SHOW_MS;
            } else
                until = 0;
        }
        if (shown && ms_now() >= until) {
            display_bar_remove(BAR_SURFACE);
            shown = 0;
        }
    }
    if (shown)
        display_bar_remove(BAR_SURFACE);
    W.disconnect(g_display);
    return 0;
}
