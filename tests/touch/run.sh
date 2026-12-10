#!/bin/sh
# live touch test on the host's loopback (root: packet socket)
set -e
cd "$(dirname "$0")/../.."
mkdir -p build/host
cc -O1 -g -Wall -Wextra -std=gnu99 -D_GNU_SOURCE -Isrc tests/touch/test_touch_live.c src/cp_touch_evo.c -pthread -o build/host/test_touch_live
./build/host/test_touch_live
NOREUSE=1 ./build/host/test_touch_live
