#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
out="$(mktemp /tmp/opencode/tinywav-host-tests.XXXXXXXX)"
adapter="$(mktemp /tmp/opencode/tinywav-adapter-tests.XXXXXXXX)"
trap 'rm -f "$out" "$adapter"' EXIT
g++ -std=c++11 -Wall -Wextra -Werror -pedantic -O1 -g \
  -fsanitize=address,undefined -fno-omit-frame-pointer \
  TinyPcmWav.cpp tests/host_tests.cpp -o "$out"
"$out" ../../assets/sd/audio/alarm.wav
g++ -std=c++11 -Wall -Wextra -Werror -pedantic -O1 -g \
  -fsanitize=address,undefined -fno-omit-frame-pointer \
  -DARDUINO_ARCH_ESP32 -Itests/stubs \
  TinyPcmWav.cpp TinyWavEsp32.cpp tests/adapter_tests.cpp -o "$adapter"
"$adapter"
