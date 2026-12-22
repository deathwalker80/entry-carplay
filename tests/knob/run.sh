#!/bin/sh
# the controller reader against a fake libvmostclient.so.1 (host)
set -e
cd "$(dirname "$0")/../.."
mkdir -p build/host/knob
cc -O1 -g -Wall -Wextra -std=gnu99 -shared -fPIC tests/knob/fake_vmost.c -o build/host/knob/libvmostclient.so.1
cc -O1 -g -Wall -Wextra -std=gnu99 -D_GNU_SOURCE -Isrc tests/knob/test_knob_live.c src/cp_knob_evo.c src/cp_source_evo.c src/cp_volume.c -pthread -ldl \
    -o build/host/knob/test_knob_live
LD_LIBRARY_PATH=build/host/knob ./build/host/knob/test_knob_live
