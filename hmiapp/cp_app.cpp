// Copyright (c) 2026 DeathWalkeR
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// libEntryCarPlayDW.so: the "Apple CarPlay" row of iDrive's Media menu on the EntryNav2 (EntryEvo), for the wired
// CarPlay of deathwalker80/entry-carplay. Built on Jiraiya43's iDrive app framework of EntryNav2 Android Auto
// (hmiapp/bmw_framework.*, the creation of the app, its crash guard; PolyForm Noncommercial 1.0.0), with his way of
// keeping iDrive on an inert blank page while the phone's picture is on top.
//
// What it does, and nothing more:
//   - the entry button opens CarPlay when an iPhone is connected (a "show" to the service), else the app's menu;
//   - the menu, as Jiraiya43's: "Open Apple CarPlay" (or "Plug the iPhone in" without one; after a stop it lets the
//     service start CarPlay again), "Stop Apple CarPlay" (a "stop" to the service: the iPhone back to the unit until it
//     is unplugged), "Start automatically", "USB cable instead of wireless" (only in the menu of a unit whose CarPlay
//     says it can work wireless: none today), "Keep logs" (3 sessions, or the last one), "Copy logs to USB stick" (a
//     request the supervisor carries out), and the state (or the copy's result for a while);
//   - at its start, the brand as iDrive is coded (cp_coding.hpp, as Jiraiya43's Android Auto reads it): "mini" or "bmw"
//     in the service's oem file, for CarPlay's car icon; not read, the file is left as the installation wrote it;
//   - at its start, the screen's coding as iDrive has it (cp_coding.hpp: CID_DISPLAY_SIZE, CID_DISPLAY_RES, CID_DISP_AR,
//     a MINI series, CARPLAY_FULLSCREEN) in the service's screen-coding file: CarPlay's part of the screen and its mm
//     as the factory's CarPlay works them out; not read, the file is left as it is;
//   - while CarPlay is on the screen, iDrive is kept on the blank page (13), so that the controller, which the head
//     unit also gets, moves nothing under the picture; when CarPlay leaves the screen (its car icon), the menu again.
// Everything with the service goes through files (cp_contract.hpp), opened without waiting: iDrive's thread never
// waits for CarPlay. Every entry point catches everything: nothing thrown reaches HmiMain3D.
#include <cxxabi.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "app_log.hpp"
#include "bmw_framework.hpp"
#include "cp_coding.hpp"
#include "cp_contract.hpp"
#include "cp_ids.hpp"
#include "guard_file.hpp"
#include "mono_clock.hpp"

