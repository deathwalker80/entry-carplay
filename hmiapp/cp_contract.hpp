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
// "size=S res=R ar=A mini=M full=F": the screen's coding as iDrive has it (cp_coding.hpp); the service passes it to
// entry_carplay (--cid), which works out CarPlay's part of the screen and its mm as the factory's CarPlay does
const char* const kScreenCoding = "/var/local/data/EntryCarPlay/screen-coding";
const char* const kLogsOne = "/var/local/data/EntryCarPlay/logs-one";  // present: only the last session's log kept
// present: wireless CarPlay instead of the USB cable (the menu's "USB cable instead of wireless" unticked); read by a
// CarPlay with wireless only
const char* const kWireless = "/var/local/data/EntryCarPlay/wireless";
// The service's state, one word: idle (no iPhone), starting, shown (CarPlay on the screen), hidden (connected, the
// head unit's own screen on top). Written by entry_carplay (and the supervisor when no session runs), in RAM.
const char* const kState = "/tmp/entry-carplay/state";
// A FIFO entry_carplay reads while a session runs: "show" puts CarPlay back on the screen. Opened without waiting:
// no reader, no command (ENXIO).
const char* const kControl = "/tmp/entry-carplay/control";
// Written by entry_carplay at "stop": no session until the iPhone is unplugged; the plugin takes it away for "Open".
const char* const kStopped = "/tmp/entry-carplay/stopped";
// Written by a CarPlay that can work wireless on a unit with Wi-Fi: the menu with the row "USB cable instead of
// wireless". Nothing writes it today (wired CarPlay only).
const char* const kWirelessAvailable = "/tmp/entry-carplay/wireless-available";
// The menu's "Copy logs to USB stick": the request, and the supervisor's result ("ok N DIR", "nostick", "error").
const char* const kCopyLogs = "/tmp/entry-carplay/copy-logs";
const char* const kCopyResult = "/tmp/entry-carplay/copy-result";

}  // namespace contract
}  // namespace entrycp

#endif
