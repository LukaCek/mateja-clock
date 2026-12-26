# CYD 1.1.9 acceptance

Runtime source: cccb61784604194a6dc95497d49b5a5870427414
Locally deployed app SHA-256: d02967f4bbddb9f2fd0838aa20110902ec8b261369de5838274e250e5d3161c8

This campaign rejected two lab candidates before deployment. Both were rolled
back to the independently verified previous 1.1.8 app and normal boot. The
final production image excludes the MATEJA_UI_ACCEPTANCE touch injector.

## Verified corrections

- An existing immutable sound version used to return a generic failure on a
  duplicate request. A physical repeat reproduced the rejection; final
  validated existing files return an explicit already-installed success, no
  rewrite. Corrupted/incorrect-length existing files still fail safely.
- Menu eligibility now uses the same Wi-Fi/time/15-minute alarm safety window
  as OTA. Stale catalog requests are rejected by the backend, not just UI.
  Success, failure, stale and connection messages are distinct.
- Host rendering found 77 stale pixels at the top of a held hour digit.
  Corrected clear rectangle; hour/minute partial and full draws now match.
- Alarm acknowledgement reset previously changed in-RAM state before a
  possibly failed persistence. Executable AlarmService regression reproduced
  and corrected the ordering.
- Physical preview telemetry showed 137.204 ms (Back) and 136.589 ms
  (8-second playback) service gaps, exceeding approximately 46 ms DMA
  coverage. Full TFT refreshes are deferred until preview stops. Repeated
  previews previously sometimes timed out while the notification worker
  reconnected; a bounded 12-second selection grace and maximum 10-second
  admission window avoid that regression without indefinite notification pause.
- Wiring lab was made production-equivalent: the first lab alarm audit
  printed a large UART record during playback, causing a measurement-induced
  158.917 ms gap. The real production guard defers full active-alarm and
  preview audits. Final tests use compact active status and detailed
  post-stop measurements; no claim that the artifact was normal audio.
  Status now reports the actual selected alarm path.

## Tests

- Native suite 308/308; Python/executable Node+C++ suite 69/69.
- Audio sanitizer assertions 39,038 core + 1,322 adapter (same production
  audio DSP path; these are assertions, not individual physical tests).
- Actual Adafruit GFX + U8g2 RGB565 rendering, 89 captures, 83/83 assertions,
  zero out-of-bounds pixel writes. Home, messages, notifications, volume,
  anniversary, setting pages, alarm and ringing, phone setup and sound
  catalog/preview/install/error states use synthetic fixture content.
- 17 final real-board acceptance steps: actual top-level touch dispatcher
  through compile-time-only lab injection; preview Back/timeout/track switch,
  priority of real test alarm, explicit Save and restore, NTFY resume after
  idle grace, live GitHub catalog, installed marker no rewrite, duplicate
  backend success, fresh downloads from both pages, all installed sounds
  present, production boot and real alarm/snooze/STOP.
- Final real max service gaps (ms): preview Back 6.317, 8 s preview 6.475,
  track switch 6.319, real alarm priority 22.204, Save 6.252/6.483, actual
  production test alarm 26.638. All zero coverage overrun/DMA/queue/write
  errors. Accepted data confirms transport, not subjective audio.
- Production static RAM 78,992 B; flash 1,521,201 B / 2,031,616 B slot.
  After final boot, Wi-Fi/NTFY/SD/NTP, C3 UART and prior user configuration
  verified; exact app flash digest matched twice, OTA-1 unchanged. No
  production diagnostic injector or active test alarm left installed.

The physical touch calibration, live phone AP credentials/provider account,
destructive factory reset, genuine newer firmware OTA (would require a
new release), battery-only electrical operation and offline RTC are not
qualified by this campaign. The current hardware RTC reports invalid
readback; NTP is verified, offline cold-start alarm is not guaranteed.
The host fixtures cover scheduler/date/restart/IO failures; actual normal
alarm/snooze/STOP was exercised without altering the configured schedule.
