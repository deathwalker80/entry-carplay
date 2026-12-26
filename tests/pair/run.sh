#!/bin/sh
# pairing: SRP leading zero bytes and the pair-verify length check (host, AddressSanitizer)
set -e
cd "$(dirname "$0")/../.."
T=build/host/tls
L=$T/library
mkdir -p build/host/pair
if [ ! -f $L/libmbedcrypto.a ]; then
    test -d $T || cp -r deps/mbedtls-3.6.7 $T
    make -C $L CFLAGS=-O2 libmbedcrypto.a >build/host/tls.log 2>&1
fi
# the group's prime, taken from cp_crypto.c itself
sed -n '/^static const char N_HEX\[\] =$/,/";$/p' src/cp_crypto.c | sed '1d;s/;$//' >build/host/pair/n_hex.inc
M=deps/monocypher/src
B=deps/mbedtls-3.6.7/library   # ChaCha20 compiled here too: AddressSanitizer does not see writes made inside the library
cc -O1 -g -w -std=gnu99 -D_GNU_SOURCE -fsanitize=address \
    -Ibuild/host/pair -Isrc -Isrc/lwip_port -Ideps/lwip/src/include -I$M -I$M/optional -Ideps/mbedtls-3.6.7/include \
    tests/pair/test_pair.c tests/pair/stubs.c src/cp_crypto.c src/cp_util.c $M/monocypher.c $M/optional/monocypher-ed25519.c $B/chacha20.c $B/chachapoly.c $B/poly1305.c \
    $L/libmbedcrypto.a -pthread -o build/host/pair/test_pair
ASAN_OPTIONS=detect_leaks=0 ./build/host/pair/test_pair
