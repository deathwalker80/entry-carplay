#!/bin/sh
# The HUD arrows' program (entryevo-guidance-forwarder) for the EntryEvo, built from its authors' sources at fixed
# commits, with zukica's patch for entry_carplay (hud/udp-42043-input.patch) and the forwarder author's own later fix
# (hud/freeze-arrival.patch). Not part of entry_carplay: PolyForm
# Noncommercial 1.0.0, see hud/NOTICE-HUD.md. Output: hud/build/entryevo-guidance-forwarder (ARM 32-bit, GLIBC 2.4).
#
#   Stratosphere08/entryevo-entrynav2-carplay-HUD  a831050  (the forwarder; the commit zukica's patch applies to)
#   nivanikov/EntryNav2-CarPlay-Cluster            ffee205  (rgd/iap2_rgd.c, the iAP2 route guidance parser)
#
# Needs git and zig 0.17.1 (pip install ziglang, or ZIG=/path/to/zig).
set -eu
H=$(cd "$(dirname "$0")" && pwd)
B=$H/build
FWD_REPO=https://github.com/Stratosphere08/entryevo-entrynav2-carplay-HUD
FWD_COMMIT=a831050f47dcedabeaeca2084508088838c9c587
RGD_REPO=https://github.com/nivanikov/EntryNav2-CarPlay-Cluster
RGD_COMMIT=ffee205de7e48e8f72d490932660980b35f077a2
TARGET=arm-linux-gnueabihf.2.15
ZIG=${ZIG:-$(python3 -c "import ziglang, os; print(os.path.join(os.path.dirname(ziglang.__file__), 'zig'))" 2>/dev/null || echo zig)}

fetch() {   # repo commit dir: the whole history (the commits are short ones), then exactly that commit
    if [ ! -d "$3/.git" ]; then
        rm -rf "$3"
        git clone -q "$1" "$3"
    fi
    git -C "$3" checkout -q --detach "$2"
    git -C "$3" reset -q --hard "$2"
    git -C "$3" clean -q -fdx
    [ "$(git -C "$3" rev-parse HEAD)" = "$2" ] || { echo "$3: not at $2" >&2; exit 1; }
}

mkdir -p "$B"
fetch "$FWD_REPO" "$FWD_COMMIT" "$B/forwarder"
fetch "$RGD_REPO" "$RGD_COMMIT" "$B/cluster"
git -C "$B/forwarder" apply "$H/udp-42043-input.patch"
git -C "$B/forwarder" apply "$H/freeze-arrival.patch"
S=$B/forwarder/src
R=$B/cluster/rgd
"$ZIG" cc -target $TARGET -std=c11 -Wall -Wextra -Werror -pedantic -Os -I"$R" -c "$R/iap2_rgd.c" -o "$B/iap2_rgd.o"
"$ZIG" c++ -target $TARGET -std=c++11 -Wall -Wextra -Werror -pedantic -Os -pthread -I"$S" -I"$R" \
    "$S/entryevo_guidance_forwarder.cpp" "$S/entryevo_guidance_udp.cpp" "$S/guidance_datagram.cpp" \
    "$S/f54_most_sink.cpp" "$S/f54_most_controller.cpp" "$S/f54_most.cpp" "$S/entryevo_vmost.cpp" "$S/f54_hud.cpp" \
    "$S/acquisition_session.cpp" "$S/guidance_model.cpp" "$S/rgd_guidance_adapter.cpp" "$B/iap2_rgd.o" \
    -ldl -o "$B/entryevo-guidance-forwarder"
python3 "$B/forwarder/tools/inspect_elf.py" "$B/entryevo-guidance-forwarder" | grep -e '^sha256=' -e '^class=' -e '^version='
