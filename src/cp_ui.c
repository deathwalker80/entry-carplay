/*
 * entry_carplay - wired CarPlay for the EntryNav2 (EntryEvo)
 * Copyright (C) 2026 DeathWalkeR
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * --ui DIR: what the iDrive plugin "Apple CarPlay" (Media menu, a separate program) and this program share, files only:
 *   DIR/state    one word, written whole (rename): starting, shown (CarPlay's picture on the screen), hidden (the head
 *                unit's own screen on top: the car icon); the supervisor writes idle when no session runs
 *   DIR/control  a FIFO the plugin writes into (opened by it without waiting): "show" puts CarPlay back on the screen;
 *                "stop" (the menu's "Stop Apple CarPlay") writes DIR/stopped and ends the session as SIGTERM does: the
 *                supervisor gives the iPhone back to the unit and starts no session while DIR/stopped is there (it takes
 *                it away when the iPhone is unplugged; the plugin takes it away for "Open Apple CarPlay");
 *                "reverse" (driving.gear R) CarPlay's picture, touches and controller off for iDrive's camera / PDC, the
 *                iPhone not told (its sound and stream go on); "drive" (out of R) CarPlay back, if reverse hid it
 * Nothing here waits for the plugin; the plugin never waits for this program.
 */
#include "cp.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char g_dir[128];
static char g_last[16];
static int g_fd = -1;
static volatile int g_run;
static pthread_t g_thread;
static int g_thread_on;
static pthread_mutex_t g_m = PTHREAD_MUTEX_INITIALIZER;
static int g_reverse_hid;   /* reverse took CarPlay off the screen: "drive" brings it back */

void ui_state(const char* word)
{
    char path[160], tmp[168];
    FILE* f;
    if (!g_dir[0])
        return;
    pthread_mutex_lock(&g_m);
    if (!strcmp(word, g_last)) {
        pthread_mutex_unlock(&g_m);
        return;
    }
    snprintf(path, sizeof(path), "%s/state", g_dir);
    snprintf(tmp, sizeof(tmp), "%s/state.new", g_dir);
    f = fopen(tmp, "w");
    if (f) {
        fprintf(f, "%s\n", word);
        fclose(f);
        if (!rename(tmp, path)) {
            snprintf(g_last, sizeof(g_last), "%s", word);
            say("ui: state %s", word);
        }
    }
    pthread_mutex_unlock(&g_m);
}

static void* control_thread(void* arg)
{
    char line[64];
    size_t have = 0;
    (void)arg;
    while (g_run && !g_stop) {
        struct pollfd pf;
        int rc;
        ssize_t n;
        pf.fd = g_fd;
        pf.events = POLLIN;
        pf.revents = 0;
        rc = poll(&pf, 1, 200);
        if (rc <= 0 || !(pf.revents & POLLIN))
            continue;
        n = read(g_fd, line + have, sizeof(line) - 1 - have);
        if (n <= 0)
            continue;
        have += (size_t)n;
        line[have] = 0;
        for (;;) {
            char* nl = strchr(line, '\n');
            if (!nl)
                break;
            *nl = 0;
            if (!strcmp(line, "show")) {
                say("ui: the iDrive menu asks for CarPlay");
                airplay_screen_back();
            } else if (!strcmp(line, "stop")) {
                char path[160];
                FILE* f;
                snprintf(path, sizeof(path), "%s/stopped", g_dir);
                f = fopen(path, "w");
                if (f) {
                    fputs("menu\n", f);
                    fclose(f);
                }
                say("ui: the iDrive menu stops CarPlay (%s %s): the session ends", path, f ? "written" : "NOT written");
                g_stop = 1;
            } else if (!strcmp(line, "reverse")) {
                g_reverse_hid = !screen_hidden();
                say("ui: reverse gear: %s", g_reverse_hid ? "CarPlay hidden for the camera" : "CarPlay already hidden");
                if (g_reverse_hid)
                    screen_hide();
            } else if (!strcmp(line, "drive")) {
                say("ui: out of reverse: %s", g_reverse_hid ? "CarPlay shown again" : "CarPlay stays as it is");
                if (g_reverse_hid)
                    screen_show();
                g_reverse_hid = 0;
            } else if (line[0])
                say("ui: unknown command ignored");
            have -= (size_t)(nl + 1 - line);
            memmove(line, nl + 1, have + 1);
        }
        if (have >= sizeof(line) - 1)   /* a line too long: dropped */
            have = 0;
    }
    return 0;
}

int ui_start(const char* dir)
{
    char path[160];
    snprintf(g_dir, sizeof(g_dir), "%s", dir);
    mkdir(dir, 0755);
    snprintf(path, sizeof(path), "%s/control", dir);
    if (mkfifo(path, 0622) && errno != EEXIST) {
        say("ui: %s: %s", path, strerror(errno));
        return -1;
    }
    /* read and write: the FIFO never reads as ended between two commands of the plugin */
    g_fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (g_fd < 0) {
        say("ui: %s: %s", path, strerror(errno));
        return -1;
    }
    g_run = 1;
    g_thread_on = !pthread_create(&g_thread, 0, control_thread, 0);
    say("ui: %s (state and control of the iDrive menu)", dir);
    return 0;
}

void ui_stop(void)
{
    g_run = 0;
    if (g_thread_on)
        pthread_join(g_thread, 0);
    g_thread_on = 0;
    if (g_fd >= 0)
        close(g_fd);
    g_fd = -1;
}
