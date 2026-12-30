#!/usr/bin/env bash
set -euo pipefail
ROOT="$(git -C "$(dirname "$0")" rev-parse --show-toplevel)"
SOURCE="${MATEJA_UI_SOURCE_ROOT:-$ROOT}"
LIBDEPS="${MATEJA_GFX_LIBDEPS:-$ROOT/.pio/libdeps/cyd_tiny_wav_development}"
OUT="${1:-$ROOT/.ui-render}"
mkdir -p "$OUT"
GFX="$LIBDEPS/Adafruit GFX Library"
U8="$LIBDEPS/U8g2_for_Adafruit_GFX/src"
for file in "$GFX/Adafruit_GFX.cpp" "$U8/U8g2_for_Adafruit_GFX.cpp" "$U8/u8g2_fonts.c"; do
  test -f "$file" || { echo "Missing dependency: $file; build normal CYD firmware or set MATEJA_GFX_LIBDEPS" >&2; exit 1; }
done
PY="${PYTHON:-python3}"
"$PY" "$ROOT/tests/ui_render/extract_setup.py" "$SOURCE/src/SetupPortal.cpp" "$OUT/setup_render.cpp"
# Copies preserve the exact production screen declarations while resolving
# their hardware-dependent quoted service includes to host fixtures.
mkdir -p "$OUT/headers"
cp "$SOURCE/include/MessageScreens.h" "$SOURCE/include/HomeScreen.h" "$OUT/headers/"
"$PY" "$ROOT/tests/ui_render/extract_main.py" "$SOURCE/src/main.cpp" "$OUT/main_render.inc"
cc -O2 -ffunction-sections -fdata-sections -I"$U8" -c "$U8/u8g2_fonts.c" -o "$OUT/fonts.o"
EXTRA=()
if [[ "${MATEJA_UI_SANITIZE:-0}" == 1 ]]; then EXTRA+=(-fsanitize=address,undefined -fno-omit-frame-pointer); fi
if grep -q "setNetworkHint" "$SOURCE/include/SoundSettingsScreen.h"; then EXTRA+=(-DMATEJA_UI_ACCEPTANCE_119); fi
g++ "${EXTRA[@]}" -std=c++17 -O2 -DARDUINO=100 -ffunction-sections -fdata-sections \
  -I"$OUT/headers" -I"$OUT" -I"$ROOT/tests/ui_render/stubs" -I"$SOURCE/include" -I"$GFX" -I"$U8" \
  "$ROOT/tests/ui_render/render.cpp" "$SOURCE/src/AlarmScreens.cpp" "$SOURCE/src/AlarmLogic.cpp" "$SOURCE/src/HomeLogic.cpp" \
  "$SOURCE/src/LocalSettingsScreens.cpp" "$SOURCE/src/OtaTransferScreen.cpp" "$SOURCE/src/SoundSettingsScreen.cpp" \
  "$SOURCE/src/MessageScreens.cpp" "$SOURCE/src/MessageLogic.cpp" "$SOURCE/src/HomeScreen.cpp" \
  "$SOURCE/src/AnniversaryLogic.cpp" "$SOURCE/src/OtaLogic.cpp" "$SOURCE/src/SoundCatalog.cpp" "$OUT/setup_render.cpp" \
  "$GFX/Adafruit_GFX.cpp" "$U8/U8g2_for_Adafruit_GFX.cpp" "$OUT/fonts.o" \
  -Wl,--gc-sections -o "$OUT/render"
"$OUT/render" "$OUT"
"$PY" "$ROOT/tests/ui_render/contact_sheet.py" "$OUT"
