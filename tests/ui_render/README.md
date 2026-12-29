# Host framebuffer UI acceptance harness

Run from the repository with dependencies installed by the normal CYD build:

```bash
tests/ui_render/run.sh /tmp/mateja-ui-render
```

Alternative dependency path: `MATEJA_GFX_LIBDEPS=/path/to/.pio/libdeps/cyd_tiny_wav_development`.
Python requires Pillow. `MATEJA_UI_SOURCE_ROOT` may select another existing repository checkout for integration testing; the harness itself remains in this checkout.

The harness compiles the real firmware AlarmScreens, LocalSettingsScreens, SoundSettingsScreen, HomeScreen, MessageScreens, HomeLogic, MessageLogic and actual SetupPortal menu/battery/RTC rendering bodies extracted directly at build time. It links the exact installed Adafruit GFX C++ implementation, U8g2 adapter and font data. The only display substitution is drawPixel writing a 320×240 RGB565 framebuffer; screenshots convert to RGB888 with replicated bits, no invented layout or antialiasing. It compiles the real alarm configuration and uses fixture values for date, OTA, catalog and installed pages. Network/SD/hardware are not simulated as production. Phone-setup wait and active display bodies are also extracted; active capture requires optional qrencode (dummy SSID/password and valid version-4 ECC-M QR geometry, not ESP QR encoder). Home photos are deliberately synthetic RGB565 test patterns and messages are dummy text. Actual main.cpp anniversary invitation/gallery/sync and volume-overlay rendering bodies are extracted unchanged. Network lifecycle, real QR credentials, hardware touch calibration/latency, SPI timing, real alarm/audio, SD/NTFY persistence and JPEG decoding are outside this harness; assertions cover the actual screen-class touch actions, not the top-level main.cpp router. The fixture date, catalog and version labels are illustrative, not personal data.

Output: each screenshot PPM+PNG, contact sheets, metrics.csv with pixel writes, clipped-pixel attempts and deterministic RGB565 FNV1a hash. Full/partial draws compared for hold-repeat, live volume, ringing time, home control flash and volume-overlay dismissal. Persistent message letter, modal tap dismissal, detail paging/read fixture, anniversary sync blanking and Home failures are exercised. The executable logs all assertion outcomes and fails nonzero if any assertion fails.

Baseline c6619e4 found 77 mismatched stale pixels in hold-repeat partial redraw (top of time digits not cleared). The fix clears the entire numeral slot for both hour/minute; host tests compare both partial frames with a full redraw. No display-driver hardware assumptions were changed.

## Seeded stateful stress run

```bash
MATEJA_UI_SEEDED=1 MATEJA_UI_SEEDS=512 tests/ui_render/run.sh /tmp/mateja-ui-random
# Reproduce one seed with the same deterministic PRNG/action order:
MATEJA_UI_SEEDED=1 MATEJA_UI_SEED=9 tests/ui_render/run.sh /tmp/mateja-ui-seed-9
```

Randomized mode performs realistic stateful touch sequences and exact RGB565
pixel equivalence checks using the production screen classes and main renderer
bodies. It covers alarm hold-repeat/edge taps, day mask, volume and snooze
bounds; installed/catalog paging (including remote catalog shrink), draft choice,
preview timing policy, explicit save/back; battery/RTC panel updates; ringing
time/volume dismissal; Home Wi-Fi/time/snooze/gate/storage transitions, photo
revision and partial repaint; messages list/detail/popup identity across
reordering, persistent letter across millis wrap, long and malformed UTF-8. Catalog/title
probes use actual parser and U8g2 font; fallback, largest valid version tag and
paint region assertions. Some values are deliberately adversarial direct
renderer fixtures; no real messages, photos, storage or network are accessed.

The run emits `seeded-trace.csv`, `seeded-failures.csv`, and example framebuffer
failure PPMs (first per distinct check), plus the existing deterministic
contact-sheet cases. A nonzero process exit indicates at least one assertion
failure; the raw PPMs and CSVs remain available for diagnosis. Run
`python tests/ui_render/contact_sheet.py /tmp/mateja-ui-random` separately to
convert failure outputs if needed. No firmware deployment or hardware action.

Optional: `MATEJA_UI_SANITIZE=1` enables ASan/UBSan for the C++ render code.
`MATEJA_UI_CAPTURE_REPRO=1` preserves corrected snapshots for the known failed seeds.
`compare_repros.py` combines archived actual before/after screenshots (requires
the original failing and corrected output directories). The final 512-seed
campaign passed 45,067 actions, 108,856 assertions and 46,601 pixel-bound checks;
a separate 32-seed ASan/UBSan run passed 2,827 actions/6,886 assertions/2,921
render checks without sanitizer diagnostics. This is host renderer evidence,
not physical timings or device validation.
