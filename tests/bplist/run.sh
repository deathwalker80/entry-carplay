#!/bin/sh
# the property list decoder against hostile input (host, AddressSanitizer)
set -e
cd "$(dirname "$0")/../.."
mkdir -p build/host/bplist
cc -O1 -g -Wall -Wextra -std=gnu99 -D_GNU_SOURCE -fsanitize=address -Isrc tests/bplist/test_bplist.c src/cp_bplist.c \
    -o build/host/bplist/test_bplist
ASAN_OPTIONS=detect_leaks=0 timeout 60 ./build/host/bplist/test_bplist
