// Copyright (c) 2026 DeathWalkeR
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// libEntryCarPlay.so: the "Apple CarPlay" row of iDrive's Media menu on the EntryNav2 (EntryEvo), for the wired
// CarPlay of deathwalker80/entry-carplay. Built on Jiraiya43's iDrive app framework of EntryNav2 Android Auto
// (hmiapp/bmw_framework.*, the creation of the app, its crash guard; PolyForm Noncommercial 1.0.0), with his way of
// keeping iDrive on an inert blank page while the phone's picture is on top.
//
// What it does, and nothing more:
//   - the entry button opens CarPlay when an iPhone is connected (a "show" to the service), else the app's menu;
//   - the menu: "Show CarPlay" (or "Plug the iPhone in" without one), "Start CarPlay when the iPhone is plugged in",
//     "MINI icon in CarPlay", and the state;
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
bool g_menuVisible = false;
char g_lastState[16] = "";
unsigned g_entryText = 0, g_showText = 0, g_stateText = 0;
int g_startOnShown = -1, g_miniShown = -1;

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

// A command line ("show", "reverse", "drive") to the service's FIFO, without waiting: false when no session reads it.
bool sendCommand(const char* cmd) {
    int fd = open(contract::kControl, O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        alog("%s: no CarPlay session to tell (%s, errno %d)", cmd, contract::kControl, errno);
        return false;
    }
    char line[16];
    const int n = snprintf(line, sizeof(line), "%s\n", cmd);
    ssize_t w = write(fd, line, n);
    close(fd);
    return w == n;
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

bool miniIcon() {
    char b[8] = "";
    int fd = open(contract::kOem, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        ssize_t n = read(fd, b, sizeof(b) - 1);
        if (n > 0) {
            b[n] = '\0';
        }
        close(fd);
    }
    return !strncmp(b, "mini", 4);
}

// The menu's rows as they are now.
void showMenu(bmw::PluginApp* app, const char* state) {
    const int startOn = fileExists(contract::kOff) ? 0 : 1;
    if (startOn != g_startOnShown) {
        app->updateModel(kStartOnModel, startOn != 0);
        g_startOnShown = startOn;
    }
    const int mini = miniIcon() ? 1 : 0;
    if (mini != g_miniShown) {
        app->updateModel(kMiniModel, mini != 0);
        g_miniShown = mini;
    }
    const unsigned show = connected(state) ? kTextShow : kTextPlugIn;
    if (show != g_showText) {
        bmw::TextID t(show);
        app->updateModel(kShowRowModel, t);
        g_showText = show;
    }
    const unsigned st = !startOn               ? kTextStateOff
                        : connected(state)     ? kTextStateConnected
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

// CarPlay on the screen: iDrive on the blank page under it.
void showCarPlay(bmw::PluginApp* app, const char* why) {
    const bool told = sendCommand("show");
    alog("%s: CarPlay asked on the screen (%s)", why, told ? "told" : "no session");
    if (told) {
        app->triggerEvent(kEvHold);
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
        alog("entry: Apple CarPlay selected (%s)", state);
        if (connected(state)) {
            showCarPlay(app, "entry");
        } else {
            app->triggerEvent(kEvOpenMenu);
        }
    } catch (abi::__forced_unwind&) {
        throw;
    } catch (...) {
        alog("exception in onEntry");
    }
    return true;
}

bool onShowRow(void* self, const bmw::Parcel&) {
    try {
        if (!g_runApp || !self) {
            return true;
        }
        char state[16];
        readState(state, sizeof(state));
        if (connected(state)) {
            showCarPlay(static_cast<bmw::PluginApp*>(self), "menu");
        } else {
            alog("menu: no iPhone connected (%s)", state);
        }
    } catch (abi::__forced_unwind&) {
        throw;
    } catch (...) {
        alog("exception in onShowRow");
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

bool onMiniToggle(void*, const bmw::Parcel&) {
    try {
        if (!g_runApp) {
            return true;
        }
        const bool mini = !miniIcon();
        writeSetting(contract::kOem, mini ? "mini\n" : "bmw\n");  // the next CarPlay session
        alog("car icon: %s", mini ? "MINI" : "BMW");
        char state[16];
        readState(state, sizeof(state));
        showMenu(g_runApp, state);
    } catch (abi::__forced_unwind&) {
        throw;
    } catch (...) {
        alog("exception in onMiniToggle");
    }
    return true;
}

bool onMenuFocus(void*, const bmw::Parcel& p) {
    try {
        g_menuVisible = parcelBool(p);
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
        if (gear == kReverseGear && !g_reverse) {
            g_reverse = true;
            sendCommand("reverse");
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

bool onBlankVisible(void*, const bmw::Parcel& p) {
    try {
        g_blankVisible = parcelBool(p);
        alog("blank page %s", g_blankVisible ? "visible" : "hidden");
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
            // CarPlay came on the screen by itself (the iPhone plugged in): iDrive under it on the blank page
            if (!strcmp(state, "shown") && !g_blankVisible) {
                app->triggerEvent(kEvHold);
            }
            // CarPlay left the screen (its car icon, or the iPhone gone) while iDrive was on the blank page: the menu
            // (not in reverse: the camera has the screen, and CarPlay comes back by itself)
            if (strcmp(state, "shown") && !strcmp(g_lastState, "shown") && g_blankVisible && !g_reverse) {
                app->triggerEvent(kEvOpenMenu);
            }
            snprintf(g_lastState, sizeof(g_lastState), "%s", state);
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
        addAction(self, kActShow, &onShowRow);
        addAction(self, kActStartOn, &onStartOnToggle);
        addAction(self, kActMini, &onMiniToggle);
        addStateHandler(self, kMenuState, kHandlerFocus, &onMenuFocus);
        addStateHandler(self, kBlankState, kHandlerVisible, &onBlankVisible);
        addCdsHandler(self, "driving.gear", &onGearChanged);
        addCdsHandler(self, "driving.speedActual", &onSpeedChanged);
        g_initTime = monoSeconds();
        bool ok = self->onInit();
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
            g_blankVisible = g_menuVisible = false;
            g_lastState[0] = '\0';
            g_entryText = g_showText = g_stateText = 0;
            g_startOnShown = g_miniShown = -1;
            g_gear = -1000;
            g_reverse = false;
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
    1, 0, "Apple CarPlay", "EntryCarPlay", 1, &entrycp::app::createApp, &entrycp::app::destroyApp};
}
