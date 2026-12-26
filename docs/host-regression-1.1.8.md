# Mateja Clock – host regression campaign

Baseline: `c6619e4` (1.1.8). All tests run on the connected development computer using simulated data only; no physical clock, serial port, credentials, cloud services or SD card were touched.

| Area | Actual tested entry point and scenarios | What is not established by this test |
|---|---|---|
| Phone/browser controls | Executes firmware's real `PortalPage.h` JavaScript in Node VM, event handlers on fake DOM: Wi-Fi add/delete, credentials cleared, busy polling, photo album pagination/probe/save, NTFY keep/replace/custom CA, repo save/check/install/cancel, confirmed relationship date, failed-request GET recovery, token-bearing requests. Real loopback firmware socket pump existing fixture tests fragmented headers, short sends, deadline and cleanup. | Real mobile browser layout/radio, live cloud access. |
| Web settings service | Executes real `PortalServices::submit`, `prepareNotifications`, `tick`, and `commitOtaOnClose` with fake network worker and storage: invalid/future/untrusted date rejected; failed date save leaves previous value; OTA repo/confirm gate, deferred explicit close, cancellation and dispatch failure; no hidden credentials to different host; validated NTFY save/failed save/cancel; photo namespace change guard, albums, pagination, launch failure, timeout, failed/active/valid save. | Real TLS/authentication/provider responses and NVS failure timing; IO adapters are mocked. |
| Local alarm settings | Actual existing touch/edit and `AlarmService::applyConfig` fixture tests minute step, day/snooze bounds, preservation of live volume/unmodified configuration, failed save. Native local settings and touch logic. | Physical touch calibration or framebuffer appearance. |
| Alarm scheduler, persistence | Links whole production `AlarmService` + `AlarmEngine`: invalid time inhibits scheduled alarm; real scheduled event, snooze using monotonic time through clock loss, stop persists occurrence; restart in grace window does not repeat; test alarm never consumes scheduled acknowledgement; failed settings/reset changes leave persisted and live state intact; hardware block consumes only due occurrence; SD absent configuration invalid disables schedule. Existing real DeviceStore fault-injection cases test storage. Native AlarmEngine suite includes DST/folds, grace windows, hardware gates and time corrections. | Actual speaker, switch electrical signal, real outage/reboot power timing and hardware RTC. |
| Time and RTC | Actual `TimeService::update` uses simulated epoch and SNTP callback: arbitrary plausible system epoch is not trusted, RTC is displayed only while valid, stale invalid time clears display, verified NTP takes priority and survives offline, invalid system falls back to trusted RTC. Native RTC link tests cover stale heartbeat/battery, write verification/mismatch, manual sync, backoff and invalid readback. | Physical DS1302 or battery, Wi-Fi calibration. |
| Battery UI data | Production battery voltage-to-level mapping rejects absent/invalid data and is monotonic across full plausible range; native protocol tests invalidate stale/invalid battery reading. | Actual battery voltage accuracy, cell state of charge and electrical safety. |
| Firmware and sound updates | Native OTA state machine and deferred browser intent; actual publication helper checked against existing WAV, mocked SD atomic rename/size/hash/header errors; dynamic release catalog parser/cache corruption and recovery; persistent sound selection fault cases; draft preview/cancel/apply lifecycle. | Real flash update, TLS/SD throughput and actual preview audio. |
| Audio | Existing TinyWav ASan/UBSan core and host driver model; exact existing local project's WAV parsed; PDM interpolation/residual reference, partial writes, silence, DMA config/driver counters. | Actual audible fidelity/underflow; simulated driver is not acoustic proof. |

### Reproduced defect and correction
`AlarmService::resetHandledDay()` previously cleared the in-memory acknowledged
occurrence before attempting persistence. If storage refused the write the method
reported failure but the now-cleared live watermark allowed a previously stopped
scheduled alarm to become eligible in the same grace window. The full-service
fixture failed on this condition before the fix. Persistence now succeeds before
the live watermark changes; failure preserves both existing stored and live
values. This is separate from failure to persist a genuinely stopped alarm
(which still stops audibly and logs a persistence error).

### Test counts
- Native PlatformIO: 308 passed.
- Python suite: see final test log; includes executable C++ and Node fixtures.
- TinyPcmWav sanitizer-backed core assertions: 39,038; adapter assertions: 1,322.

No device or production release actions were performed by this branch.
