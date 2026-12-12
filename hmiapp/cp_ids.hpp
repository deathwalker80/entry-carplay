// Copyright (c) 2026 DeathWalkeR
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The ids of hmiapp/EntryCarPlayDW.xml the code uses. The structure follows Jiraiya43's EntryAad.xml (EntryNav2 Android
// Auto, PolyForm Noncommercial 1.0.0), whose components work on the car: same kinds of states, events and components.
#ifndef ENTRY_CP_HMIAPP_CP_IDS_HPP
#define ENTRY_CP_HMIAPP_CP_IDS_HPP

namespace entrycp {
namespace app {

// ---- hmiStates
const unsigned kMenuState = 10;          // the menu (wired only): open, stop, the settings, the state
const unsigned kMenuWirelessState = 14;  // the same with the row "USB cable instead of wireless"
const unsigned kBlankState = 13;         // inert blank page held under CarPlay's picture (the controller moves nothing)
const unsigned kHandlerFocus = 1;
const unsigned kHandlerVisible = 11;

// ---- focusEvents
const unsigned kEvOpenMenu = 51;
const unsigned kEvHold = 52;
const unsigned kEvOpenMenuWireless = 53;

// ---- raActions
const unsigned kActEntry = 2;      // entry button "Apple CarPlay" (Media menu)
const unsigned kActOpen = 21;      // "Open Apple CarPlay"
const unsigned kActStop = 22;      // "Stop Apple CarPlay"
const unsigned kActStartOn = 24;   // checkbox "Start automatically"
const unsigned kActUsbCable = 25;  // checkbox "USB cable instead of wireless" (menu 14 only)
const unsigned kActKeepLogs = 27;  // checkbox "Keep logs"
const unsigned kActCopyLogs = 28;  // "Copy logs to USB stick"

// ---- models
const unsigned kEntryTextModel = 3;
const unsigned kOpenRowModel = 31;
const unsigned kStartOnModel = 34;
const unsigned kUsbCableModel = 36;
const unsigned kKeepLogsModel = 42;
const unsigned kStateModel = 41;

// ---- texts
const unsigned kTextEntry = 1;            // "Apple CarPlay"
const unsigned kTextEntryConnected = 2;   // "Apple CarPlay: connected"
const unsigned kTextOpen = 10;            // "Open Apple CarPlay"
const unsigned kTextPlugIn = 11;          // "Plug the iPhone in with its cable"
const unsigned kTextStateIdle = 20;       // "iPhone not connected"
const unsigned kTextStateStarting = 21;   // "CarPlay starting..."
const unsigned kTextStateConnected = 22;  // "CarPlay connected"
const unsigned kTextStateOff = 23;        // "CarPlay does not start by itself"
const unsigned kTextStateStopped = 24;    // "CarPlay stopped: plug the iPhone in again or choose Open"
const unsigned kTextCopyOk = 25;          // "Logs copied to the USB stick"
const unsigned kTextCopyNoStick = 26;     // "No USB stick found"
const unsigned kTextCopyError = 27;       // "The logs could not be copied"
const unsigned kTextCopying = 28;         // "Copying the logs..."

}  // namespace app
}  // namespace entrycp

#endif
