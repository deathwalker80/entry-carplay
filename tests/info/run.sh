#!/bin/sh
# AirPlay /info, host: with the sound offered (as the RAM test's session) and with --no-audio (the sound on Bluetooth)
set -e
cd "$(dirname "$0")/../.."
[ -f build/host/tls/library/libmbedcrypto.a ] || make test >/dev/null
mkdir -p build/host/info
cc -O1 -g -Wall -Wextra -std=gnu99 -D_GNU_SOURCE -Isrc -Ideps/monocypher/src -Ideps/monocypher/src/optional \
    -Ibuild/host/tls/include -Ideps/mbedtls-3.6.7/include \
    src/test_airplay_host.c tests/info/stubs.c src/cp_airplay.c src/cp_audio.c src/cp_resample.c src/cp_alsa_evo.c \
    src/cp_crypto.c src/cp_util.c src/cp_net_posix.c src/cp_bplist.c src/cp_input.c src/cp_screen.c src/cp_mic.c \
    deps/monocypher/src/monocypher.c deps/monocypher/src/optional/monocypher-ed25519.c \
    build/host/tls/library/libmbedcrypto.a -pthread -ldl -lm -o build/host/info/test_airplay_host
python3 -I tests/info/test_info.py build/host/info/test_airplay_host
