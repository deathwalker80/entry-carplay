#!/bin/sh
# Host test of the iDrive plugin's reverse gear (Linux, g++). Uses /tmp/entry-carplay, as the head unit does.
set -eu
cd "$(dirname "$0")"
O=$(mktemp -d)
trap 'rm -rf "$O"' EXIT
g++ -std=gnu++0x -O1 -g -Wall -Wextra -D_GNU_SOURCE test_reverse.cpp -o "$O/test_reverse" -ldl -lrt -lpthread
"$O/test_reverse"
