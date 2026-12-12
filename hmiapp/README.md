# The "Apple CarPlay" row of iDrive's Media menu (EntryNav2)

`libEntryCarPlayDW.so` is an iDrive plugin, loaded by HmiMain3D from `/opt/hmi/data/ro/Plugins/EntryCarPlayDW`. It adds
"Apple CarPlay" to the Media menu, with the CarPlay icon: when an iPhone is connected it puts CarPlay back on the
screen, otherwise its menu says to plug the iPhone in; the menu also turns the start with the iPhone on or off and
chooses the BMW or MINI car icon. While CarPlay is on the screen it keeps iDrive on a blank page underneath. It talks to
the CarPlay service only through files (`cp_contract.hpp`) and never waits for it.

**Works on the bench** (12 Dec 2026, EntryEvo without Wi-Fi: iDrive came back up steady with the plugin loaded, the
row shows the CarPlay icon and brings CarPlay back; Android Auto's row still there), under its earlier name and folder
`EntryCarPlay`; renamed since, the renamed one not tried yet, nor a car. Its name,
folder and ids are apart from Jiraiya43's and the other EntryNav2 plugins on GitHub (oguzkarcan's EntryNav2-CarPlay
uses `Plugins/EntryCarPlay`, so this one is `EntryCarPlayDW`): connector 212 (`EntryCarPlayDW.manifest`), entry button
32754, images 59001-59003, in the Media menu after focus 2270 as Android Auto's row.

## License

This folder is a separate program from `entry_carplay`. It is built on Jiraiya43's iDrive app framework of
[EntryNav2 Android Auto](https://github.com/Jiraiya43/EntryNav2-Android-Auto) (`bmw_framework.*`, `posted_task.hpp`,
`vtable_check.hpp`, `mono_clock.hpp`, `guard_file.hpp`, the structure of the XML, the database format), and is
therefore licensed like it: [PolyForm Noncommercial 1.0.0](LICENSE-PolyForm-Noncommercial.md). Required Notice:
Copyright (c) 2026 Jiraiya43; Copyright (c) 2026 DeathWalkeR.

Build: `sh build.sh SDK OUT` with GCC 4.7 of Ubuntu 12.10 (arm-linux-gnueabihf), SDK being the link-only stubs made by
Jiraiya43's `toolchain/make-sdk-stubs.sh`; `python3 make_db.py res OUT` for the text and image databases.
