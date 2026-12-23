# Notices

entry_carplay is a port of `nbt_carplay` (wired CarPlay on the original BMW NBT) to the BMW EntryNav2 / EntryEvo
head unit (Linux, ARMv7).

## Authors and origin

- `nbt_carplay` (everything in `src/` except the files named below): Copyright (C) 2026 Valentin Radu
  <valentin.radu@valinet.ro>, from valinet's fork of nbt-android-auto, as kept in
  [JayJay3071/nbt-android-auto](https://github.com/JayJay3071/nbt-android-auto) (`src/carplay/`, commit recorded in
  `upstream/JAYJAY3071_COMMIT`). The QNX `cp_usb.c` / `cp_usb.h` it replaces are kept in `upstream/` for reference.
- The EntryEvo port: Copyright (C) 2026 DeathWalkeR. New files: `src/cp_usb_linux.c`, `src/cp_usb.h` (Linux),
  `src/test_usb_desc.c`, `Makefile`, `tools/prepare_deps.py`, `tools/check_elf.py`. Changed files carry a
  "Modified 2026 by DeathWalkeR" line under their copyright line, saying what changed.
- `tools/mbedtls_legacy_time.py` and `tools/mbedtls_empty_name.py`: from nbt-android-auto (GPL-3.0-only), unchanged.

## License

GNU General Public License version 3 only (`LICENSE-GPL-3.0.txt`, `SPDX-License-Identifier: GPL-3.0-only`).
The additional permissions that Valentin Radu gave for the NBT's own libraries and for nbt-android-auto's binary
releases are not carried over: they name the NBT and that project.

This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied
warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.

## The head unit's own libraries (not shipped, opened at run time)

`src/cp_display_evo.c` (`--display`, `--show`) opens the EntryEvo's own `libxsvideo.so.4`, `libdrm.so.2` and
`libdrm_omap.so.1` with `dlopen`, and runs its `/usr/bin/LayerManagerControl`. None of them is part of this project.
What is used of their interfaces was checked on the bench's own copy of `libxsvideo.so.4.1.3`; the description of
these interfaces in Jiraiya43's public project entrynav2-android-auto (PolyForm Noncommercial 1.0.0) was read as
documentation only: no code of that project is included.

## The touchscreen (`src/cp_touch_evo.c`, `--touch`, `--touch-probe`)

The layout of the touchscreen's UDP datagrams (port 30567) and the way of taking them from the head unit's HMI with a
connected socket come from the description in Jiraiya43's entrynav2-android-auto notes (`platform/evo_touch.hpp`,
`platform/evo_touch_frame.hpp`), read as documentation only: no code of that project is included. The CarPlay touch
HID device (report descriptor of two contacts, report layout, display features 0x08 and primary input device 1)
follows xcertplay's `AirPlayHid.kt` (GPL-3.0), written again in C here.

## The iDrive controller (`src/cp_knob_evo.c`, `--knob`, `--knob-probe`, `--input-probe`)

`src/cp_knob_evo.c` opens the EntryEvo's own `libvmostclient.so.1` with `dlopen` (not part of this project). Its
functions, vmostd's socket, the message layout, the library's behaviour when the connection breaks, vmostd's
function filter and the two controller protocols (CCS35up and the older CCS) come from Jiraiya43's
entrynav2-android-auto notes (`platform/vmost_client.hpp`, `evo_knob.hpp`, `evo_ccs.hpp`), read as documentation
only: no code of that project is included.

## The sound (`src/cp_alsa_evo.c`, `--alsa-out`, `--alsa-mic`, `--audio-level`, `--audio-test`)

`src/cp_alsa_evo.c` opens the EntryEvo's own `libasound.so.2` with `dlopen` (not part of this project); the names of
its outputs and inputs are those of the head unit's `/etc/asound.conf`. That BMW's CarPlay plays its media on
"entertainment" and that the car's routing (FBlock 0x03 ConnectionMaster, its table 0xC03) decides what is heard come
from Jiraiya43's entrynav2-android-auto notes (`platform/evo_audio_out.hpp`, `audio_routes.hpp`, `evo_mic.hpp`), read
as documentation only: no code of that project is included. Here the routing table is only read.

`assets/prova-schermo.h264`: a 4 s test clip (colour bars and the text "Entry CarPlay Test"), made for this project
with ffmpeg (`smptehdbars` source, libx264).

## The volume bar, the radio panel's keys, the decoder (`src/cp_volume.c`, `src/cp_volume_wl.c`)

The code is this project's. Facts about the car's messages and behaviour come from the notes and public changes of:
[NBT-AAD](https://github.com/Sq00ky/Supra-iDrive6-Android-Auto) and
[Jiraiya43](https://github.com/Jiraiya43/EntryNav2-Android-Auto) (the volume level `20.00.C08`, the bar's three words
and size, the route refused with the ignition off, the decoder that gives up),
[oguzkarcan](https://github.com/oguzkarcan/EntryNav2-CarPlay) (the radio panel's keys `15.0C.C07`). No code of theirs.
The thumbwheel (`src/cp_knob_evo.c`, ControlElementsMFL `15.02`: `0xC30` and the list buttons) follows Jiraiya43's
public change #464, read as documentation only: no code of that project is included.
The three words are drawn from DejaVu Sans (Bitstream Vera licence).

## Reverse gear (`hmiapp/cp_app.cpp`, `tests/plugin/`)

The fix for CarPlay staying over the camera from the second time R is engaged, and its host test, are
[zukica](https://github.com/zukica)'s (pull request #5).

## Third-party software (fetched by `tools/prepare_deps.py`, fixed versions, not in this repository)

- lwIP 2.2.1 (BSD-3-Clause), tag `STABLE-2_2_1_RELEASE`, commit `77dcd25a72509eb83f72b033d219b1d40cd8eb95`
- Monocypher 4.0.2 (BSD-2-Clause or CC0-1.0), tag `4.0.2`, commit `0d85f98c9d9b0227e42cf795cb527dff372b40a4`
- Mbed TLS 3.6.7 (Apache-2.0 or GPL-2.0-or-later), release archive SHA-256
  `a7e8bcbec0e6f761b4af24f25677626b35f762f68eef79c08677a363212d11f6`, with the two `x509.c` patches above and
  `MBEDTLS_HAVE_ASM`, `MBEDTLS_AESNI_C`, `MBEDTLS_PADLOCK_C` turned off.

Apple, CarPlay and iPhone are trademarks of Apple Inc. BMW and MINI are trademarks of BMW AG. This project is not
affiliated with or endorsed by either.
