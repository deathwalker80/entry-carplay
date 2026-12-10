#!/bin/sh
set -e
cd "$(dirname "$0")"
cc -Wall -Wextra -O2 -pthread -o /tmp/test_ui test_ui.c ../../src/cp_ui.c
/tmp/test_ui
