# entry-carplay

Wired Apple CarPlay for the BMW / MINI **EntryNav2 (EntryEvo)** head unit, through its own USB port and its own Apple
authentication chip, **without the factory CarPlay, without FSC and without Wi-Fi**. `entry_carplay` is a port of
`nbt_carplay` by Valentin Radu (wired CarPlay on the original NBT, see [NOTICE.md](NOTICE.md)) from QNX to the
EntryEvo's Linux.

Installed with [Entry Plus](https://github.com/deathwalker80/entry-plus) 1.0.5 or later (Windows, over the ENET
cable), alone or together with Jiraiya43's [EntryNav2 Android Auto](https://github.com/Jiraiya43/EntryNav2-Android-Auto):
Entry Plus downloads the release archives of this repository (from 0.1.15, with the Media menu row). Beta: on units
without Wi-Fi only.

## Status

**Beta.** Used in one car (below, by zukica) and tried on a bench EntryEvo (software `202402191339`, 800x480 touchscreen, iDrive
controller, no Wi-Fi), with an iPhone over the USB cable:

| | Bench result |
|---|---|
| Pairing, iAP2 with the unit's Apple chip (i2c-0, 0x10), CarPlay session | works |
| CarPlay's picture on the unit's screen | works |
| Touchscreen | works, but only from about 2 minutes after the unit's start: before that the touchscreen sends nothing (bench, 12 Dec: 0 touches up to 114 s, then touches at 133 s): a fault of the bench's own hardware, not of this software. The touches go to CarPlay only while it is on screen |
| iDrive controller (turn, push, MENU) | works |
| Car icon in CarPlay (BMW or MINI): back to iDrive; controller held 2 s: back to CarPlay | works; the return after the iPhone ended the picture (bench, 0.0.17) fixed, not tried yet |
| iPhone given back to the unit at the end (its own music over USB works again, no cable unplugged) | works |
| **Sound to the speakers** | works: on the bench (17 Dec, 0.1.11 and 0.1.13: the car gives the music's route `0x315`, the music heard from the speakers) and in zukica's car (below). The service starts `entry_carplay` with `--car-audio` |
| Microphone (Siri, calls) | not tried (the bench has no microphone) |
| The installed service (starts CarPlay when the iPhone is plugged in, after every start of the unit) | works |
| The control files for the iDrive menu (`--ui`), the "Apple CarPlay" row in iDrive's Media menu (`hmiapp/`, `Plugins/EntryCarPlayDW`) | works on the bench (17 Dec, 0.1.11 and 0.1.13: iDrive back up with the plugin loaded, the rows Apple CarPlay and Android Auto with their icons, "Open Apple CarPlay" brings CarPlay back); the colour icons of 0.1.15 not tried yet; not in a car yet |
| Media > Apple CarPlay > Stop | on the bench (0.1.11) CarPlay stopped but came back by itself: the unit enumerates the given-back iPhone again for well under a second, taken for an unplug; fixed in 0.1.14 (unplugged: 3 s without the iPhone), not tried yet |
| The iPhone plugged in again | on the bench (0.1.13) one start failed: the unit's own iAP2 was reading the Apple chip at the same moment (writes refused, a certificate length of 35888); the next start worked. From 0.1.14 the chip is asked again for up to 5 s, not tried yet |
| Siri or a prompt whose own route the car refuses: played under the music's route `0x315` | **not tried yet** (bench or car) |
| iDrive's incoming call popup: CarPlay steps aside while it rings, back when it ends | **not tried yet**; the popup's id `510` is oguzkarcan's, read in his car, not in ours |
| CarPlay's part of the screen and its size in mm as the unit's own CarPlay works them out from the car's coding (below) | Lino's bench (BMW, 6.5" 800x480, 0.1.13): the coding read (`size=1 res=1 ar=22 mini=0 full=0`, `CID_DISP_AR` 1.07), 142x80 mm told to the iPhone, CarPlay on the screen; not in a car yet |
| iDrive bringing back its last source by itself early in a session (0.1.16, below) | **not tried yet** (bench or car) |
| CarPlay's arrows on the factory HUD (0.1.17, the HUD box of Entry Plus, below) | the same program and patch worked in zukica's X1 F48 (HUD); started by our service from 0.1.17: works in a car (BMW F32, reported by a user in issue #3; the bench has no HUD) |
| Volume bar over CarPlay (0.2.0, issue #4): Entertainment, Navigation or Phone call, with the car's level | works in a car (BMW F32, reported by a user in issue #4) |
| Previous / next keys under the radio to CarPlay while it plays (0.2.0) | works in a car (reported by a user in issue #6) |
| Music back after the ignition is switched off and on in the same session (0.2.0) | **not tried yet** |
| A new video decoder when the unit's one gives up, as with the reversing camera (0.2.0) | **not tried yet** |
| Steering wheel thumbwheel: next / previous track while CarPlay plays (0.2.1, issue #6) | tested on a PC only: **not tried yet** on a bench or in a car |
| Reverse gear: CarPlay steps aside every time R is engaged, not only the first (0.2.1, fix by zukica) | tested on a PC only: **not tried yet** on a bench or in a car |
| A failed audio open no longer removes the semaphore shared with BMW's players, a possible head unit restart (0.2.2) | tested against a copy of alsa-lib's calls only: **not tried yet** on a bench or in a car |
| A busy microphone is tried again instead of leaving Siri or the call without it (0.2.2) | tested on a PC only: **not tried yet** on a bench or in a car |
| A too long pairing message is refused instead of overwriting memory, and one oversized or self-repeating list from the phone can no longer use up the head unit's memory (0.2.3, fixes from nbt_carplay) | tested on a PC only: **not tried yet** on a bench or in a car |
| The first pairing no longer fails about one time in 128, when a key starts with a zero byte (0.2.3, fix from nbt_carplay) | tested on a PC only: **not tried yet** on a bench or in a car |
| Looking for the iPhone on USB no longer starts a program per device every second (0.2.3, idea from zukica) | tested on a PC only: **not tried yet** on a bench or in a car |
| After the phone, voice or MODE button the thumbwheel changes tracks again once the car's list has closed, instead of staying locked while you keep turning it (0.2.4, timings from oguzkarcan's EntryNav2-CarPlay) | tested on a PC only: **not tried yet** on a bench or in a car |
| HUD arrows: no more 15 s freeze in the middle of a route, and nothing left on the glass on arrival (0.2.4, the forwarder author's fix) | tested on a PC only: **not tried yet** on a bench or in a car |
| The music is no longer turned down while the iPhone holds a silent prompt stream open, as with its Phone app on the screen (0.2.4, fix from nbt_carplay) | tested on a PC only: **not tried yet** on a bench or in a car |
| When Siri is asked back and the microphone is still busy, its route is given back as soon as the voice has been played (0.2.4, idea from Jiraiya43's Android Auto) | tested on a PC only: **not tried yet** on a bench or in a car |
| A broken length in a video frame can no longer run past the frame (0.2.4) | tested on a PC only: **not tried yet** on a bench or in a car |
| The car muted with the audio knob pauses the iPhone's music, and it plays again when the sound is back (0.2.5) | tested on a PC only: **not tried yet** on a bench or in a car |
| Closing the camera / PDC view with the PDC button brings CarPlay back once out of R, instead of leaving an empty screen (0.2.6, issue #7) | tested on a PC only: **not tried yet** on a bench or in a car |
| MINI: the picture inside the round bezel, as the factory's (711 of 800 px, 1180 of 1280) | **not tried yet** (no MINI EntryEvo here); in 0.1.12 the bezel never reached the picture (the helper process that shows it did not get the margin), fixed |

### In a car

[zukica](https://github.com/zukica) ran `entry_carplay` in a BMW X1 F48 (EntryNav2 without Wi-Fi, software
`202003311616`, 1280x480 touchscreen, factory HUD, iPhone 13) and sent what was missing there (PR #1 and #2, his write-up:
[Entrynav2-wired-carplay-no-wifi-port](https://github.com/zukica/Entrynav2-wired-carplay-no-wifi-port)):

| | In his car |
|---|---|
| CarPlay session, picture, touchscreen, iDrive controller | works |
| Sound to the speakers (`--car-audio`): music under `0x315`, navigation prompts under `0x31A`, the radio built again at the end | works, once the source answers `RequestConnection 0xce5` and the audio stream manager `0xF3.08` is copied (his fix) |
| Siri's route `0x319` | refused by the car (ErrorAck `07 01 03 19`) |
| Steering wheel arrows: next / previous track; voice button: Siri | the arrows work; the voice button not tried |
| Reverse gear: CarPlay steps aside for the camera / PDC, comes back above 12 km/h | works |
| Route guidance to `127.0.0.1:42043` (UDP) for a HUD forwarder | works with his forwarder (a separate program) |
| Track title, artist and album on the cluster and the HUD (CurrentAudioFileInfo `0xC9D`) | works |

### Sound to the speakers

Without Wi-Fi the unit's own CarPlay program (`CARPLAY`) does not run, and with it goes the source the car's
ConnectionMaster connects to the speakers for CarPlay. With `--car-audio`, `entry_carplay` takes its place, as read in
the factory program (`src/cp_source_evo.c`):

- it registers as AuxiliaryInput `0x24` instance `0x70` (not when the factory `CARPLAY` runs, on a unit with Wi-Fi);
- it asks the ConnectionMaster (`0x03.00`) for CarPlay's routes as `CARPLAY` does: `0x315` for the music (on
  `entertainment`), `0x31A` for the prompts (on `carplay_alt`), `0x319` for Siri (on `tts`); a prompt or Siri whose
  route the car refuses (as `0x319` in zukica's car) goes to the music's output under `0x315`, asked for it if the
  music has not;
- it answers the car's RequestConnection (`0xce5`, ResultAck `[handle][requester][1]`), Allocate, DeAllocate and
  SourceActivity, the channels asked of the unit's audio stream manager (`SUP_AUDIO_STREAM_MGR`, `0xF3.08`, whose
  answers vmostd hands only to a copy of it);
- at the end it builds again the source the music took the place of; another source picked in iDrive is left alone
  and the iPhone is told;
- one exception, once a session (0.1.16; Jiraiya43's issue #393 and PR #411 in EntryNav2 Android Auto, written here
  from his description): iDrive brings its last source back by itself seconds after the phone came (his car: the
  phone's Bluetooth audio, the music stopped at each start). When `0x315` leaves within 30 s of the session's start
  with one new connection in its place, no phone call on CarPlay, no hand on the controller, the screen or a key in
  the last 5 s and none on iDrive since CarPlay last took the screen, `0x315` is asked again 2 s later (unless a hand
  comes meanwhile) and that source is the one built again at the end. A touch on iDrive's own screen, its favourite
  keys, the steering wheel's source key, a voice command and the audio knob do not reach `entry_carplay`: one of
  them used in those 30 s is taken for iDrive's own doing, the first time only;
- the sound is converted to the DSP's 44.1 kHz with a windowed sinc (`src/cp_resample.c`, measured in
  `tests/resample`).

The head unit's outputs are `dshare` devices: they share one semaphore with BMW's players. alsa-lib 1.0.27.2
removes it when an open fails because the channel is still held, the next program that closes its output then
aborts, and the unit restarts (found by the oguzkarcan project, its issue #51). `entry_carplay` refuses that removal
for itself (`src/cp_alsa_sem.c`, `tests/alsasem`): a failed open only releases the lock. Tried against a copy of
alsa-lib's semaphore calls, on the host and on ARM, **not** on a head unit.

A microphone that is busy when Siri or a call opens it is tried up to four more times, 500 ms apart.

The registration uses `vmostFblockRegister` of the unit's `libvmostclient.so.1`; without it nothing is sent.
`--audio-route-test S` tries it with a tone (under `0x315`, then under `0x31A`). While CarPlay is the source, the car
sends the steering wheel arrows (TrackInformation `0x434`) and the voice button (`0xcd3`) to it: next / previous track
and Siri. The thumbwheel does not come to the source: it is read from a copy of the steering wheel's controls
(ControlElementsMFL `0x15.02`, function `0xC30`, `src/cp_knob_evo.c`): one turn, one track. No track changes during a
call, or for 12 s after the wheel's phone, voice or MODE button (the wheel then scrolls iDrive's list on the cluster).
The voice button comes as iDrive's own message to the CarPlay source, as for the factory CarPlay: nothing
in iDrive's voice control is hooked (oguzkarcan's v0.4.2-beta.4 leaves the button to iDrive on software of 2018
and older because his hook into iDrive's voice listener could freeze the screen there; `entry_carplay` has no such
hook). iDrive asks it for the playing track (CurrentAudioFileInfo `0xC9D`), shown on the cluster and the HUD.

### Screen

The picture is as big as the unit's screen (`LayerManagerControl`): 800x480, 1280x480 or 1440x540. Its part of the
screen and its size in mm are worked out as the unit's own CarPlay program (`CARPLAY`, software `202402191339`) does,
from the car's coding (`src/cp_panel.c`):

- `3005 DISPLAY_PIP_CONFIG`: `CID_DISPLAY_SIZE` (6.5 counted as 6.45 inch, 8.8, 10.25), `CID_DISPLAY_RES` and
  `CID_DISP_AR`, the pixels' width to height (`ratio_1_00` or `ratio_1_07`);
- the panel: diagonal D in mm, r = ratio x width / height in pixels, height = sqrt(D^2 / (1 + r^2)),
  width = sqrt(D^2 - height^2);
- `3004 BAUREIHE` F54, F55, F56, F57 or F60 (the MINIs): the picture inside the round bezel, as the factory's: 711 of
  800 px (44 left out on the left, 45 on the right), 1180 of 1280 (50 on each side); the touches and the size told to
  the iPhone to match;
- `3000 CARPLAY_FULLSCREEN` not set: the factory's picture is narrower (800 of 1280, MINI 750); here CarPlay is always
  as wide as the factory's full screen one.

| Screen | `CID_DISP_AR` | BMW | MINI |
|---|---|---|---|
| 6.5" 800x480 | 1.00 / 1.07 | 140x84 / 142x80 mm | 711 px: 124x84 / 126x80 mm |
| 8.8" 1280x480 | 1.00 / 1.07 | 209x78 / 210x73 mm | 1180 px: 192x78 / 194x73 mm |
| 10.25" 1440x540 | 1.00 / 1.07 | 243x91 / 245x86 mm | (none) |

The iDrive plugin reads these values from iDrive's variant server (the same table of coding features as the brand,
`hmiapp/cp_coding.hpp`) into `/var/local/data/EntryCarPlay/screen-coding`; the service passes it as `--cid`. Without
it, the panels' table (142x85, 209x78, 244x91 mm) and, with the brand MINI, the factory's MINI picture.

While iDrive's incoming call popup is up (`hmi.graphicalContext` 510, from oguzkarcan's #12) and in reverse gear,
CarPlay steps aside, so the controller answers or declines the call in iDrive only.

## What the release installs

The archive `entry-carplay-VERSION-armhf.tar` holds the files at the paths they take on the head unit, with
`MD5SUMS` and `VERSION`:

- `/opt/entry-carplay/entry_carplay`: the receiver;
- `/opt/entry-carplay/entry-carplay-supervisor`: BusyBox `sh`; waits for an Apple device, keeps the unit's own
  iPhone service (DDPServer) away from it while CarPlay runs (a udev rule in RAM), runs `entry_carplay`, gives the
  iPhone back to the unit when CarPlay ends; three failed starts in a row and the iPhone is left to the unit until it
  is unplugged (unplugged: no iPhone for 3 s in a row, as the unit enumerates a given-back iPhone again in well under a
  second); the authentication chip, which the unit's own iAP2 may be reading at a plug-in, asked again for up to 5 s;
  logs in `/tmp/entry-carplay`, the last three sessions kept in `/var/local/data/EntryCarPlay/logs`;
- `/etc/systemd/system/entry-carplay.service`, wanted by `multi-user.target`;
- `/opt/hmi/data/ro/Plugins/EntryCarPlayDW/`: the iDrive plugin of the Media menu's "Apple CarPlay" row (`hmiapp`,
  PolyForm Noncommercial 1.0.0, its licence in the archive as `LICENSE-PolyForm-Noncommercial.md`);
- `/opt/entry-carplay/entryevo-guidance-forwarder` (from 0.1.17): the HUD arrows' program (below), a separate program
  under the PolyForm Noncommercial 1.0.0, its notices in the archive as `NOTICE-HUD.md`. Installed always, run only
  with the file `/var/local/data/EntryCarPlay/hud` (Entry Plus's HUD box, off by default).

Data: `/var/local/data/EntryCarPlay` (`oem`: `bmw` or `mini` for the car icon; `screen-coding`: the screen's coding,
from the iDrive plugin; `state`: the pairing). `/` is made
writable only while the files are copied. No factory file of the unit is changed. Jiraiya43's Android Auto leaves Apple
devices alone and CarPlay takes only them: one phone each.

## CarPlay's arrows on the factory HUD

CarPlay's route guidance (Apple Maps, Google Maps and other apps that give it) on the factory head-up display, for cars
that have one: arrow, distance, street, lanes. `entry_carplay` asks the iPhone for the route guidance and sends its
messages, raw, over UDP to `127.0.0.1:42043`; the drawing is done by a separate program, Stratosphere08's
[entryevo-entrynav2-carplay-HUD](https://github.com/Stratosphere08/entryevo-entrynav2-carplay-HUD) forwarder with
zukica's patch that makes it listen on that port (`hud/`, built by `hud/build.sh` from fixed commits; zukica's
write-up: [Entrynav2-wired-carplay-no-wifi-port](https://github.com/zukica/Entrynav2-wired-carplay-no-wifi-port)).
It opens the unit's own `libvmostclient.so`, looks for the HUD (`0x82/0x00`) and the 6WB cluster (`0x82/0x02`) on the
MOST bus, draws on them, steps aside while the car's own navigation guides, and clears what it drew when the guidance
ends or it stops. It worked in zukica's X1 F48 with the factory HUD; Stratosphere08 made it on a MINI F54.

It is in the archive from 0.1.17 and runs only when the HUD box was ticked in Entry Plus (the file
`/var/local/data/EntryCarPlay/hud`): the supervisor keeps it running beside CarPlay, starts it again 10 s after it
ends, and leaves it off until the next start of the service after 5 runs in a row shorter than 60 s. Its log:
`/tmp/entryevo-guidance-forwarder.log` (RAM, 256 KB at most), copied with the others by the menu's "Copy logs to USB
stick". Without the box nothing changes: the route guidance goes to the port and nobody reads it. PolyForm
Noncommercial 1.0.0, free, never for commercial use (`hud/NOTICE-HUD.md`).

## Options of `entry_carplay`

| Option | What it does | What it changes on the head unit |
|---|---|---|
| `--scan` | Lists the Apple device, its configurations and the drivers on its interfaces | Nothing |
| `--stop-after acp` | Opens `/dev/i2c-<bus>` (default 0) at the address (default 0x10), reads the chip's version and certificate | Nothing (register reads; no signature) |
| `--stop-after usb` / `iap2` / `net` / `airplay` / `video` | Stops after that step | The iPhone's USB configuration (until it is unplugged); `iap2` and later: the pairing keys in the state directory |
| `--display` | CarPlay's picture on the unit's screen (its own `libxsvideo`, `LayerManagerControl`) | A layer of the screen while it runs |
| `--touch`, `--knob` | Touchscreen and iDrive controller to CarPlay | A firewall rule while CarPlay is on screen (removed at the end) |
| `--alsa-out NAME`, `--alsa-mic NAME` | Sound and microphone on the unit's ALSA devices | Nothing |
| `--car-audio` | CarPlay's sound on the car's routing (see above) | vMOST: the block 0x24.0x70 registered and the routes asked while it runs, all given back at the end |
| `--audio-route-test S` | The bench test of the above, with a tone | The same, for S seconds and a few more |
| `--no-audio` | CarPlay offers no sound (no audio features, formats or latencies): the iPhone keeps it on Bluetooth | Nothing |
| `--ui DIR` | State and control files for the iDrive menu | RAM only |
| `--oem bmw\|mini` | The car icon in CarPlay | Nothing |
| `--cid "size=S res=R ar=A mini=M full=F"` | The screen's coding as the iDrive plugin read it: CarPlay's part of the screen and its mm as the factory's | Nothing |
| `--udev-hold` | Keeps the unit's `99-ipod.rules` from putting the iPhone back into its iPod configuration while it runs | RAM only, undone at the end |
| `--state DIR` | Where the pairing is kept (default `/tmp/entry-cp/state`, RAM) | That folder |
| `--vmost-watch S`, `--input-probe S`, `--audio-test S`, `--touch-sniff S` | Read-only probes for the development | Nothing |

## The iDrive menu row (`hmiapp/`)

An iDrive app (a plugin of `HmiMain3D`) for an "Apple CarPlay" row in the Media menu, next to Android Auto's: it shows
CarPlay again, and holds the options (start with the iPhone, car icon); at its start it writes the brand and the
screen's coding as iDrive has it, for the service. In reverse gear (CDS `driving.gear`) it moves
CarPlay aside for iDrive's camera and PDC, and back once the car goes faster than 12 km/h (zukica). It is a separate program, built on Jiraiya43's
iDrive app framework, under the PolyForm Noncommercial License 1.0.0 (`hmiapp/README.md`). Installed in
`/opt/hmi/data/ro/Plugins/EntryCarPlayDW`. It worked on the bench under its earlier name and folder
(`Plugins/EntryCarPlay`); the renamed one and a car are not tried yet.

## Build

```
pip install ziglang          # zig (cross compiler for arm-linux-gnueabihf, glibc 2.15 symbols)
make deps                    # lwIP, Monocypher, Mbed TLS at fixed versions
make && make check           # build/arm/entry_carplay
make test                    # host tests
(cd hmiapp && sh build.sh SDK OUT)         # the iDrive plugin (see hmiapp/README.md)
sh hud/build.sh                            # the HUD arrows' program (hud/build/entryevo-guidance-forwarder)
python3 tools/package_release.py VERSION dist OUT   # dist/entry-carplay-VERSION-armhf.tar and its .sha256
```

## License

GPL-3.0-only. See [NOTICE.md](NOTICE.md). The iDrive plugin (`hmiapp/`) and the HUD arrows' program (`hud/`) are
separate programs under the PolyForm Noncommercial 1.0.0 (`hmiapp/README.md`, `hud/NOTICE-HUD.md`). Apple, CarPlay and iPhone are trademarks of Apple Inc.; BMW and MINI are
trademarks of BMW AG. Not affiliated with or endorsed by either.
