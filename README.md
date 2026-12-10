# entry-carplay

Wired Apple CarPlay for the BMW / MINI **EntryNav2 (EntryEvo)** head unit, through its own USB port and its own Apple
authentication chip, **without the factory CarPlay, without FSC and without Wi-Fi**. `entry_carplay` is a port of
`nbt_carplay` by Valentin Radu (wired CarPlay on the original NBT, see [NOTICE.md](NOTICE.md)) from QNX to the
EntryEvo's Linux.

Installed with [Entry Plus](https://github.com/deathwalker80/entry-plus) (Windows, over the ENET cable), alone or
together with Jiraiya43's [EntryNav2 Android Auto](https://github.com/Jiraiya43/EntryNav2-Android-Auto): Entry Plus
downloads the release archives of this repository.

## Status

**Experimental, never used in a car.** Tried on a bench EntryEvo (software `202402191339`, 800x480 touchscreen, iDrive
controller, no Wi-Fi), with an iPhone over the USB cable:

| | Bench result |
|---|---|
| Pairing, iAP2 with the unit's Apple chip (i2c-0, 0x10), CarPlay session | works |
| CarPlay's picture on the unit's screen | works |
| Touchscreen | works (the touches go to CarPlay only while it is on screen) |
| iDrive controller (turn, push, MENU) | works |
| Car icon in CarPlay (BMW or MINI): back to iDrive; controller held 2 s: back to CarPlay | works |
| iPhone given back to the unit at the end (its own music over USB works again, no cable unplugged) | works |
| **Sound to the speakers** | **not yet**: the streams are played on the unit's own ALSA outputs, but the car's audio routing does not send them to the speakers yet |
| Microphone (Siri, calls) | not tried (the bench has no microphone) |
| The installed service (starts CarPlay when the iPhone is plugged in, after every start of the unit) | tried on a simulated unit only |

## What the release installs

The archive `entry-carplay-VERSION-armhf.tar` holds the files at the paths they take on the head unit, with
`MD5SUMS` and `VERSION`:

- `/opt/entry-carplay/entry_carplay`: the receiver;
- `/opt/entry-carplay/entry-carplay-supervisor`: BusyBox `sh`; waits for an Apple device, keeps the unit's own
  iPhone service (DDPServer) away from it while CarPlay runs (a udev rule in RAM), runs `entry_carplay`, gives the
  iPhone back to the unit when CarPlay ends; three failed starts in a row and the iPhone is left to the unit until it
  is unplugged; logs in `/tmp/entry-carplay`, the last three sessions kept in `/var/local/data/EntryCarPlay/logs`;
- `/etc/systemd/system/entry-carplay.service`, wanted by `multi-user.target`.

Data: `/var/local/data/EntryCarPlay` (`oem`: `bmw` or `mini` for the car icon; `state`: the pairing). `/` is made
writable only while the files are copied. No factory file of the unit is changed. Jiraiya43's Android Auto leaves Apple
devices alone and CarPlay takes only them: one phone each.

## Options of `entry_carplay`

| Option | What it does | What it changes on the head unit |
|---|---|---|
| `--scan` | Lists the Apple device, its configurations and the drivers on its interfaces | Nothing |
| `--stop-after acp` | Opens `/dev/i2c-<bus>` (default 0) at the address (default 0x10), reads the chip's version and certificate | Nothing (register reads; no signature) |
| `--stop-after usb` / `iap2` / `net` / `airplay` / `video` | Stops after that step | The iPhone's USB configuration (until it is unplugged); `iap2` and later: the pairing keys in the state directory |
| `--display` | CarPlay's picture on the unit's screen (its own `libxsvideo`, `LayerManagerControl`) | A layer of the screen while it runs |
| `--touch`, `--knob` | Touchscreen and iDrive controller to CarPlay | A firewall rule while CarPlay is on screen (removed at the end) |
| `--alsa-out NAME`, `--alsa-mic NAME` | Sound and microphone on the unit's ALSA devices | Nothing |
| `--oem bmw\|mini` | The car icon in CarPlay | Nothing |
| `--udev-hold` | Keeps the unit's `99-ipod.rules` from putting the iPhone back into its iPod configuration while it runs | RAM only, undone at the end |
| `--state DIR` | Where the pairing is kept (default `/tmp/entry-cp/state`, RAM) | That folder |
| `--vmost-watch S`, `--input-probe S`, `--audio-test S` | Read-only probes for the development | Nothing |

## Build

```
pip install ziglang          # zig (cross compiler for arm-linux-gnueabihf, glibc 2.15 symbols)
make deps                    # lwIP, Monocypher, Mbed TLS at fixed versions
make && make check           # build/arm/entry_carplay
make test                    # host tests
python3 tools/package_release.py VERSION   # dist/entry-carplay-VERSION-armhf.tar and its .sha256
```

## License

GPL-3.0-only. See [NOTICE.md](NOTICE.md). Apple, CarPlay and iPhone are trademarks of Apple Inc.; BMW and MINI are
trademarks of BMW AG. Not affiliated with or endorsed by either.
