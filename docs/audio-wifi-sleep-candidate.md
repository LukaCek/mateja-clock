# Playback-scoped Wi-Fi modem-sleep candidate (not deployed)

Measured December 23: 56 bounded device tests, microphone capture, not calibrated SPL or electrical THD. Identical accepted DAC code 128 at 22.05/44.1/88.2 kHz still showed broadband pulses at about 102 ms while audio ran. Radio-off A/B (three repeats) reduced broadband 4–14 kHz RMS by ~14.7–14.9 dB with constant-code controls and removed 102 ms cadence. Adjacent idle baseline unchanged. Exact coupling (conducted or radiated) remains unmeasured. Separate startup/shutdown pops remain.

Keeping Wi-Fi connected but using `WIFI_PS_NONE` instead of `WIFI_PS_MIN_MODEM` for bounded playback reduced 88.2k constant-code late broadband noise median −86.21→−96.10 dBFS, autocorrelation at 102 ms .71→.18 (two repeats). Actual ordinary alarm at UI57 waveform correspondence rose .347→.408, 102ms ACF .33→.04. Exploratory PDM did not universally improve; not included. PS_NONE can increase current while active; actual current not measured. See Espressif ESP-IDF 4.4 Wi-Fi Driver modem sleep documentation.

The candidate owns a RAM-only modem-sleep override before Tiny PCM WAV connection, after SD admission, and restores on failed start, normal stop/snooze, failed stream/restart and fallback. It never makes alarm start dependent on Wi-Fi. Already-PS_NONE is not owned; later non-NONE policy is not overwritten. If the driver becomes unavailable, retry restoration at most once per second while WAV is inactive. No radio disconnect, no credential changes, no delay deliberately added, no DAC/amp/bias changes. Only the currently validated Tiny PCM WAV path is covered, not legacy external library or fallback PWM.

Native tests cover ten ownership/failure/idempotence/restore cases, full native suite 291 passed; ordinary firmware compiles. This code has **not** been installed or physically qualified. Diagnostics had ~10s preconditioning before DAC start, while this implementation requests PS_NONE immediately before opening the WAV. Therefore test the actual scheduled alarm from sleeping display, confirm onset timing/no regression, capture startup/late noise and verify PS mode is restored on stop/snooze/missing SD/stream failure/fallback/reconnect. Verify clock network, NTFY/OTA, RTC and battery current under the intended operating conditions before release. If the immediate request doesn't remove early stripes, evaluate prearming when alarm occurrence is imminent without changing the existing alarm schedule/delay. No production merge/deployment until physical qualification.

## December 24 qualification and integration decision

Live bounded qualification: the first 29 actual scheduled alarm tests exercised
20/60/100% from sleeping display, 0/100/500/1000 ms PS_NONE pre-lead, stop,
snooze with immediate RAM-only cancellation, missing WAV, injected failed
stream/restart, and injected fallback. All restored the original PS1 and alarm
settings; natural failure timeout was not exercised. Nine paired display-order
tests found no acoustic benefit of drawing the ring screen before WAV;
worst service gap improved 25 to 12 ms for a ~130 ms start delay, not justified.
A further 53 actual alarms compared normal Wi-Fi, PS_NONE, and radio OFF
at all 0–7 second leads, two repeats at 20%, one at 100%, five normal controls.
All 24 radio-off cases reconnected. Initial paired clicks persisted with every
mode and lead; prolonged crackle did not reproduce consistently. Therefore
use only just-in-time PS_NONE; do not disable the Wi-Fi radio or delay alarms.

Production memory qualification, 12 actual scheduled alarms with matched
normal/PS_NONE controls at 20/60/100%, two each. Internal/default and DMA
free/largest checks were collected immediately before and after the WAV start,
and after stop. Results (bytes, min across six trials):

| Phase | normal free | PS_NONE free | largest block, both |
|---|---:|---:|---:|
| before start | 52,176 | 52,320 | 45,044 |
| after start | 86,796 | 86,796 | 45,044 |
| after stop | 94,988 | 94,988 | 45,044 |

Boot-to-test minimum ever 38,196 bytes, both modes (includes TLS). Ntfy HTTP200
and reconnect observed. Max measured WAV service gaps 31.132 and 31.203 ms,
below the existing six 256-frame DMA buffers' nominal 69.7ms coverage.
Keep six DMA blocks (3,072 raw DMA bytes), no extra audio task/stack or
extra RAM allocation. Forty-eight blocks need 21,504 additional raw bytes
alone, excluding allocator/driver overhead; that experiment cured forced
nonordinary full-screen repaint underruns but has no demonstrated normal alarm
benefit and unnecessarily risks TLS/contiguous allocation. Preserve existing
cooperative rendering during ringing and blank-screen no-redraw change.

Exploratory 4x sample rate and error-feedback/PDM improved some conditions but
degraded others. Continuous low-volume mapping measurements were monotonic with
PDM, but waveform fidelity fell at several levels, especially 5–20%. Do not
ship these changes as established fixes. Retain the currently installed sound
gain path and maximum gain. The isolated start/stop pop persists with silent
DAC codes and should be investigated with the appropriate bench instrumentation
rather than speculative analog changes. Actual battery current not measured.

### Production notification qualification

Initial exact 1.1.5 image (and original-version guard image 5fae7e0) both
repeatedly failed Ntfy connection at ~10.44–10.8 seconds; original 3cc4af9
verified stream before and after the matched comparison. Source inspection
confirmed TCP timeout is 3 seconds, but the SDK WANT_READ/WRITE TLS deadline
was 10 seconds. Temporarily extending only TLS handshake to 15 seconds
produced a fresh HTTP200 after explicit reconnect, measured 11.145s, with
minimum heap 42,376 bytes / largest 40,948. No account/token/checkpoint
or HTTP processing changes. A temporary diagnostic then forced Ntfy reconnect
immediately before actual scheduled alarm recognition, six runs at
20/60/100% twice. All six were explicitly in TLS connecting state shortly
before ringing. All six WAV paths proved in 444–448ms, stopped normally,
restored PS1 and Wi-Fi, and regained HTTP200. Worst actual audio service gap
31.141ms (nominal stock buffer 69.7ms). Min observed internal free before WAV
47,644 bytes; after start 39,452; after stop 94,112; largest block during WAV
38,900; min-ever 34,136. Under overlapping TLS, min reported free 34,972,
largest 32,756; task stack free 5,864. Thus retain original six DMA blocks,
fixed finite 15-second TLS handshake bound, original 3-second TCP timeout and
read/ACK deadlines. Final normal image requires cold boot and fresh HTTP200
verification. No release tag.
