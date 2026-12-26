# Host framebuffer UI acceptance harness

Run from the repository with dependencies installed by the normal CYD build:

```bash
tests/ui_render/run.sh /tmp/mateja-ui-render
```

Alternative dependency path: `MATEJA_GFX_LIBDEPS=/path/to/.pio/libdeps/cyd_tiny_wav_development`.
Python requires Pillow. `MATEJA_UI_SOURCE_ROOT` may select another existing repository checkout for integration testing; the harness itself remains in this checkout.

The harness compiles the real firmware AlarmScreens, LocalSettingsScreens, SoundSettingsScreen, HomeScreen, MessageScreens, HomeLogic, MessageLogic and actual SetupPortal menu/battery/RTC rendering bodies extracted directly at build time. It links the exact installed Adafruit GFX C++ implementation, U8g2 adapter and font data. The only display substitution is drawPixel writing a 320×240 RGB565 framebuffer; screenshots convert to RGB888 with replicated bits, no invented layout or antialiasing. It compiles the real alarm configuration and uses fixture values for date, OTA, catalog and installed pages. Network/SD/hardware are not simulated as production. Phone-setup wait and active display bodies are also extracted; active capture requires optional qrencode (dummy SSID/password and valid version-4 ECC-M QR geometry, not ESP QR encoder). Home photos are deliberately synthetic RGB565 test patterns and messages are dummy text. Actual main.cpp anniversary invitation/gallery/sync and volume-overlay rendering bodies are extracted unchanged. Network lifecycle, real QR credentials, hardware touch calibration/latency, SPI timing, real alarm/audio, SD/NTFY persistence and JPEG decoding are outside this harness; assertions cover the actual screen-class touch actions, not the top-level main.cpp router. The fixture date, catalog and version labels are illustrative, not personal data.

Output: each screenshot PPM+PNG, contact sheets, metrics.csv with pixel writes, clipped-pixel attempts and deterministic RGB565 FNV1a hash. Full/partial draws compared for hold-repeat, live volume, ringing time, home control flash and volume-overlay dismissal. Message popup expiry, detail paging/read fixture, anniversary sync blanking and Home failures are exercised. The executable logs all assertion outcomes and fails nonzero if any assertion fails.

Baseline c6619e4 found 77 mismatched stale pixels in hold-repeat partial redraw (top of time digits not cleared). The fix clears the entire numeral slot for both hour/minute; host tests compare both partial frames with a full redraw. No display-driver hardware assumptions were changed.
