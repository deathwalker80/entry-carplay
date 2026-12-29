# Notices: the HUD arrows (`entryevo-guidance-forwarder`)

`opt/entry-carplay/entryevo-guidance-forwarder` is a separate program, not part of `entry_carplay` and not under its
GPL-3.0-only licence. It draws CarPlay's route guidance (arrow, distance, street, lanes) on the factory head-up display
(MOST FBlock `0x82` HUDTerminal) of BMW / MINI cars with the EntryNav2 (EntryEvo) head unit. `entry_carplay` only sends
it the iPhone's route guidance messages over UDP on `127.0.0.1:42043`. It runs only when the HUD box was ticked in
Entry Plus (the file `/var/local/data/EntryCarPlay/hud`).

It is built by `hud/build.sh` from its authors' sources, unchanged except for the two patches in the last two rows:

| What | Source | Commit |
|---|---|---|
| The forwarder | https://github.com/Stratosphere08/entryevo-entrynav2-carplay-HUD | `a831050f47dcedabeaeca2084508088838c9c587` |
| The iAP2 route guidance parser (`rgd/iap2_rgd.c`) | https://github.com/nivanikov/EntryNav2-CarPlay-Cluster | `ffee205de7e48e8f72d490932660980b35f077a2` |
| Fix for a 15 s freeze in the middle of a route and for arrows left on arrival (`hud/freeze-arrival.patch`) | https://github.com/Stratosphere08/entryevo-entrynav2-carplay-HUD (two source files of one later commit) | `5bf5d1a` |
| UDP 42043 input and a 256 KB log cap (`hud/udp-42043-input.patch`) | https://github.com/zukica/Entrynav2-wired-carplay-no-wifi-port (`patches/hud-forwarder/`) | `bb5a4e20229e118014ace36c5fea8f11e34dfcf7` |

## Licence

PolyForm Noncommercial License 1.0.0 (`LICENSE-PolyForm-Noncommercial.md`): free, for noncommercial use only. The
forwarder's README states this licence for itself and forbids any commercial use (paid installs, bundles sold with
hardware or software); its repository has no separate LICENSE file. zukica's README states the same licence for the
patch and any build of it. This build is given away free of charge, as everything in this archive.

## Required Notices

Carried over from the forwarder's `THIRD_PARTY_NOTICES.md`, unchanged:

Required Notice: Copyright 2026 nbtevo-carplay-advanced contributors

Required Notice: Copyright (c) 2026 nanaisu - NBT-AAD (https://github.com/Sq00ky/Supra-iDrive6-Android-Auto)

Required Notice: Copyright (c) 2026 Jiraiya43 - EntryNav2 (EntryEvo) Android Auto

Required Notice: Copyright (c) 2026 nivanikov - EntryNav2 CarPlay Cluster

The forwarder: Stratosphere08 (EntryEvo CarPlay Guidance). The patch: zukica.

## What it does on the car

Tried in a car by its authors: a 2022 MINI F54 with the factory HUD (Stratosphere08, with the factory CarPlay of a
unit with Wi-Fi) and a BMW X1 F48 with the factory HUD (zukica, with `entry_carplay` 0.1.x on a unit without Wi-Fi).
It opens the head unit's own `libvmostclient.so` with `dlopen`, looks for `0x82/0x00` (HUD) and `0x82/0x02` (6WB
cluster) on the MOST bus, and draws on them through the MOST packetizer; it steps aside while the car's own navigation
guides, and clears what it drew when the guidance ends or the program stops. Its log: `/tmp/entryevo-guidance-forwarder.log`
(RAM, 256 KB at most). No file of the head unit is changed.
