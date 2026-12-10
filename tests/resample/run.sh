#!/bin/sh
# sample-rate conversion (cp_resample.c), host
set -e
cd "$(dirname "$0")/../.."
mkdir -p build/host/resample
cc -O2 -g -Wall -Wextra -Werror -std=gnu99 -D_GNU_SOURCE -Isrc tests/resample/test_resample.c src/cp_resample.c -lm -o build/host/resample/test_resample
./build/host/resample/test_resample
