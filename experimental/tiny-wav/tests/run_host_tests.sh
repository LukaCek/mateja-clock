#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
out="$(mktemp /tmp/tinywav-host-tests.XXXXXXXX)"
trap 'rm -f "$out"' EXIT
g++ -std=c++11 -Wall -Wextra -Werror -pedantic -O1 -g \
  -fsanitize=address,undefined -fno-omit-frame-pointer \
  TinyPcmWav.cpp tests/host_tests.cpp -o "$out"
"$out"
