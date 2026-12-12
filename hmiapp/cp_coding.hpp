// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Derived from Jiraiya43's EntryNav2 Android Auto (hmiapp/idrive_coding.cpp and platform/car_brand.hpp, PolyForm
// Noncommercial 1.0.0): only the variant server and the brand, the namespace renamed for the CarPlay plugin
// (DeathWalkeR, 2026). His plugin reads the brand this way on the car (EntryNav2 Android Auto 1.0.0, installed on Lino's
// bench too).
// iDrive keeps its coding behind a variant server: hmiplugin::get<IHmiVariantServer>(), then isVariantSet(id). The two
// slots used must hold CHmiVariantServer's own functions (libhmicoding.so's exported symbols), else nothing is called.
// Asked in onInit only: never inside a posted task (posted_task.hpp).
#ifndef ENTRY_CP_HMIAPP_CP_CODING_HPP
#define ENTRY_CP_HMIAPP_CP_CODING_HPP

#include <dlfcn.h>
#include <stdint.h>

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
}  // namespace coding_detail

const unsigned kVariantBrandMini = 0x1F8;  // va_HMI_BRAND_mini

// 1: a MINI, 0: not a MINI (a BMW), -1: not read (inside a posted task, no variant server, another layout). Logged.
inline int idriveBrandMini() {
    using namespace coding_detail;
    if (!idriveLookupSafe()) {
        alog("iDrive coding: not read inside a posted task");
        return -1;
    }
    GetUsageFn getUsage = reinterpret_cast<GetUsageFn>(dlsym(RTLD_DEFAULT, kGetUsage));
    UsageGetFn usageGet = reinterpret_cast<UsageGetFn>(dlsym(RTLD_DEFAULT, kUsageGet));
    uintptr_t usage = 0;  // kept alive while the server is used
    void* self = nullptr;
    if (getUsage && usageGet) {
        usage = getUsage();
        self = usageGet(&usage);
    }
    void** vtable = self ? *reinterpret_cast<void***>(self) : nullptr;
    const VtableSlot expected[] = {
        {static_cast<int>(kIsVariantSetSlot), dlsym(RTLD_DEFAULT, kIsVariantSet)},
        {static_cast<int>(kGetRoleSlot), dlsym(RTLD_DEFAULT, kGetRole)},
    };
    if (!vtableSlotsHold(vtable, expected, 2)) {
        alog("iDrive coding: variant server not found or another layout (%s %s %s): brand not read",
             getUsage ? "get" : "no get", usageGet ? "usage" : "no usage", vtable ? "vtable" : "no vtable");
        return -1;
    }
    IsVariantSetFn isSet = reinterpret_cast<IsVariantSetFn>(vtable[kIsVariantSetSlot]);
    return isSet(self, kVariantBrandMini) ? 1 : 0;
}

}  // namespace app
}  // namespace entrycp

#endif
