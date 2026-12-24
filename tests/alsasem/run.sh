#!/bin/sh
# the shared semaphore kept through a failed ALSA open (host; WITHOUT=1 shows what happens without cp_alsa_sem.c)
set -e
cd "$(dirname "$0")/../.."
mkdir -p build/host/alsasem
cc -O1 -g -Wall -Wextra -std=gnu99 -D_GNU_SOURCE -shared -fPIC tests/alsasem/fake_alsa.c -o build/host/alsasem/libfake_alsa.so
cc -O1 -g -Wall -Wextra -std=gnu99 -D_GNU_SOURCE tests/alsasem/test_alsa_sem.c ${WITHOUT-src/cp_alsa_sem.c} -ldl \
    -o build/host/alsasem/test_alsa_sem
./build/host/alsasem/test_alsa_sem "$PWD/build/host/alsasem/libfake_alsa.so"
