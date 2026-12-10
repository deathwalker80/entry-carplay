#!/bin/sh
# CarPlay's sound source for the car (cp_source_evo.c), host
set -e
cd "$(dirname "$0")/../.."
mkdir -p build/host/source
cc -O1 -g -Wall -Wextra -Werror -std=gnu99 -D_GNU_SOURCE -Isrc tests/source/test_source.c src/cp_source_evo.c -o build/host/source/test_source
./build/host/source/test_source
