#!/bin/sh
# cp_alsa_evo.c against a fake libasound.so.2 (host)
set -e
cd "$(dirname "$0")/../.."
mkdir -p build/host/alsa
cc -O1 -g -Wall -Wextra -std=gnu99 -shared -fPIC tests/alsa/fake_asound.c -o build/host/alsa/libasound.so.2
cc -O1 -g -Wall -Wextra -std=gnu99 -D_GNU_SOURCE -Isrc tests/alsa/test_alsa_live.c src/cp_alsa_evo.c -pthread -ldl \
    -o build/host/alsa/test_alsa_live
LD_LIBRARY_PATH=build/host/alsa ./build/host/alsa/test_alsa_live
