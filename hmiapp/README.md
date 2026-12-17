# The "Apple CarPlay" row of iDrive's Media menu (EntryNav2)

`libEntryCarPlayDW.so` is an iDrive plugin, loaded by HmiMain3D from `/opt/hmi/data/ro/Plugins/EntryCarPlayDW`. It adds
"Apple CarPlay" to the Media menu, with the CarPlay icon: it always opens its menu, with the iPhone connected too, as
oguzkarcan's and Jiraiya43's (also shown when CarPlay is left with its car icon). The menu, as Jiraiya43's:

- **Open Apple CarPlay** (or "Plug the iPhone in with its cable"): CarPlay on the screen; after a stop, the service
  starts it again;
- **Stop Apple CarPlay**: the session ends, the iPhone goes back to the unit until it is unplugged or Open is chosen;
- **Start automatically**: CarPlay when the iPhone is plugged in, or not;
- **USB cable instead of wireless**: only in the menu of a unit whose CarPlay says it can work wireless
  (`/tmp/entry-carplay/wireless-available`; nothing writes it today, wired CarPlay only);
- **Keep logs**: the last three sessions' logs, or only the last one;
- **Copy logs to USB stick**: the supervisor copies them to the first USB stick mounted writable under `/media`, the
  result on the state row;
- the state.

At its start it reads the brand as iDrive is coded (`cp_coding.hpp`, the variant `va_HMI_BRAND_mini`, as Jiraiya43's
Android Auto reads it, with the same check of iDrive's variant server before any call) and writes `mini` or `bmw` for
CarPlay's car icon; not read, the brand chosen at the installation stays. With the same server it reads the screen's
coding the unit's own CarPlay reads (`CID_DISPLAY_SIZE`, `CID_DISPLAY_RES`, `CID_DISP_AR`, the MINI series F54-F57 and
F60, `CARPLAY_FULLSCREEN`: their variant ids in `cp_coding.hpp`) and writes it to `screen-coding` for the service (its
part of the screen and its mm as the factory's); not read, the file stays as it was. While CarPlay is on the screen it keeps iDrive
on a blank page underneath, reached through its menu: the blank page's event from any other iDrive screen does nothing
(bench, 15 Dec 2026), so the menu is opened first and the blank page asked once the menu has the focus. In reverse gear (CDS
`driving.gear` 2, `driving.speedActual` for the way back) it tells the service "reverse": CarPlay's picture, touches and
controller off for iDrive's camera and PDC, the iPhone not told; "drive" brings CarPlay back above 12 km/h (zukica's
X1 F48, PR #2). It talks to the CarPlay service only through files (`cp_contract.hpp`) and never waits for
it.

**Works on the bench** (12 Dec 2026, EntryEvo without Wi-Fi: iDrive came back up steady with the plugin loaded, the
row shows the CarPlay icon and brings CarPlay back; Android Auto's row still there), under its earlier name and folder
`EntryCarPlay`; renamed since, the renamed one not tried yet, nor a car. The menu above (Stop, Keep logs, Copy logs,
the brand and the screen's coding read from iDrive) is not tried on the bench yet. Its name,
folder and ids are apart from Jiraiya43's and the other EntryNav2 plugins on GitHub (oguzkarcan's EntryNav2-CarPlay
uses `Plugins/EntryCarPlay`, so this one is `EntryCarPlayDW`): connector 212 (`EntryCarPlayDW.manifest`), entry button
32754, images 59001-59003, in the Media menu after focus 2270 as Android Auto's row.

## License

This folder is a separate program from `entry_carplay`. It is built on Jiraiya43's iDrive app framework of
[EntryNav2 Android Auto](https://github.com/Jiraiya43/EntryNav2-Android-Auto) (`bmw_framework.*`, `posted_task.hpp`,
`vtable_check.hpp`, `mono_clock.hpp`, `guard_file.hpp`, `cp_coding.hpp`, the structure of the XML and of its menu, the
database format), and is
therefore licensed like it: [PolyForm Noncommercial 1.0.0](LICENSE-PolyForm-Noncommercial.md). Required Notice:
Copyright (c) 2026 Jiraiya43; Copyright (c) 2026 DeathWalkeR.

Build: `sh build.sh SDK OUT` with GCC 4.7 of Ubuntu 12.10 (arm-linux-gnueabihf), SDK being the link-only stubs made by
Jiraiya43's `toolchain/make-sdk-stubs.sh`; `python3 make_db.py res OUT` for the text and image databases.
