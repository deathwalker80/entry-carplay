#!/bin/sh
# cp_audio.c with the car's routing (--car-audio), host: needs make test's host Mbed TLS (build/host/tls)
set -e
cd "$(dirname "$0")/../.."
[ -f build/host/tls/library/libmbedcrypto.a ] || make test >/dev/null
mkdir -p build/host/audio
cc -O1 -g -Wall -Wextra -std=gnu99 -shared -fPIC tests/alsa/fake_asound.c -o build/host/audio/libasound.so.2
cc -O1 -g -Wall -Wextra -std=gnu99 -D_GNU_SOURCE -Isrc -Ideps/monocypher/src -Ideps/monocypher/src/optional \
    -Ibuild/host/tls/include -Ideps/mbedtls-3.6.7/include \
    tests/audio/test_audio_car.c src/cp_audio.c src/cp_resample.c src/cp_alsa_evo.c src/cp_crypto.c src/cp_util.c \
    src/cp_net_posix.c src/cp_bplist.c deps/monocypher/src/monocypher.c deps/monocypher/src/optional/monocypher-ed25519.c \
    build/host/tls/library/libmbedcrypto.a -pthread -ldl -lm -o build/host/audio/test_audio_car
LD_LIBRARY_PATH=build/host/audio ./build/host/audio/test_audio_car
LD_LIBRARY_PATH=build/host/audio ./build/host/audio/test_audio_car siri
LD_LIBRARY_PATH=build/host/audio ./build/host/audio/test_audio_car mic
