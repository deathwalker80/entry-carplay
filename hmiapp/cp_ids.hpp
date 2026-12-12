// Copyright (c) 2026 DeathWalkeR
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The ids of hmiapp/EntryCarPlayDW.xml the code uses. The structure follows Jiraiya43's EntryAad.xml (EntryNav2 Android
// Auto, PolyForm Noncommercial 1.0.0), whose components work on the car: same kinds of states, events and components.
#ifndef ENTRY_CP_HMIAPP_CP_IDS_HPP
#define ENTRY_CP_HMIAPP_CP_IDS_HPP

namespace entrycp {
namespace app {

// ---- hmiStates
const unsigned kMenuState = 10;   // the menu: show CarPlay, the settings, the state
const unsigned kBlankState = 13;  // inert blank page held under CarPlay's picture (the controller moves nothing)
const unsigned kHandlerFocus = 1;
const unsigned kHandlerVisible = 11;

// ---- focusEvents
const unsigned kEvOpenMenu = 51;
const unsigned kEvHold = 52;

// ---- raActions
const unsigned kActEntry = 2;     // entry button "Apple CarPlay" (Media menu)
const unsigned kActShow = 21;     // "Show CarPlay"
const unsigned kActStartOn = 24;  // checkbox "Start CarPlay when the iPhone is plugged in"
const unsigned kActMini = 26;     // checkbox "MINI icon in CarPlay"

// ---- models
const unsigned kEntryTextModel = 3;
const unsigned kShowRowModel = 31;
const unsigned kStartOnModel = 34;
const unsigned kMiniModel = 38;
const unsigned kStateModel = 41;

// ---- texts
const unsigned kTextEntry = 1;           // "Apple CarPlay"
const unsigned kTextEntryConnected = 2;  // "Apple CarPlay: connected"
const unsigned kTextShow = 10;           // "Show CarPlay"
const unsigned kTextPlugIn = 11;         // "Plug the iPhone in with its cable"
const unsigned kTextStateIdle = 20;      // "iPhone not connected"
const unsigned kTextStateStarting = 21;  // "CarPlay starting..."
const unsigned kTextStateConnected = 22; // "CarPlay connected"
const unsigned kTextStateOff = 23;       // "CarPlay does not start with the iPhone"

}  // namespace app
}  // namespace entrycp

#endif
