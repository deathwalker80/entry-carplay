// Copyright (c) 2026 DeathWalkeR
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What the CarPlay plugin shares with the CarPlay service (entry-carplay-supervisor and entry_carplay, GPL-3.0):
// files only, never a call that can wait. The service writes the state; the plugin writes commands and settings.
#ifndef ENTRY_CP_HMIAPP_CP_CONTRACT_HPP
#define ENTRY_CP_HMIAPP_CP_CONTRACT_HPP

namespace entrycp {
namespace contract {

const char* const kDataDir = "/var/local/data/EntryCarPlay";
const char* const kMaintenance = "/var/local/data/EntryCarPlay/maintenance";  // present: the app keeps its log
const char* const kAppLog = "/var/local/data/EntryCarPlay/app.log";
const char* const kAppLogOld = "/var/local/data/EntryCarPlay/app.old.log";
const char* const kAppDisable = "/var/local/data/EntryCarPlay/app.disable";  // present: the plugin stays off
const char* const kAppGuard = "/var/local/data/EntryCarPlay/app-guard";      // crash guard (guard_file.hpp)
const char* const kOff = "/var/local/data/EntryCarPlay/off";  // present: CarPlay does not start with the iPhone
const char* const kOem = "/var/local/data/EntryCarPlay/oem";  // "bmw" or "mini": CarPlay's car icon
// The service's state, one word: idle (no iPhone), starting, shown (CarPlay on the screen), hidden (connected, the
// head unit's own screen on top). Written by entry_carplay (and the supervisor when no session runs), in RAM.
const char* const kState = "/tmp/entry-carplay/state";
// A FIFO entry_carplay reads while a session runs: "show" puts CarPlay back on the screen. Opened without waiting:
// no reader, no command (ENXIO).
const char* const kControl = "/tmp/entry-carplay/control";

}  // namespace contract
}  // namespace entrycp

#endif