namespace entrycp {
namespace app {

namespace {

const unsigned kStatusPollMs = 1000;
const int kCrashGuardMax = 3;              // loads not followed by 30 s of running, within 15 minutes: app off
const long kCrashGuardWindowS = 15 * 60;
const long kLoadLivedAfterS = 30;
const long kStableAfterS = 120;

bmw::PluginApp* g_app = nullptr;
bmw::PluginApp* g_runApp = nullptr;
long g_initTime = 0;
bool g_lived = false, g_stable = false;
bool g_blankVisible = false;  // state 13 visible, as its handler last said
bool g_menuVisible = false;   // state 10 or 14 focused, as its handler last said
// The blank page under CarPlay is reached through our menu: its event (52) from any other iDrive screen does nothing
// (Lino's bench 15/12: never visible, iDrive's Media list kept the controller under CarPlay; oguzkarcan's app goes
// through its menu too). Wanted while our menu opens; the poll sends it once the menu has the focus.
bool g_holdWanted = false;
long g_holdAskedAt = 0;   // monoSeconds of the last menu opening for it
int g_holdTries = 0;
const long kHoldWaitS = 3;   // the menu not focused in 3 s: opened again
const int kHoldTriesMax = 3;
char g_lastState[16] = "";
unsigned g_entryText = 0, g_showText = 0, g_stateText = 0;
int g_startOnShown = -1, g_usbShown = -1, g_keepShown = -1;
long g_copyAskedAt = 0;   // monoSeconds of the last copy request (0: none)
long g_copyResultAt = 0;  // monoSeconds the result was first seen
unsigned g_copyText = 0;  // kTextCopy* while it is shown
const long kCopyWaitS = 60;     // no result in a minute: failed
const long kCopyShownS = 15;    // the result stays on the state row this long

const char* bootId() {
    static char id[kBootIdMax] = "";
    static bool read = false;
    if (!read) {
        read = true;
        FILE* f = fopen("/proc/sys/kernel/random/boot_id", "re");
        if (f) {
            if (fgets(id, sizeof(id), f)) {
                id[strcspn(id, "\n")] = '\0';
            }
            fclose(f);
        }
        if (!validBootId(id)) {
            id[0] = '\0';
        }
    }
    return id;
}

bool fileExists(const char* p) {
    struct stat st;
    return stat(p, &st) == 0;
}

// The service's state, one word (cp_contract.hpp); "idle" when there is none.
void readState(char* out, size_t cap) {
    snprintf(out, cap, "idle");
    int fd = open(contract::kState, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) {
        return;
    }
    char b[16];
    ssize_t n = read(fd, b, sizeof(b) - 1);
    close(fd);
    if (n <= 0) {
        return;
    }
    b[n] = '\0';
    b[strcspn(b, " \r\n")] = '\0';
    if (!strcmp(b, "starting") || !strcmp(b, "shown") || !strcmp(b, "hidden")) {
        snprintf(out, cap, "%s", b);
    }
}

bool connected(const char* state) {
    return !strcmp(state, "shown") || !strcmp(state, "hidden");
}

// A command ("show", "stop") to the service's FIFO, without waiting: false when no session reads it.
bool sendCommand(const char* cmd) {
    int fd = open(contract::kControl, O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        alog("%s: no CarPlay session to tell (%s, errno %d)", cmd, contract::kControl, errno);
        return false;
    }
    char line[16];
    const int n = snprintf(line, sizeof(line), "%s\n", cmd);
    ssize_t w = write(fd, line, static_cast<size_t>(n));
    close(fd);
    return w == n;
}

bool sendShow() {
    return sendCommand("show");
}

bool wirelessMenu() {
    return fileExists(contract::kWirelessAvailable);
}

// The copy's result, while it is to be shown: a kTextCopy* text, else 0.
unsigned copyText() {
    if (!g_copyAskedAt) {
        return 0;
    }
    const long now = monoSeconds();
    if (g_copyResultAt) {
        if (now - g_copyResultAt < kCopyShownS) {
            return g_copyText;
        }
        g_copyAskedAt = g_copyResultAt = 0;
        g_copyText = 0;
        return 0;
    }
    char b[16] = "";
    int fd = open(contract::kCopyResult, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd >= 0) {
        ssize_t n = read(fd, b, sizeof(b) - 1);
        b[n > 0 ? n : 0] = '\0';
        close(fd);
    }
    if (b[0]) {
        g_copyText = !strncmp(b, "ok", 2) ? kTextCopyOk : !strncmp(b, "nostick", 7) ? kTextCopyNoStick : kTextCopyError;
    } else if (now - g_copyAskedAt >= kCopyWaitS) {
        g_copyText = kTextCopyError;
    } else {
        return kTextCopying;
    }
    alog("copy of the logs: %s", b[0] ? b : "no result in time");
    g_copyResultAt = now;
    return g_copyText;
}

void writeSetting(const char* path, const char* content) {
    if (!content) {
        if (unlink(path) != 0 && errno != ENOENT) {
            alog("cannot remove %s (errno %d)", path, errno);
        }
        return;
    }
    mkdir(contract::kDataDir, 0755);
    char tmp[128];
    snprintf(tmp, sizeof(tmp), "%s.new", path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) {
        alog("cannot write %s (errno %d)", tmp, errno);
        return;
    }
    ssize_t w = write(fd, content, strlen(content));
    (void)w;
    fsync(fd);
    close(fd);
    rename(tmp, path);
}

// The brand as iDrive is coded, to the oem file the service reads at each session (CarPlay's car icon).
void writeBrand() {
    const int mini = idriveBrandMini();
    if (mini < 0) {
        alog("brand: not read, the oem file left as it is");
        return;
    }
    const char* want = mini ? "mini" : "bmw";
    char b[8] = "";
    int fd = open(contract::kOem, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        ssize_t n = read(fd, b, sizeof(b) - 1);
        b[n > 0 ? n : 0] = '\0';
        close(fd);
    }
    b[strcspn(b, "\r\n")] = '\0';
    if (strcmp(b, want)) {
        writeSetting(contract::kOem, mini ? "mini\n" : "bmw\n");
    }
    alog("brand: %s as iDrive is coded (oem file %s%s)", mini ? "MINI" : "BMW", b[0] ? b : "missing",
         strcmp(b, want) ? ", rewritten" : "");
}

// The screen's coding as iDrive has it, to the file the service reads at each session (CarPlay's part of the screen and
// its mm, as the factory's CarPlay). Not read: the file left as it is.
void writeScreenCoding() {
    char want[64];
    if (!idriveScreenCoding(want, sizeof(want))) {
        alog("screen coding: not read, the screen-coding file left as it is");
        return;
    }
    char b[64] = "";
    int fd = open(contract::kScreenCoding, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        ssize_t n = read(fd, b, sizeof(b) - 1);
        b[n > 0 ? n : 0] = '\0';
        close(fd);
    }
    b[strcspn(b, "\r\n")] = '\0';
    const bool same = !strcmp(b, want);
    if (!same) {
        char line[72];
        snprintf(line, sizeof(line), "%s\n", want);
        writeSetting(contract::kScreenCoding, line);
    }
    alog("screen coding: %s (file %s%s)", want, b[0] ? b : "missing", same ? "" : ", rewritten");
}

// The menu's rows as they are now.
void showMenu(bmw::PluginApp* app, const char* state) {
    const int startOn = fileExists(contract::kOff) ? 0 : 1;
    if (startOn != g_startOnShown) {
        app->updateModel(kStartOnModel, startOn != 0);
        g_startOnShown = startOn;
    }
    const int usb = fileExists(contract::kWireless) ? 0 : 1;
    if (usb != g_usbShown) {
        app->updateModel(kUsbCableModel, usb != 0);
        g_usbShown = usb;
    }
    const int keep = fileExists(contract::kLogsOne) ? 0 : 1;
    if (keep != g_keepShown) {
        app->updateModel(kKeepLogsModel, keep != 0);
        g_keepShown = keep;
    }
    const bool stopped = fileExists(contract::kStopped);
    const unsigned show = connected(state) || stopped ? kTextOpen : kTextPlugIn;
    if (show != g_showText) {
        bmw::TextID t(show);
        app->updateModel(kOpenRowModel, t);
        g_showText = show;
    }
    const unsigned copy = copyText();
    const unsigned st = copy                         ? copy
                        : !startOn                   ? kTextStateOff
                        : stopped                    ? kTextStateStopped
                        : connected(state)           ? kTextStateConnected
                        : !strcmp(state, "starting") ? kTextStateStarting
                                                     : kTextStateIdle;
    if (st != g_stateText) {
        bmw::TextID t(st);
        app->updateModel(kStateModel, t);
        g_stateText = st;
    }
    const unsigned entry = connected(state) ? kTextEntryConnected : kTextEntry;
    if (entry != g_entryText) {
        bmw::TextID t(entry);
        app->updateModel(kEntryTextModel, t);
        g_entryText = entry;
    }
}

void openMenu(bmw::PluginApp* app) {
    app->triggerEvent(wirelessMenu() ? kEvOpenMenuWireless : kEvOpenMenu);
}

// iDrive on the blank page under CarPlay's picture: straight from our menu, else our menu first (the poll goes on).
void holdUnderCarPlay(bmw::PluginApp* app, const char* why) {
    if (g_menuVisible) {
        g_holdWanted = false;
        app->triggerEvent(kEvHold);
        alog("hold: %s: blank page asked from our menu", why);
        return;
    }
    g_holdWanted = true;
    g_holdTries = 1;
    g_holdAskedAt = monoSeconds();
    openMenu(app);
    alog("hold: %s: our menu first, then the blank page", why);
}

// CarPlay on the screen: iDrive on the blank page under it.
void showCarPlay(bmw::PluginApp* app, const char* why) {
    const bool told = sendShow();
    alog("%s: CarPlay asked on the screen (%s)", why, told ? "told" : "no session");
    if (told) {
        holdUnderCarPlay(app, why);
    }
}

// ---- handlers (iDrive's thread) -------------------------------------------------------------------------------------
bool onEntry(void* self, const bmw::Parcel&) {
    try {
        if (!g_runApp || !self) {
            return true;
        }
        bmw::PluginApp* app = static_cast<bmw::PluginApp*>(self);
        char state[16];
        readState(state, sizeof(state));
        alog("entry: Apple CarPlay selected (%s): the menu", state);
        // always the menu, as oguzkarcan's and Jiraiya43's: with the iPhone in, "Open Apple CarPlay" shows it, and
        // "Stop Apple CarPlay" stays reachable (Lino's bench 15/12: the row went straight to CarPlay, no stop)
        openMenu(app);
    } catch (abi::__forced_unwind&) {
        throw;
    } catch (...) {
        alog("exception in onEntry");
    }
    return true;
}

bool onOpenRow(void* self, const bmw::Parcel&) {
    try {
        if (!g_runApp || !self) {
            return true;
        }
        char state[16];
        readState(state, sizeof(state));
        if (fileExists(contract::kStopped)) {
            // stopped from this menu: the service starts CarPlay again (the iPhone is still in), it comes on the screen
            writeSetting(contract::kStopped, nullptr);
            alog("open: the stop taken away, the service starts CarPlay again");
        } else if (connected(state)) {
            showCarPlay(static_cast<bmw::PluginApp*>(self), "menu");
        } else {
            alog("open: no iPhone connected (%s)", state);
        }
        showMenu(g_runApp, state);
    } catch (abi::__forced_unwind&) {
        throw;
    } catch (...) {
        alog("exception in onOpenRow");
    }
    return true;
}

bool onStopRow(void*, const bmw::Parcel&) {
    try {
        if (!g_runApp) {
            return true;
        }
        char state[16];
        readState(state, sizeof(state));
        const bool told = sendCommand("stop");
        alog("stop: %s (%s)", told ? "the session told to end" : "no session", state);
        showMenu(g_runApp, state);
    } catch (abi::__forced_unwind&) {
        throw;
    } catch (...) {
        alog("exception in onStopRow");
    }
    return true;
}

bool onCopyLogs(void*, const bmw::Parcel&) {
    try {
        if (!g_runApp) {
            return true;
        }
        if (g_copyAskedAt && !g_copyResultAt) {
            alog("copy of the logs: already asked");
            return true;
        }
        writeSetting(contract::kCopyResult, nullptr);
        writeSetting(contract::kCopyLogs, "copy\n");
        g_copyAskedAt = monoSeconds();
        g_copyResultAt = 0;
        g_copyText = 0;
        alog("copy of the logs: asked");
        char state[16];
        readState(state, sizeof(state));
        showMenu(g_runApp, state);
    } catch (abi::__forced_unwind&) {
        throw;
    } catch (...) {
        alog("exception in onCopyLogs");
    }
    return true;
}

bool onStartOnToggle(void*, const bmw::Parcel&) {
    try {
        if (!g_runApp) {
            return true;
        }
        const bool on = !fileExists(contract::kOff);
        writeSetting(contract::kOff, on ? "off\n" : nullptr);  // the service reads it at each iPhone
        alog("start with the iPhone: %s", on ? "off" : "on");
        char state[16];
        readState(state, sizeof(state));
        showMenu(g_runApp, state);
    } catch (abi::__forced_unwind&) {
        throw;
    } catch (...) {
        alog("exception in onStartOnToggle");
    }
    return true;
}

// A setting file present or not, flipped by a checkbox; the menu redrawn.
void flipSetting(const char* path, const char* what) {
    const bool present = fileExists(path);
    writeSetting(path, present ? nullptr : "1\n");
    alog("%s: %s", what, present ? "removed" : "written");
    char state[16];
    readState(state, sizeof(state));
    showMenu(g_runApp, state);
}

bool onUsbCableToggle(void*, const bmw::Parcel&) {
    try {
        if (g_runApp) {
            flipSetting(contract::kWireless, "wireless instead of the USB cable");  // read by a wireless CarPlay
        }
    } catch (abi::__forced_unwind&) {
        throw;
    } catch (...) {
        alog("exception in onUsbCableToggle");
    }
    return true;
}

bool onKeepLogsToggle(void*, const bmw::Parcel&) {
    try {
        if (g_runApp) {
            flipSetting(contract::kLogsOne, "only the last session's log");  // the supervisor, at each session's end
        }
    } catch (abi::__forced_unwind&) {
        throw;
    } catch (...) {
        alog("exception in onKeepLogsToggle");
    }
    return true;
}

bool onMenuFocus(void*, const bmw::Parcel& p) {
    try {
        const bool v = parcelBool(p);
        if (v != g_menuVisible) {
            alog("menu %s", v ? "focused" : "left");
        }
        g_menuVisible = v;
    } catch (abi::__forced_unwind&) {
        throw;
    } catch (...) {
        alog("exception in onMenuFocus");
    }
    return true;
}

// driving.gear + driving.speedActual: in reverse CarPlay steps aside for iDrive's camera / PDC (the sound goes on); out
// of reverse it comes back once the car goes faster than kBackKmh, as iDrive's own camera closes. kReverseGear is what
// AA-EntryNav saw on an F20; the log lines show this car's values.
const int kReverseGear = 2;
const int kBackKmh = 12;
int g_gear = -1000;
bool g_reverse = false;  // CarPlay told "reverse" and not yet "drive"
// The camera / PDC view can also be closed by hand, with the PDC button: iDrive then stays on the blank page under
// CarPlay, which would wait for 12 km/h and leave the screen empty (issue #7). Two signs of the view closing: iDrive's
// screen 693 (the parking view closing, seen by oguzkarcan's EntryNav2-CarPlay) and our blank page on the screen again.
// Never in R: the camera comes first.
const int kParkViewScreen = 692;
const int kParkViewClosingScreen = 693;
bool g_viewClosed = false;  // 693 since the last R or 692
void carPlayBackIfViewClosed(const char* why) {
    if (!g_reverse || g_gear == kReverseGear) {
        return;
    }
    alog("%s: the camera / PDC view is closed -> CarPlay back", why);
    g_reverse = false;
    g_viewClosed = false;
    sendCommand("drive");
}
bool onGearChanged(void*, const bmw::BasicString<unsigned short>& value) {
    try {
        char text[64];
        narrow(value, text, sizeof(text));
        int gear = -1;
        for (size_t i = 0; text[i]; ++i) {
            if (text[i] >= '0' && text[i] <= '9') {
                gear = atoi(text + i);
                break;
            }
        }
        if (gear == g_gear) {
            return true;
        }
        alog("CDS driving.gear = '%s' -> gear %d", text, gear);
        g_gear = gear;
        // at every change into R, also when CarPlay was told before and not yet "drive": the driver may have brought it
        // back meanwhile (the controller held 2 s, which this app does not see); told twice, the service keeps it hidden
        if (gear == kReverseGear) {
            g_reverse = true;
            g_viewClosed = false;
            sendCommand("reverse");
        } else if (gear >= 0 && g_viewClosed) {
            carPlayBackIfViewClosed("out of reverse");  // closed with the PDC button while still in R
        }
    } catch (abi::__forced_unwind&) {
        throw;
    } catch (...) {
        alog("exception in onGearChanged");
    }
    return true;
}

bool onSpeedChanged(void*, const bmw::BasicString<unsigned short>& value) {
    try {
        char text[160];
        narrow(value, text, sizeof(text));
        static bool layoutLogged = false;
        if (!layoutLogged) {  // the first value: its layout, to check the parse below on this car
            layoutLogged = true;
            alog("CDS driving.speedActual first value '%s'", text);
        }
        if (!g_reverse || g_gear == kReverseGear) {
            return true;
        }
        const char* p = strstr(text, "\"speedActual\"");  // {"speedActual":N} (AA-EntryNav's cds_parse.hpp)
        if (!p) {
            return true;
        }
        p += 13;
        while (*p == ' ' || *p == ':') {
            ++p;
        }
        const int kmh = atoi(p);
        if (kmh > kBackKmh) {
            alog("CDS driving.speedActual = '%s': %d km/h out of reverse -> CarPlay back", text, kmh);
            g_reverse = false;
            sendCommand("drive");
        }
    } catch (abi::__forced_unwind&) {
        throw;
    } catch (...) {
        alog("exception in onSpeedChanged");
    }
    return true;
}

// hmi.graphicalContext visibleContext of iDrive's incoming call popup (answer / decline): 510 on oguzkarcan's F20
// (his #12). While it is on the screen CarPlay steps aside, so the controller answers or declines in iDrive only and
// the same push does not reach the iPhone; the log lines show this car's values.
const int kIncomingCallScreen = 510;
int g_screen = -1000;
bool g_ringing = false;  // CarPlay told "ring" and not yet "ring-end"
bool onScreenChanged(void*, const bmw::BasicString<unsigned short>& value) {
    try {
        char text[240];
        narrow(value, text, sizeof(text));
        const char* p = strstr(text, "\"visibleContext\"");
        if (!p) {
            return true;
        }
        p += 16;
        while (*p == ' ' || *p == ':') {
            ++p;
        }
        const int screen = atoi(p);
        if (screen == g_screen) {
            return true;
        }
        g_screen = screen;
        alog("CDS hmi.graphicalContext = '%s'", text);
        if (screen == kIncomingCallScreen && !g_ringing) {
            g_ringing = true;
            sendCommand("ring");
        } else if (screen != kIncomingCallScreen && g_ringing) {
            g_ringing = false;
            sendCommand("ring-end");
        }
        if (screen == kParkViewScreen) {
            g_viewClosed = false;
        } else if (screen == kParkViewClosingScreen && g_reverse) {
            g_viewClosed = true;
            carPlayBackIfViewClosed("screen 693");
        }
    } catch (abi::__forced_unwind&) {
        throw;
    } catch (...) {
        alog("exception in onScreenChanged");
    }
    return true;
}

bool onBlankVisible(void*, const bmw::Parcel& p) {
    try {
        const bool was = g_blankVisible;
        g_blankVisible = parcelBool(p);
        alog("blank page %s", g_blankVisible ? "visible" : "hidden");
        if (g_blankVisible && !was) {
            carPlayBackIfViewClosed("blank page on the screen again");
        }
    } catch (abi::__forced_unwind&) {
        throw;
    } catch (...) {
        alog("exception in onBlankVisible");
    }
    return true;
}

// ---- the status poll (a posted task: no iDrive lookups inside) ------------------------------------------------------
AppRunnable g_statusRunnable;
void statusRun(void*) {
    bmw::PluginApp* app = g_runApp;
    if (!app) {
        return;
    }
    try {
        const long now = monoSeconds();
        if (!g_lived && now - g_initTime >= kLoadLivedAfterS) {
            g_lived = true;
            markGuardLived(contract::kAppGuard, bootId());
        }
        if (!g_stable && now - g_initTime >= kStableAfterS) {
            g_stable = true;
            unlink(contract::kAppGuard);  // the HMI has been up 2 minutes with the app: not a crash loop
        }
        char state[16];
        readState(state, sizeof(state));
        if (strcmp(state, g_lastState)) {
            alog("CarPlay: %s -> %s", g_lastState[0] ? g_lastState : "-", state);
            // CarPlay came on the screen with the reverse gear already in (the iPhone plugged in, or the session
            // started, in R): the gear's change was before, so the camera is asked for here. Not only when g_reverse is
            // off: the gear's change set it, though no session was there to read its "reverse"
            if (!strcmp(state, "shown") && g_gear == kReverseGear) {
                g_reverse = true;
                alog("CarPlay on the screen in reverse gear: CarPlay hidden for the camera");
                sendCommand("reverse");
            }
            // CarPlay came on the screen while iDrive's incoming call popup is up: the popup asked for again
            if (!strcmp(state, "shown") && g_ringing) {
                alog("CarPlay on the screen while a call rings: CarPlay hidden for iDrive's popup");
                sendCommand("ring");
            }
            // CarPlay came on the screen by itself (the iPhone plugged in): iDrive under it on the blank page
            if (!strcmp(state, "shown") && !g_blankVisible && !g_holdWanted && !g_reverse && !g_ringing) {
                holdUnderCarPlay(app, "CarPlay on the screen");
            }
            // CarPlay left the screen (its car icon, or the iPhone gone) while iDrive was on the blank page: the menu
            // (not in reverse or while a call rings: the camera or the call popup has the screen, and CarPlay comes back
            // by itself)
            if (strcmp(state, "shown") && !strcmp(g_lastState, "shown") && g_blankVisible && !g_reverse && !g_ringing) {
                openMenu(app);
            }
            snprintf(g_lastState, sizeof(g_lastState), "%s", state);
        }
        if (g_holdWanted) {
            if (strcmp(state, "shown")) {
                g_holdWanted = false;
                alog("hold: CarPlay no longer on the screen (%s): blank page not asked", state);
            } else if (g_menuVisible) {
                g_holdWanted = false;
                app->triggerEvent(kEvHold);
                alog("hold: our menu has the focus: blank page asked");
            } else if (now - g_holdAskedAt >= kHoldWaitS) {
                if (g_holdTries >= kHoldTriesMax) {
                    g_holdWanted = false;
                    alog("hold: our menu did not get the focus after %d openings: left as it is", g_holdTries);
                } else {
                    ++g_holdTries;
                    g_holdAskedAt = now;
                    openMenu(app);
                    alog("hold: our menu opened again (%d)", g_holdTries);
                }
            }
        }
        showMenu(app, state);
    } catch (abi::__forced_unwind&) {
        throw;
    } catch (...) {
        alog("exception in statusRun");
    }
    if (g_runApp == app) {
        try {
            postRunnable(app, g_statusRunnable, kStatusPollMs);
        } catch (abi::__forced_unwind&) {
            throw;
        } catch (...) {
            alog("exception re-posting statusRun");
        }
    }
}

// ---- the app object -------------------------------------------------------------------------------------------------
bool appOnInit(bmw::PluginApp* self) {
    try {
        alog("onInit");
        addAction(self, kActEntry, &onEntry);
        addAction(self, kActOpen, &onOpenRow);
        addAction(self, kActStop, &onStopRow);
        addAction(self, kActStartOn, &onStartOnToggle);
        addAction(self, kActUsbCable, &onUsbCableToggle);
        addAction(self, kActKeepLogs, &onKeepLogsToggle);
        addAction(self, kActCopyLogs, &onCopyLogs);
        addStateHandler(self, kMenuState, kHandlerFocus, &onMenuFocus);
        addStateHandler(self, kMenuWirelessState, kHandlerFocus, &onMenuFocus);
        addStateHandler(self, kBlankState, kHandlerVisible, &onBlankVisible);
        addCdsHandler(self, "driving.gear", &onGearChanged);
        addCdsHandler(self, "driving.speedActual", &onSpeedChanged);
        addCdsHandler(self, "hmi.graphicalContext", &onScreenChanged);
        g_initTime = monoSeconds();
        bool ok = self->onInit();
        writeBrand();  // here, not in a posted task: iDrive's lookup is per thread
        writeScreenCoding();
        g_runApp = self;
        makeRunnable(g_statusRunnable, &statusRun);
        postRunnable(self, g_statusRunnable, 2000);
        alog("onInit: base onInit -> %d", static_cast<int>(ok));
        return ok;
    } catch (abi::__forced_unwind&) {
        throw;
    } catch (...) {
        alog("exception in appOnInit");
        return false;
    }
}

void appOnError(bmw::PluginApp*, unsigned code, const bmw::BasicString<char>& text) {
    try {
        const char* s = text.raw();
        alog("onError %u: %s", code, s ? s : "(null)");
    } catch (abi::__forced_unwind&) {
        throw;
    } catch (...) {
    }
}

void appOnFinalize(bmw::PluginApp* self) {
    try {
        alog("onFinalize");
        g_runApp = nullptr;
        self->onFinalize();
    } catch (abi::__forced_unwind&) {
        throw;
    } catch (...) {
        alog("exception in appOnFinalize");
    }
}

bmw::PluginApp* createApp(bmw::IDispatcher& dispatcher, const char* name, const bmw::Bundle& params,
                          const bmw::Bundle& config) {
    try {
        mkdir(contract::kDataDir, 0755);
        alog("create(name=%s) %s, HMI pid %d", name ? name : "(null)", ENTRY_CP_APP_VERSION, static_cast<int>(getpid()));
        if (fileExists(contract::kAppDisable)) {
            alog("disabled by %s", contract::kAppDisable);
            return nullptr;
        }
        int n = 0;
        if (!guardTurn(contract::kAppGuard, static_cast<long>(time(nullptr)), kCrashGuardWindowS, kCrashGuardMax,
                       bootId(), &n)) {
            alog("crash guard: %d loads of the app without the HMI staying up: the app stays off for now", n);
            return nullptr;
        }
        if (g_app) {
            return nullptr;
        }
        const PluginAppHooks hooks = {&appOnInit, &appOnError, &appOnFinalize};
        void* base = nullptr;
        bmw::PluginApp* app = newPluginApp(dispatcher, name, params, config, hooks, &base);
        if (!app) {
            alog("create: bmw::PluginApp is not as this app expects it (vtable %p): not created", base);
            return nullptr;
        }
        g_app = app;
        return app;
    } catch (abi::__forced_unwind&) {
        throw;
    } catch (...) {
        alog("exception in createApp");
        return nullptr;
    }
}

void destroyApp(void* app) {
    try {
        alog("destroy(%p)", app);
        if (!app) {
            return;
        }
        if (app == g_app) {
            g_runApp = nullptr;
            g_app = nullptr;
            g_blankVisible = g_menuVisible = g_holdWanted = false;
            g_holdAskedAt = 0;
            g_holdTries = 0;
            g_lastState[0] = '\0';
            g_entryText = g_showText = g_stateText = 0;
            g_startOnShown = g_usbShown = g_keepShown = -1;
            g_copyAskedAt = g_copyResultAt = 0;
            g_copyText = 0;
            g_gear = -1000;
            g_reverse = false;
            g_viewClosed = false;
            g_screen = -1000;
            g_ringing = false;
        }
        deletePluginApp(app);
    } catch (abi::__forced_unwind&) {
        throw;
    } catch (...) {
        alog("exception in destroyApp");
    }
}

}  // namespace
}  // namespace app
}  // namespace entrycp

// What ManagedPluginApp::init reads with dlsym (Jiraiya43's notes): create at +0x10, destroy at +0x14. The library's
// only exported symbol.
extern "C" {
struct EntryCpPluginAppInfo {
    uint16_t versionMajor;
    uint16_t versionMinor;
    const char* name;
    const char* vendor;
    uint32_t rhmiInterfaceVersion;
    bmw::PluginApp* (*create)(bmw::IDispatcher&, const char*, const bmw::Bundle&, const bmw::Bundle&);
    void (*destroy)(void*);
};
__attribute__((visibility("default"))) EntryCpPluginAppInfo pluginAppInfo = {
    1, 0, "Apple CarPlay", "EntryCarPlayDW", 1, &entrycp::app::createApp, &entrycp::app::destroyApp};
}
