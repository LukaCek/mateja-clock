# Tiny PCM WAV Player for Mateja Clock

**Experimental source only. This branch is not an alarm firmware release and should not be flashed as-is.**

This branch starts at the publicly accessible September 2026 main revision of LukaCek/mateja-clock. Current OpenCode Architecture-B, anniversary, alarm and Immich work is newer and local, so integrate only the isolated audio component after reviewing the live local tree. No existing production files have been modified here.

## Scope and compatibility

- RIFF/WAVE PCM format 1; mono, 16-bit little-endian, exactly 22,050 Hz.
- Validate RIFF and chunk boundaries; preserve odd-byte padding; skip metadata.
- Loop the PCM data payload only.
- Software 0..100 volume and unsigned 8-bit internal DAC conversion.
- Portable core: no dynamic allocations and no new task.
- Core fixed storage: 512 B PCM input + 512 B DAC-packed output.
- ESP32 adapter: Arduino-ESP32 2.0.x, I2S0, 16-bit DMA words, DAC GPIO26 (original ESP32).
- Adapter uses 6 x 256 DMA frames and SD File: driver/DMA, SD/File and task heap costs are unmeasured.

This implementation is a **prototype**. The SD reader, I2S driver and scheduled playback are NOT proven to be allocation-free, realtime, correctly packed, or audible on a CYD. Do not equate 1,024 B of core buffers with the complete audio memory requirement.

## Source layout

- TinyPcmWav.h/.cpp: portable WAV validation, PCM conversion, fixed-buffer stream and repeat logic.
- TinyWavEsp32.h/.cpp: unqualified SD reader + legacy I2S0 DAC adapter.
- tests/host_tests.cpp: deterministic native/parser/output tests.
- tests/run_host_tests.sh: host build with AddressSanitizer and UndefinedBehaviorSanitizer.

Run:

    cd experimental/tiny-wav
    bash tests/run_host_tests.sh

The native test suite has 134 assertions when run against the original prototype. Hardware adapter is NOT compiled by this host test.

## OpenCode integration contract

1. **Keep the recovery image and production firmware untouched** until hardware acceptance. Do not reset or discard the current local Architecture-B or anniversary work. Integrate changes surgically.
2. Inspect real /clock/audio/alarm.wav format (without modifying the file). Reject unsupported WAV safely.
3. Review latest local AlarmAudio, AlarmService, NTFY owner, Immich and SD serialization. Preserve WAV-first behavior, alarm settings, snooze, volume, RTC/C3 and UI.
4. Ensure **exclusive I2S0/DAC GPIO26 ownership**, including PWM melody transitions; no simultaneous ESP32-audioI2S instance.
5. The prototype pump() does not guarantee uninterrupted sound if the main loop blocks for rendering/SD access. Design a bounded audio service with measured stack and underrun handling if required.
6. Verify DAC channel/sample packing on the target two-USB CYD. Verify exact I2S configuration against the pinned Arduino-ESP32 2.0.17 / ESP-IDF 4.4 SDK; compile the adapter and repair SDK incompatibilities before any flash.
7. Measure INTERNAL|DEFAULT free/largest heap, DMA usage, file/stdio overhead, repeated WAV starts/stops, and TLS reconnect **after WAV**, not just before first sound.
8. Preserve rollback, TLS hostname/CA security, photo/anniversary state, Immich sync and OTA.
9. Do not initiate audible tests without explicit user consent. Use a short low-volume test when allowed. Audible sound, timing, volume, silence and fallback must be measured, not inferred from code.
10. No production merge/deploy until memory, audio, touch, alarm execution and NTFY regression gates pass.

Public main still uses ESP32-audioI2S in its existing AlarmAudio. This prototype does NOT modify that dependency or wire itself into production. The user may request a separate integration branch later once the latest local sources are available.

## Local Architecture-B integration (6 December 2026)

Imported only this component from upstream commit
`9f58973fb8ff4daa39d3979ebbe19d51f28be275`; no branch merge or checkout.
Local changes are experimental and opt-in:

- `cyd_tiny_wav_development` selects the backend in the current development app.
- `cyd_tiny_wav_diagnostic` adds existing owner diagnostic isolation and
  capability-specific before/start/stop heap snapshots. It is **not** an
  unattended/sound-proof test image or permission to flash.
- Normal/default environments retain their existing `Audio` backend.
  Tiny environments exclude that library and construct no legacy `Audio`.
- `AlarmWavBackend.h` preserves the old UI-to-21-step squared volume curve,
  bounded PCM looping, and cleanup. AlarmAudio retains WAV-first, delayed
  10-second fallback, quiescence and SD ownership. No new task was added.
- Pinned-SDK repairs: use the existing internal-DAC MSB format and directly
  select LEFT_EN; `i2s_set_pin(port,nullptr)` would transiently enable BOTH
  DAC channels on IDF 4.4. Disable routing before owner teardown.
- Player gain now supports an exact rational amplitude; conversion offsets
  signed PCM before 8-bit quantization. Additional tests cover old-volume
  mapping, negative near-zero samples and repeated lifecycle/failure paths.
- Heap admission is provisional: 12,288 B extra plus 4,096 B reserve and a
  4,128 B largest-block check. Rechecked on restart; not a measured guarantee.

Current sanitizer tests include the original cases plus 26,100 core assertions
(including the repository WAV) and 440 adapter/facade model assertions. The
adapter is also compiled with the **actual pinned ESP32 framework**. Stubs
are behavioral models, not SDK/DMA/acoustic validation.

Six mono DMA blocks provide ~69.7 ms at 22,050 Hz. Long main-loop render/SD
gaps can cause dropout. Accepted I2S bytes are **not sound proof**, and sample
packing/routing, underflow, volume, timing and repeated heap recovery remain
unverified on the CYD. Do not silently add an audio task or deploy this backend
to address that risk. See the integration report and approval-gated validation
plan under `reports/tiny-wav-integration-2026-12-06/`.
