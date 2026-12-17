// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Derived from Jiraiya43's EntryNav2 Android Auto (hmiapp/idrive_coding.cpp and platform/car_brand.hpp, PolyForm
// Noncommercial 1.0.0): only the variant server and the brand, the namespace renamed for the CarPlay plugin
// (DeathWalkeR, 2026). His plugin reads the brand this way on the car (EntryNav2 Android Auto 1.0.0, installed on Lino's
// bench too). The screen's coding (idriveScreenCoding) added by DeathWalkeR, 2026, the same way.
// iDrive keeps its coding behind a variant server: hmiplugin::get<IHmiVariantServer>(), then isVariantSet(id). The two
// slots used must hold CHmiVariantServer's own functions (libhmicoding.so's exported symbols), else nothing is called.
// Asked in onInit only: never inside a posted task (posted_task.hpp).
#ifndef ENTRY_CP_HMIAPP_CP_CODING_HPP
#define ENTRY_CP_HMIAPP_CP_CODING_HPP

#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>

#include "app_log.hpp"
#include "posted_task.hpp"
#include "vtable_check.hpp"

namespace entrycp {
namespace app {

namespace coding_detail {
// HmiMain3D's exported template instances (weak, defined): the usage object is one pointer-sized value.
const char kGetUsage[] = "_ZN9hmiplugin3getI17IHmiVariantServerEENS_25CPluginInstanceCacheUsageIT_EEv";
const char kUsageGet[] = "_ZNK9hmiplugin25CPluginInstanceCacheUsageI17IHmiVariantServerE3getEv";
const unsigned kIsVariantSetSlot = 3;  // CHmiVariantServer vtable: isVariantSet(unsigned)
const unsigned kGetRoleSlot = 21;      // getRole()
const char kIsVariantSet[] = "_ZN17CHmiVariantServer12isVariantSetEj";
const char kGetRole[] = "_ZN17CHmiVariantServer7getRoleEv";
typedef uintptr_t (*GetUsageFn)();
typedef void* (*UsageGetFn)(const uintptr_t* usage);
typedef bool (*IsVariantSetFn)(void* server, unsigned id);

// iDrive's variant server, its isVariantSet checked; usage kept with it while it is used.
struct Server {
    uintptr_t usage;
    void* self;
    IsVariantSetFn isSet;
};

// True with the server; false (logged, for what) inside a posted task, without a server or with another layout.
inline bool variantServer(const char* what, Server* s) {
    s->usage = 0;
    s->self = nullptr;
    s->isSet = nullptr;
    if (!idriveLookupSafe()) {
        alog("iDrive coding: not read inside a posted task (%s)", what);
        return false;
    }
    GetUsageFn getUsage = reinterpret_cast<GetUsageFn>(dlsym(RTLD_DEFAULT, kGetUsage));
    UsageGetFn usageGet = reinterpret_cast<UsageGetFn>(dlsym(RTLD_DEFAULT, kUsageGet));
    if (getUsage && usageGet) {
        s->usage = getUsage();
        s->self = usageGet(&s->usage);
    }
    void** vtable = s->self ? *reinterpret_cast<void***>(s->self) : nullptr;
    const VtableSlot expected[] = {
        {static_cast<int>(kIsVariantSetSlot), dlsym(RTLD_DEFAULT, kIsVariantSet)},
        {static_cast<int>(kGetRoleSlot), dlsym(RTLD_DEFAULT, kGetRole)},
    };
    if (!vtableSlotsHold(vtable, expected, 2)) {
        alog("iDrive coding: variant server not found or another layout (%s %s %s): %s not read",
             getUsage ? "get" : "no get", usageGet ? "usage" : "no usage", vtable ? "vtable" : "no vtable", what);
        return false;
    }
    s->isSet = reinterpret_cast<IsVariantSetFn>(vtable[kIsVariantSetSlot]);
    return true;
}

// One coding parameter: its values' variant ids and the factory's codes for them. The code of the one value set; 0
// when none or more than one is set (logged).
struct Value {
    unsigned id;
    int code;
};

inline int pickOne(const Server& s, const char* name, const Value* values, int count) {
    int code = 0, set = 0;
    for (int i = 0; i < count; ++i) {
        if (s.isSet(s.self, values[i].id)) {
            code = values[i].code;
            ++set;
        }
    }
    if (set != 1) {
        alog("iDrive coding: %s not read (%d of its %d values set)", name, set, count);
        return 0;
    }
    return code;
}
}  // namespace coding_detail

const unsigned kVariantBrandMini = 0x1F8;  // va_HMI_BRAND_mini

// 1: a MINI, 0: not a MINI (a BMW), -1: not read (inside a posted task, no variant server, another layout). Logged.
inline int idriveBrandMini() {
    coding_detail::Server s;
    if (!coding_detail::variantServer("brand", &s)) {
        return -1;
    }
    return s.isSet(s.self, kVariantBrandMini) ? 1 : 0;
}

// The screen's coding, as the unit's own CarPlay program reads it to tell the iPhone its screen (its "[Coding]
// getCidAspectRatioForCalc" function): the variant ids of libhmicoding.so's table of coding features (the same table
// as va_HMI_BRAND_mini 0x1F8 and Jiraiya43's va_BAUREIHE_* ids), the factory's codes. Into out:
// "size=S res=R ar=A mini=M full=F" (cp_contract.hpp kScreenCoding, read by the service); a parameter not read is 0.
// False (out untouched) without the variant server.
inline bool idriveScreenCoding(char* out, size_t n) {
    using namespace coding_detail;
    static const Value kSize[] = {
        {0x63B, 1},  // va_CID_DISPLAY_SIZE_6_5     (3005 DISPLAY_PIP_CONFIG, byte 69, bits 3-5)
        {0x63C, 2},  // va_CID_DISPLAY_SIZE_7_0
        {0x63D, 3},  // va_CID_DISPLAY_SIZE_8_8
        {0x63E, 4},  // va_CID_DISPLAY_SIZE_10_25
    };
    static const Value kRes[] = {
        {0x636, 1},  // va_CID_DISPLAY_RES_800_480  (byte 69, bits 0-2)
        {0x637, 2},  // va_CID_DISPLAY_RES_1280_480
        {0x638, 3},  // va_CID_DISPLAY_RES_1440_540
        {0x639, 4},  // va_CID_DISPLAY_RES_1600_600
        {0x63A, 5},  // va_CID_DISPLAY_RES_1920_720
    };
    static const Value kAr[] = {
        {0xDEF, 15},  // va_CID_DISP_AR_ratio_1_00  (byte 67, bits 3-7)
        {0xDF0, 22},  // va_CID_DISP_AR_ratio_1_07
    };
    // the series with the round bezel, for the factory's CarPlay (3004 SYSTEM_EINSTELLUNGEN BAUREIHE, byte 4)
    static const unsigned kMiniSeries[] = {
        0x55C,  // va_BAUREIHE_F54
        0x55D,  // va_BAUREIHE_F55
        0x55E,  // va_BAUREIHE_F56
        0x55F,  // va_BAUREIHE_F57
        0x560,  // va_BAUREIHE_F60
    };
    const unsigned kFullscreen = 0xEDC;     // va_CARPLAY_FULLSCREEN            (3000 HMI, byte 39, bit 7)
    const unsigned kNotFullscreen = 0xEDB;  // va_CARPLAY_FULLSCREEN_nicht_aktiv
    Server s;
    if (!variantServer("screen", &s)) {
        return false;
    }
    const int size = pickOne(s, "CID_DISPLAY_SIZE", kSize, 4);
    const int res = pickOne(s, "CID_DISPLAY_RES", kRes, 5);
    const int ar = pickOne(s, "CID_DISP_AR", kAr, 2);
    int mini = 0;
    for (unsigned i = 0; i < sizeof(kMiniSeries) / sizeof(kMiniSeries[0]); ++i) {
        if (s.isSet(s.self, kMiniSeries[i])) {
            mini = 1;
        }
    }
    if (!mini && s.isSet(s.self, kVariantBrandMini)) {  // a MINI brand with no MINI series read: the bezel all the same
        alog("iDrive coding: brand MINI, no MINI series (F54, F55, F56, F57, F60) set: the round bezel kept");
        mini = 1;
    }
    const bool full = s.isSet(s.self, kFullscreen), notFull = s.isSet(s.self, kNotFullscreen);
    if (full == notFull) {
        alog("iDrive coding: CARPLAY_FULLSCREEN not read (%s), taken as not set", full ? "both set" : "neither set");
    }
    snprintf(out, n, "size=%d res=%d ar=%d mini=%d full=%d", size, res, ar, mini, full && !notFull ? 1 : 0);
    return true;
}

}  // namespace app
}  // namespace entrycp

#endif
