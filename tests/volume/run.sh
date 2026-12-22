#!/bin/sh
# the volume bar's logic and drawing (host)
set -e
cd "$(dirname "$0")/../.."
mkdir -p build/host/volume
cc -O1 -g -Wall -Wextra -std=gnu99 -D_GNU_SOURCE -Isrc tests/volume/test_volume.c src/cp_volume.c -o build/host/volume/test_volume
./build/host/volume/test_volume "$@"
