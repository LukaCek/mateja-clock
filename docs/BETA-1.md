# First normal CYD beta — 2026-12-12

Branch `feature/storage-v2-qualification`, version **1.1.1** (unchanged OTA
semantic version), original firmware `ce5d1540e7a1acb1a075be5ac14a018ce5d3902d`.
See [saved Wi-Fi networks](#saved-wi-fi-networks) for the current
build, [temporary phone portal](#temporary-phone-portal),
[anniversary interaction](#anniversary-interaction)
and [incremental gallery publication](#incremental-gallery-publication)
for the preceding activation work.
Use the full `[BETA]` revision and local SHA-256, not the version alone.
No release or tag. No hardware runs in CI.

## Reproduction

Local PlatformIO 6.2.0, espressif32 6.8.1. Commands from the firmware repo:

```
pio test -e native
../mateja-clock/.venv/bin/python -m pytest -q tests --tb=short
bash experimental/tiny-wav/tests/run_host_tests.sh
(cd ../ds1302-test && pio test -e native)
pio run -e cyd_tiny_wav_development -e cyd_quality_deploy -j 7
```

263 native, 42 Python (including real-store UBSan fault injection and
dispatch contracts), 26,100 PCM and 455 adapter assertions under ASan/UBSan,
16 companion source tests passed. No companion upload. Build warnings:
possible formatting truncation in AlarmScreens/MessageScreens, `%u` type
mismatch in PhotoService and negative shift in JPEGDEC. Both builds fit the
unchanged 2,031,616-byte slot. Local binaries:

| Target | Static RAM | PIO flash | File bytes | SHA-256 |
|---|---:|---:|---:|---|
| Tiny | 74,580 | 1,396,945 | 1,403,520 | `eefb0e74bcb1f205753539fa2097fce63817562c2fd749af5dc8b386f961393b` |
| Legacy (build only) | 76,752 | 1,701,877 | 1,708,448 | `78ad24ffeb735b98de4fd4b30326b0ab626599c7198d731ec2688062807e6a04` |

Beta CI installs pinned PlatformIO 6.1.18 and `tools/requirements.txt`,
runs the firmware host suites and builds Tiny. It checks size, Git SHA,
production namespace and diagnostic exclusions. CI hashes identify its
own builds. [Firmware run](https://github.com/LukaCek/mateja-clock/actions/runs/48982982142)
passed all steps (74,580 B RAM, 1,396,985 B flash; CI SHA-256
`4b61f14670b8f86f293048891d968aa0462105644201205e75e593d8a17509de`).

## First migration and corrections

Private `read_flash 0 0x400000` matched the historical recovery archive
in the bootloader/partition region, both complete slots and OTA metadata
(1, 0 → OTA0). No production namespace yet. Both generated partition tables
matched the device. Only `write_flash 0x10000 <firmware.bin>` was used,
via `/dev/serial/by-id/usb-1a86_USB_Serial-if00-port0` at 460800 baud.
The first normal image `a5483e4` (`7171050aa1da8f53757a14bbc8cbc4a0de921e8c623acdf284aa4c5be76c5856`)
provisioned alarm, Wi-Fi, ntfy, Immich, OTA and anniversary groups at revision
1 (4.835–7.021 ms reported). Brightness read 230. Alarm and handled key
matched the pre-flash readout; RTC time advanced to NTP. Four photos loaded.
The first status assertion timed out behind a real anniversary sync;
subsequent readout confirmed valid storage. Backup verified (59.782 ms peak).

* Initial main dispatch gap **21.901 s** during blocking metadata/edits.
  The fix uses the existing photo job/result queues for HTTPS, hands the
  preview stream back for sliced reads, and compares one record per pass.
  No new task. Fault injection, handled-day reset, worker tests and similar
  inherited debug commands were excluded from the normal Tiny build.
* Immich returned 80 records with 76 changes. A 344,151-byte HTTP 200
  preview used SOF1, outside the baseline JPEG contract. Validation stopped
  the transaction after 23 conversion jobs. The four active photos survived;
  no partial generation was promoted.

### Can one SOF1 image block the rest? Yes.

The unit of publication is the **whole album generation**. On the first
live attempt, the 23 preceding conversion jobs did not add any photos to
the slideshow. Processing stopped at the incompatible preview. Later assets
were not tried in that transaction. The four
previously published photos remained available. Even compatible new images
cannot become visible from this failed transaction.

The installed code retains this policy. `JpegValidation.cpp` rejects marker
`0xC1`. In `ImmichSyncService.cpp`, `pumpDownload()` records the ID/version
in RAM and calls `fail()`, which reports zero new IDs and returns to idle.
`activate()` requires all records and a validated staged generation. On a
retry in the same boot, `compareNextRecord()` rejects the same changed
ID/version before restaging. This avoids repeating the conversion work;
it **does not skip the bad image and continue**. A reboot loses that cache.
A compatible replacement with a new revision or an album without the
offending asset can be retried. No remote album changes were made. Failed
pending invitations return to Home. Metadata failures before the JPEG
download are separate from this format rejection.

The [subsequent host audit](IMMICH-PREVIEW-AUDIT.md) checked all 80 previews
and all 80 thumbnails. Targeted regeneration fixed the first rejection
and then the other 17 SOF1 previews. No original was removed.

## Installed-device observations

On intermediate build `ffebc67`, 23 real sampler events included photo navigation and opening
and closing alarm settings. Queue wait 1–3 ms (median 2); inferred press
start to handler 72–209 ms (median 146); synchronous handler including
render 126–309 ms (median 286); inferred press start to display completion
275–496 ms (median 421). Settings opened in 126 ms of handler time. Camera
confirmed Home. Software timestamps include contact duration and are not
calibrated physical latency. Full photo redraw exceeded the ~250 ms goal.

On that build, `!b 200` then `!b 230` coalesced (5.374 ms write);
`!v 95` then `!v 100` took 7.903/7.913 ms. Backup verified (67.316 ms
peak). `!n`, `!p`, `!r`, settings, NTP, authenticated ntfy HTTP 200
and reconnection after STOP worked. Manual `!ota check` found 1.1.1 current
without installing; the main dispatch gap reached **10.138 s** during this
explicit check. Avoid checking while interacting with the clock. This
synchronous OTA path is an open limitation.

Two further corrections: repeated five-second Immich worker handshake
timeouts prompted a ten-second handshake allowance. A verbose serial
`!alarm` audit while ringing caused a 128.222 ms audio gap; normal beta now
reports brief status during playback and supplies the full audit after STOP.

**Final `ce5d154`:** verified prior OTA0 and selection before writing;
`verify_flash 0x10000 <beta.bin>` matched all 1,403,520 bytes and reset
the CYD. Boot ID matched on both starts. Storage valid, SD mounted, four
photos, brightness 230, Wi-Fi/NTP valid, OTA0 running/selected. Alarm
remained disabled, hardware allowing, 06:55, days 127, snooze 10, volume
100 and identical handled key across migration, test STOP and reboot.

`!alarm test` during authenticated Immich metadata cancelled the worker,
connected WAV at 1,346 ms and reported playback proof at 1,728 ms. Private
microphone correlation magnitude 0.218 against the first two seconds of the
repository WAV; camera confirmed the ringing screen. With the same status
query, 122,880 bytes accepted, max service gap **5.929 ms**; ringing dispatch
mean/max 3.252/134.322 ms. `!alarm stop` silenced it and sync resumed.
This exercised manual ringing, not scheduled recognition. No temporary
schedule, date injection or switch changes. Scheduled RTC, +600/+601 s,
snooze, fallback and replay results are prior [qualification](STORAGE-V2.md)
evidence. Battery retention through full power loss remains untested.

## Final mixed workload — 60 min 6.302 s

Left normal Tiny `ce5d154` installed. Observed the post-verification boot
while the ordinary slideshow, anniversary retry, Immich metadata, rendition
download/conversion and ntfy reconnects ran. Sampled `!ntfy`, `!photos
status`, `!rtc` and `!d` every five minutes; read storage, alarm, OTA and
anniversary status at the end. No test schedule or synthetic input. The
single authorized server-side rendition regeneration occurred near the end.
The manual ring and OTA checks above are separate from this timed window.

| Service opportunity | Mean | Maximum | Gaps >250 ms / intervals |
|---|---:|---:|---:|
| All main-loop touch dispatch | 3.152 ms | 2,615.118 ms | 142 / 1,142,878 |
| Immich worker active | ~3.124 ms | 406.694 ms | 85 / 835,050 |
| Automatic photo/refresh | ~283.421 ms | 424.587 ms | 114 / 119 |
| ntfy connecting | 3.033 ms | 313.039 ms | 4 / 37,337 |

Counts are differences between first and last `!d` readings; means derived
from integer cumulative means are approximate. ntfy had no readings at
the start. Maxima are since boot. Categories overlap and are sampled at
dispatch; they do not prove which function consumed a gap. The **21.901 s
stall did not recur**. The all-loop maximum rose from 488 ms to 2.615 s
in the last sampling interval, during the transition from metadata to
asset processing. Exact cause unmeasured. The independent sampler's
since-boot peak was 109.397 ms. There were no actual taps or queue drops
in this hour. Ordinary dispatch improved, but a 250 ms worst-case response
is **not** established.

* **Stability:** no observed reboot, watchdog, panic, allocation failure,
  mount failure or terminal storage fault. All 26 time readings were valid and
  connected. Photo renders rose from 4 to 119, zero render failures; the
  final render average/maximum was 227/250 ms.
* **SD reliability remains partial.** The photo worker reported **14 write
  failures** (13 raster, one encoder) across eight retry sequences. The
  existing fresh-attempt recovery ran after 750 ms, up to three retries;
  no five-attempt exhaustion. Separately, SDK VFS warnings concerned
  missing paths on temporary-file cleanup/open. The evidence does not
  isolate the hardware, filesystem or driver as the cause.
* **Margins:** sampled free heap / largest block lows 32,792 / 28,660 B;
  final status 55,932 / 45,044 B during processing. Stack watermarks
  loop 8,644, touch 2,284, photo worker 2,328 and ntfy 5,864 B. Fifteen
  authenticated HTTP 200 stream openings; ntfy connect minima 46,372 /
  42,996 B. No steady-state leak conclusion from mixed phases.
* **Sync incomplete:** 10 `metadata_edits`, 3 `metadata_body`, one
  `not_baseline_jpeg` and one `source_incompatible_cached` failure. The
  metadata/body failure cause is unresolved; do not attribute all retries
  to SOF1. No promotion. Four photos stayed active, the anniversary reveal
  remained pending, and scheduled alarm configuration and handled key
  remained intact. Physical controls, live message delivery/ack and an
  actual HTTPS OTA install were not exercised in this window.

### Follow-up on the 2.615 s gap and 14 retries

The maximum first appeared between the five-minute readings at 1,065,569
and 1,154,018 dispatches. This interval included completion of metadata,
comparison, removal of an earlier partial staging directory, copies of the
first three unchanged images and the first conversions. The worker-active
maximum remained 406.694 ms. `compareNextRecord()` calls recursive
`removeTree()` on the main loop at the end of comparison; `beginNextRecord()`
also copies each unchanged file synchronously. The first three destination
log stamps were 365 and 434 ms apart. Clearing the previous partial stage is
a plausible longer stall; none of those operations had individual timing
around the 2.615 s event. A cumulative maximum cannot prove attribution.

In the original window, all 13 failing raster traces had `err=0`,
`rasterWriteFail=1`, `sdWaitFail=0`. `writeFile()` counts this after
`File.write` returns less than requested, separately from lock acquisition
failures. The encoder trace showed 13,954 requested versus 12,800 written
and reopened, with invalid position. More than 7.9 GB was reported free.
The eight retry chains all subsequently completed; no more than three retries
were used in any chain. The evidence supports short writes rather than JPEG
format errors, insufficient capacity or a recorded arbiter timeout. It
doesn't distinguish card, bus, driver or filesystem causes. No tuning applied.

## Complete 80-photo sync — 2026-12-12

**PASS for complete album publication and rendering; PARTIAL for
responsiveness and SD reliability.** This follow-up supersedes the earlier
four-photo sync outcome, not the measurements from the separate hour above.
Only the authorized [rendition regenerations](IMMICH-PREVIEW-AUDIT.md) were
needed. No firmware, decoder, partition, alarm or global server setting
changes. Normal `ce5d154` stayed installed. `verify_flash` matched the
1,403,520-byte Tiny file before the cache-clearing reset and again after
promotion. Boot reported the same revision, OTA0 running and selected.

### Ordinary anniversary sync

The pending anniversary scheduled the normal path. Serial capture used
host monotonic timestamps and `!photos status` / `!d` samples approximately
once per minute. Times are between log events, not instrumented CPU time.

* **36 min 43.419 s** from the first post-reset sync start through completion,
  including two `metadata_edits` failures after 29.716 s and 269.871 s
  and normal retry delays. No manual adoption or repeated generation.
* **29 min 43.564 s** for the successful third attempt. Metadata and
  comparison reached `remote=80 local=4 changed=76` at 312.251 s.
  The 80 remote record prefixes were unique and matched the full host
  inventory in order. Positions 1, 2, 3 and 56 were reused. All 76 changed
  IDs had successful worker results, no missing or extra IDs, and equal
  nonzero claimed/actual byte counts. The clock reported `complete remote=80
  changed=76 downloaded=76 processed=76`.
* **12 recovered write failures** in 88 worker attempts: 10 raster short
  writes and two encoder mismatches. Ten items needed a retry, two of them
  a second retry. No five-attempt exhaustion, watchdog, unexpected reset,
  panic or reported allocation failure. Root cause of the writes and the
  two metadata failures remains unresolved.
* Of 31 photo-status samples during the successful attempt and immediate
  follow-up, minimum free heap was **32,020 B**, minimum largest block
  **26,612 B**; after sync 54,308 / 49,140 B. Watermarks: loop 8,644 B,
  touch 2,300 B, photo worker including network 2,320 B, conversion jobs
  alone 8,000 B. These are sampled margins, not exhaustive allocation traces.

### Publication, anniversary and slideshow

The active count stayed four throughout processing. Staging validation
completed at 1,774.271 s, followed by the manifest-ready message for 80,
the first render and `activated count=80` at 1,783.516 s. This matches the
journaled path in `ImmichSyncService::activate()`: check all 80 staged
320×240 baseline files and EOI, move old and new generations, promote
manifest and state, validate again and reload before removing the previous
generation. No intermediate mixed count was observed. This verifies a
successful atomic publication by the application, not power-loss injection
at each filesystem operation.

* Status returned idle, `remote=80 local=80 error=none`. The invitation
  appeared on camera; anniversary state became ready, baseline 80, reveal
  76, viewed **no**. The invitation refresh scheduled normally. The reset
  for persistence verification interrupted that refresh before a result.
  The baseline, reveal and unviewed state survived. The anniversary gallery
  contains the **76 new** photos by design; the main album has all 80.
  The private invitation was not marked viewed or stepped through by touch.
* After reboot the active manifest loaded with count 80. `!ls /clock` showed
  the 77-byte manifest and 12,168-byte sync state with no swap journal.
  `!ls /clock/photos` returned exactly 80 nonempty files, 1,917,558 B total.
  The active sizes of all 76 converted files matched their worker outputs.
  The manifest is count-based; ID coverage was checked against the remote
  records, conversion logs and numbered files, not a raw SD state dump.
* `!n` 80 times rendered every active number in sequence, wrapping once,
  zero skips or decode failures. Median/max Home render 279.5/329 ms.
  Automatic random renders occurred before and after the sweep. Final
  boot counters: 87 successful renders, zero failures, Home active, valid
  NTP time, ntfy HTTP 200, disabled 06:55 alarm and handled key preserved.

### Remaining responsiveness issue

The original HTTPS stall was absent during worker activity, but **final
publication blocked main-loop dispatch for 24.515 s**. Between the first
successful-attempt sample and the closing status, 463,356 dispatch intervals
averaged approximately 3.88 ms, 107 exceeded 250 ms. Worker-active intervals
averaged about 3.49 ms, maximum 406.633 ms. Independent touch sampling
peaked at 106.201 ms. No physical latency is inferred.

The overall peak rose from 842.877 ms immediately before promotion to
24,515.476 ms afterward. The final worker finished 14.406 s before the
staging-complete log. From the temporary manifest cleanup to staging
completion was 13.791 s, then another 9.245 s to activation. The main
loop runs the whole activation and anniversary completion synchronously
before its next scheduler and input pass. This is a separate, measured
limitation from the earlier 2.615 s event. No speculative fix was applied.
The later serial directory listing and render sweep had a separate 1.941 s
peak; these operations were outside the timed sync.

## Incremental gallery publication

The 24.515 s dispatch interval above is the baseline from `ce5d154`.
Firmware `744851a55c7eb7a03972defb6e0d8538ac823544` keeps the same task
layout. The main loop owns the shared TJpg decoder and display. Between
images it releases SD ownership and runs the scheduler and input dispatch.

* Each staged file must open, pass the baseline validator, end in FF D9,
  rewind and independently report 320×240 through TJpg. Both manifests
  must match the expected count. The promoted files are checked again,
  then the selected image is decoded without painting over the UI.
* The existing prepared → old_moved → new_moved → promoted journal now
  separates short turns. From the old move until successful reload, numbered
  photo reads, stable-ID reads and anniversary baseline reads use the prior
  directory and prior state together. Retire one old file per turn.
* Before journal preparation the normal safety gate can defer the sync.
  Once prepared, pause for alarm/audio and resume local work without
  dropping the journal or waiting for the network. OTA and ntfy still wait
  for the transaction to finish. A storage retry also rechecks one image
  per turn before the existing retry decision and backoff.
* Anniversary persistence runs on a separate turn. The same NDJSON records,
  temporary-file verification, rename and reload now use buffered reads.
  `!d` reports scheduler evaluation intervals separately from touch dispatch.

### Test method

An offline build of the existing CYD grace diagnostic used a private SD
directory, copying all 80 actual JPEGs twice (active and staged), both
sync states, manifest and unviewed anniversary state. Setup copies were
outside the timing window. The fixture entered the real activation code
directly, without network fetch or conversion. Wi-Fi and advance alarm
margin were simulated as admissible; alarm state and audio guards remained
live. The fixture used RAM scheduling, no production store access or audit
writes. No user photographs or fixture data are part of this report.

Counters reset at activation entry and included the first scheduler and
dispatch calls after anniversary completion. SD timing covered outermost
arbiter take through final give, including nested guards. Heap was sampled
at loop boundaries; stack figures are high-water margins. These are service
intervals, not physical tap latency. The offline fixture has more free
memory than the connected beta.

The first incremental prototype measured 619.096 ms peak dispatch and
615.764 ms longest SD hold. Its combined promotion took 618 ms, so the
final version split that turn at the journal boundaries. It also avoids
reopening the same JPEG for each check.

### Final 80-photo fixture without alarm

| CYD measurement | Result |
|---|---:|
| Staging, including manifest | 4.428 s |
| Journal and promotion | 0.682 s |
| Active validation | 4.142 s |
| Reload and retirement of 80 prior files | 10.423 s |
| Activation total | 19.675 s |
| Additional anniversary persistence | 360 ms |
| Touch dispatch, mean / maximum | 81.018 / 491.210 ms |
| Scheduler evaluation, mean / maximum | 81.331 / 491.135 ms |
| Longest uninterrupted SD ownership | 360.452 ms |
| Sampled minimum free heap / largest block | 207,104 / 110,580 B |
| Loop / touch stack margins | 8,664 / 2,516 B |

Peak dispatch was **98.0% lower** than the 24.515 s field observation.
This compares a real four-to-80 sync with a local 80-to-80 activation,
not two identical network runs. Two of 249 dispatch and two of 248
scheduler intervals exceeded 250 ms. The final cleanup turn took
267.770 ms; the completion turn also includes anniversary persistence
and invitation drawing. The ordinary target was met for most intervals,
not as a hard bound. Both active checks and the verified anniversary
save succeeded. The fixture reported 80/76 unviewed and cleanup succeeded.

### Scheduled alarm during verification

On the CYD, after `promoted` and before `verified`, the harness set a
RAM-only daily schedule and injected an eligible time into the diagnostic
scheduler clock. The physical enable gate was open. The actual engine
logged `origin=scheduled action=RING`. The WAV connected at volume zero
and proved playback at 422 ms. This was a scheduler test, not an acoustic
test. The two-second timed stop was followed by the duplicate-occurrence
block, successful verification, activation and a verified anniversary save.
The copied baseline/reveal remained 80/76, unviewed.

Including alarm UI and stop, peak dispatch/scheduler gaps were
552.570/549.770 ms (four intervals over 250 ms each). The longest SD
ownership was 1,980.800 ms: audio deliberately owns the card for WAV
playback. At WAV startup, internal default-capability free heap was
154,440 B, largest block 110,580 B. Loop/touch margins were 8,664/2,516 B.
This exercised a time jump after admission, not ordinary scheduling inside
the advance sync exclusion window.
The four journal turns in this run took 134.588, 231.253, 131.933 and
166.768 ms, respectively. All completed before the clock injection.

The host's alarm matcher encountered a Python name collision after sending
the due time. Serial capture continued through the ring, stop and completed
publication. The early fixture cleanup request was ignored while active;
a separate idle status check confirmed 80/76 unviewed and cleanup succeeded.
There is no calibrated host-command-to-ring latency from this run.

### Checks and limits

* 263 native tests, 45 Python tests, 26,100 Tiny core and 455 adapter
  assertions and 16 companion source tests passed locally. Tiny and legacy
  builds passed. [Firmware CI](https://github.com/LukaCek/mateja-clock/actions/runs/49010393169)
  passed. The host fixture runs the production activation method against
  simulated SD names and injected lock contention, final staged failure,
  active failure and reload failure. It checks prior-generation visibility,
  rollback, journal sequence and bounded image/deletion counts.
* The successful path was measured, not every exceptional path. Boot and
  exceptional recovery after failed filesystem moves or verification can
  still scan whole generations synchronously. No power cut or SD failure
  was induced. Recovered short writes remain unresolved. The old 2.615 s
  dispatch sample still cannot distinguish stale-stage removal from other
  comparison/copy work; this isolated fixture starts after that interval.
  No driver changes, full album redownload or repeat hour-long observation.

### Publication build (superseded)

Normal Tiny `744851a55c7eb7a03972defb6e0d8538ac823544`, version 1.1.1,
1,405,520 bytes, SHA-256
`f52bbd2068579a1e6783545b56bdfcf63b437e8a5a739bbab85afa5c8cf30c94`.
PlatformIO reports 74,612 B static RAM and 1,398,941 B flash. Only OTA0
was written. Both the image and unchanged OTA selection passed digest
verification. Boot reported this revision, running and selected OTA0.

All 80 numbered file sizes matched the previous gallery inventory. No
fixture or swap journal remained. The active count was 80, sync idle,
baseline 80, reveal 76, viewed no. The disabled 06:55 alarm, days 127,
snooze 10, volume 100 and handled occurrence `202611090655` were preserved.
NTP was valid and ntfy returned HTTP 200. Next and automatic random Home
renders took 254 and 285 ms; six renders, no failures at the final sample.
The installed build's since-boot counters, **including serial directory
listings** outside activation, peaked at 1.888 s for dispatch and scheduler.
The exact cause was not separately timed. Final free heap was 100,700 B;
loop/touch stack margins were 8,644/2,284 B. No activation was forced on
the live generation. The normal beta was left installed.

## Anniversary interaction

### Reproduction on the previous revision

`744851a` reported mode 5, ready, baseline 80, reveal 76, viewed no and
an active metadata refresh on the installed clock. A host replay of its
actual invitation branch with the same central tap (150, 130) entered the
gallery when idle, but returned without a screen change when active. This
was a handler replay, not a reconstruction of the user's physical touch.

The old poll timer started at request time. On the CYD a no-change sync
completed, saved anniversary state and immediately scheduled another
refresh before the next status query. A long refresh could therefore keep
the handler's `!active()` gate closed almost continuously. A separate
issue was the progress overlay: it also covered background conversions.

### Policy

* Eligibility remains the 11th at local midnight and later catch-up.
  An offline/pending request does not lock the UI. Only an **active initial
  monthly sync** takes over the awake screen, including metadata, staging
  and activation. Touch navigation and ordinary slides wait; the existing
  scheduler, alarm controls, worker cancellation and journal turns remain.
  Failed monthly work returns to Home with the existing retry and terminal
  storage-fault gates.
* Invitation taps show `Odpiram...` immediately. An unstarted refresh is
  discarded; pre-journal work is cancelled through the current owner.
  While HTTPS unwinds, committed reads can proceed under the SD arbiter.
  Conversion must release the decoder before rendering. Once journal
  preparation has succeeded, publication pauses while browsing instead of
  abandoning the swap. Navigation uses the reader-visible generation only.
* Opening reconciles reveal IDs with the committed record count and IDs.
  Failed reads or renders return to a retry prompt. Back preserves viewed
  state. The visible invitation can poll again after 30 seconds; the
  deadline resets at completion (60 seconds after failure) rather than
  immediately restarting overdue work. No refresh progress takeover.

### CYD interaction results

The temporary test build used the existing grace diagnostic, a separate
SD directory with copies of all 80 photos, state and invitation, and
read-only access to the Wi-Fi and Immich configuration. It injected tap
coordinates into the real input queue. Times below are individual host
command-to-render-log observations, not physical touch measurements or
worst-case guarantees. The log is emitted after successful JPEG rendering,
before the footer. The feedback handler took 19–20 ms.

| Case | Observed on CYD |
|---|---|
| Idle invitation | First memory 397 ms; next and previous rendered 2/76 and 1/76 |
| Pending refresh | Same-turn tap opened 1/76; request cleared without starting |
| Authenticated background metadata | 398 ms to 1/76 while worker still cancelling; gallery remained open after teardown |
| Background conversion | Injected a copied JPEG into the normal processing phase; worker was decoding. Cancellation 53 ms, SD release 52 ms, 643 ms to 1/76 |
| Back | Invitation again, 76 unviewed |
| Initial failure | Staged count 81 with 80 files: stayed blank until wake, progress visible after wake, ordinary navigation suppressed, failed validation returned to Home |
| Initial success | Entered monthly publication with 80 staged photos and 76 supplied reveal IDs. Activation 22.100 s including alarm; state save 423 ms; invitation 76, viewed no |
| Scheduled alarm | Injected eligible time after promotion, scheduled RING, muted WAV proved at 421 ms, timed STOP, active verification resumed |
| Explicit completion | Opened 1/76, tapped Končaj, returned Home; fixture reboot reloaded 80/76 viewed yes |

Two host checks initially sampled before Back and the failure-screen redraw
finished; subsequent status and navigation verified the transitions. The
test supplied monthly work at activation, not a calendar wait or full
redownload. The retry was requested explicitly. No physical touch,
new acoustic test or new power-loss injection. The journal-pause rule was
tested natively. The isolated directory was removed before installation.

### Installed Phase 1 beta

Normal Tiny 1.1.1 `de0548f13bb8cbe08b254565fe5cedbd0b1af579`,
1,406,864 bytes, SHA-256
`c4ff2f80e40756e165e701d6982a58e65c8dde7196ed5e30cb85127b0c3f4733`.
265 native and 46 Python tests, 26,100 PCM and 455 adapter assertions,
16 companion source tests and both Tiny and legacy builds passed.
[Firmware CI](https://github.com/LukaCek/mateja-clock/actions/runs/49020434967)
passed. Only CYD OTA0 was flashed. The installed binary and unchanged
OTA selection matched by digest; boot revision and selected slot agreed.

After reboot: all 80 numbered file sizes matched the prior inventory,
no swap journal or fixture, baseline 80, reveal **76 unviewed**. Disabled
06:55, days 127, snooze 10, volume 100 and the handled key were unchanged.
Home next and automatic random renders took 283 and 273 ms respectively;
six renders, zero failures at final status, NTP valid. The live invitation
was not completed. No NVS erase, settings migration or SD reformat.

## Temporary phone portal

Phase 2.1, 2026-12-13. From the alarm settings gear, only `Nastavi prek
telefona` is enabled. The existing Home alarm target remains reachable
even with an outstanding invitation. The portal reports version and photo
count. It has no endpoint for editing settings. There is no automatic
activation on Wi-Fi loss, added task, new firmware dependency or partition
change.

### Operating limits

The local request starts a wrap-safe 600,000 ms budget including owner
drain. An outstanding OTA request, installation or pending reboot prevents
entry. The loop pauses NTFY, defers photo work through the existing unsafe
conditions and waits for worker/lease release, including any necessary
journal completion. The session acquires the exclusive network lease,
stops STA and configures the radio in RAM before starting the AP. The
ESP32 RNG supplies 16 independent five-bit characters for WPA2-CCMP.
One associated station is allowed. The SDK QR renderer uses four white
modules on each edge and integer scaling. Manual SSID, password and
`http://192.168.4.1/` remain on the display.

The cooperative lwIP listener binds to the AP address only. It accepts
one active request (backlog one), up to 2,048 header bytes and three
seconds per connection. Responses stream from flash in chunks up to
1,024 bytes. DNS is best effort; discovery GETs for other hosts redirect
to the numeric address. Only a local Host and matching Origin can submit
the empty close form. Closing drops sockets, frees request storage,
shuts down the radio and releases the lease. Station reconnection uses
the existing credentials and waits for alarm playback to finish.

### CYD observations

The temporary build used read-only device-store access, a RAM schedule,
queued input and a diagnostic TCP client on the CYD. That client adds
a 4 KiB static response buffer and socket overhead. Ordinary sessions
used the real NTFY owner. Measurements below are sampled free heap /
largest free block, bytes, not allocator-wide instantaneous minimums.

| Stage | Web close | Touch cancel | Deadline |
|---|---:|---:|---:|
| Before | 96,432 / 47,092 | 95,292 / 45,044 | 94,856 / 47,092 |
| AP, TLS released | 137,052 / 90,100 | 136,116 / 86,004 | 135,660 / 81,908 |
| HTTP + DNS | 133,912 / 86,004 | 133,252 / 81,908 | 132,784 / 77,812 |
| Serving | 131,212 / 86,004 | 130,752 / 81,908 | 130,304 / 77,812 |
| Sockets and radio off | 172,232 / 86,004 | 172,016 / 86,004 | 173,016 / 86,004 |
| STA + NTFY restored | 95,292 / 45,044 | 94,856 / 47,092 | 95,828 / 47,092 |

Lowest serving sample 130,304 bytes. Loop/touch stack margins were
8,644/2,284 bytes in these cycles. Reconnected heap ended 604 bytes
below the starting sample, with the original largest block and no
consistent downward trend. This short run cannot exclude slow leaks.

* Injected taps traversed Home → alarm → settings → AP. Driver readback
  confirmed WPA2, one client maximum and the expected local address.
  Camera images required perspective correction, sharpening and module
  sampling before ZXing decoded the on-screen Wi-Fi payload. The test
  checked the SSID, security type and password format without logging it.
* The on-device TCP client received HTTP 200, status and 80 photos at
  the manual address, then confirmed the close response. A separate
  session ended via `Prekliči`. The real deadline was logged after
  cleanup at 600,008 ms. NTFY returned HTTP 200 and a random Home render
  took 265 ms after expiry.
* A scheduled occurrence injected while serving preempted the portal;
  muted WAV playback was proved at 410 ms. STOP restored Home and STA.
  A restart during an open session returned directly to Home/STA.
* During a separate real Immich metadata fetch, the settings screen
  sampled 76,464 bytes free / 42,996 largest. Portal entry waited about
  8.9 s for cancellation and worker release. Worker stack margin 2,320
  bytes. After cancellation, the deferred sync restarted, received
  records and held the lease past the harness's 60 s NTFY check.
  The edit response body then failed (`metadata_edits`, also seen before
  this change). No new generation was published. NTFY subsequently
  returned HTTP 200. Network recovery was verified, not a complete sync.
* The workstation's Wi-Fi scan was denied. **Subsequent user acceptance:**
  the owner verified QR scanning, joining the setup network and opening
  the Phase 2.1 portal on a real phone. Automatic captive discovery was
  not separately confirmed.

### Installed Phase 2.1 beta

Normal Tiny 1.1.1, `026263f532e4971bff8381c2b55d638cd6c35ef3`,
1,435,664 bytes (+28,800 vs Phase 1), SHA-256
`40e6fab679a8ea008e5c4055a718a9e6e6da45fd91f8b2b6a595df23af6d8398`.
PlatformIO reports 74,644 static RAM bytes (+32), 1,429,085 flash bytes
(+28,792). Tiny and legacy builds passed, along with 270 native tests,
47 Python tests including loopback DNS, HTTP and socket cleanup, 26,100
PCM and 455 adapter assertions and 16 companion source tests.
[Firmware CI](https://github.com/LukaCek/mateja-clock/actions/runs/49039693690)
passed. The fixture preceded the final HTTP trailing-data rejection and
format bound. Only the CYD OTA0 application was written; both the image
and unchanged OTA selection verified by digest. Boot reported the new
revision, Storage v2 and OTA0. Wi-Fi, NTP, NTFY HTTP 200, manual next
and automatic slideshow returned; six renders with no failures.

All 80 numbered file sizes matched the prior inventory. The disabled alarm
and handled occurrence were unchanged. The initial check showed baseline
80, reveal 76, viewed **no**. The first check after an unmonitored interval
and a fixture reboot showed 80/76, viewed **yes**. Automated input did
not enter or complete the gallery. The cause is unknown; continuity of
the initial flag is unverified. No attempt was made to rewrite it.
Immediately before and after the normal installation the flag was **yes**.

## Saved Wi-Fi networks

Phase 2.2, 2026-12-13. The existing ten-minute session supports up to ten
distinct SSIDs, manual hidden-network entry, password replacement, keeping
the current password, explicit open networks and confirmed removal. The
clock displays only the setup password. The website reports pre-session
and current connection state; it never receives saved passwords. Other
configuration sections remain marked as future work.

The loop tries the last successful profile first. On failure it requests
one asynchronous scan if there are alternatives, tries visible matches
by strongest RSSI and then hidden profiles. Each profile gets one 15 s
attempt per round with 60 s backoff after exhaustion. The SDK can retry
its first disconnect internally. Healthy links are left alone. No automatic
AP. No additional task, partition change or firmware dependency.

### Editing and security

`SetupPolicy.h` handles bounded fragmented requests; `SetupEdit.h` handles
bounded form decoding, typed outcomes and candidate validation. `PortalWifi`
owns the Wi-Fi-specific test and publishes through `TimeService` and the
[Wi-Fi A/B group](STORAGE-V2.md#phase-22-wi-fi-group). Future groups can
reuse the form, session and transport and commit independently.

HTTP and DNS bind both the AP address and its lwIP device. Wi-Fi POSTs
require local Host, exact Origin, a rotating session nonce, URL-encoded
form and explicit length. Limits: 2,048 header bytes, 512 body bytes,
one active request, three seconds. The empty close POST checks Host and
Origin. Script and style are local; responses are non-cacheable. SSIDs
are escaped for JSON and rendered as text. No password is prefilled.

During testing, the AP stays up while STA joins. Matching association,
security and a nonzero IP are required within 15 s. No internet test is
required; NTFY, Immich and OTA stay suspended. The ESP32 shares one
channel; a phone may need to rejoin using the same QR. Neither a test
nor a successful commit resets the session deadline.

### Device results

The diagnostic used read-only access to production NVS, the existing
network in RAM and **synthetic** records in a separate NVS namespace.
An on-device TCP client submitted two successive authenticated HTTP
edits (keep password, change hidden flag) and read back saved status
after each. Both obtained IP, the AP remained WPA2, and the page served
again. The same client received zero response bytes at the ordinary STA
address. This is local isolation evidence, not an external LAN test.

An early diagnostic cancellation exposed a radio shutdown race; one
attempt lost STA recovery and a subsequent trial rebooted. Final cleanup
stops the listeners and AP, disconnects STA, clears RAM station settings
and allows 500 ms for queued events before driver teardown and reconnect.
On the corrected build, cancellation during association returned to Home,
STA and NTFY HTTP 200 without reboot. A separate scheduled alarm during
association preempted the session; muted WAV was proved at **410 ms**.
STOP restored station operation. The isolated record survived restart.
Two full 10-profile records were measured and fixture keys removed.

| Sample (bytes) | Phase 2.1 | Phase 2.2 corrected fixture |
|---|---:|---:|
| Lowest page-serving free heap | 130,304 | 122,168 |
| Lowest sampled during two AP+STA tests | — | 121,620 |
| Smallest largest block during those tests | — | 73,716 |
| Before / after two sessions with NTFY | 96,432 / 94,856 | 93,352 / 90,448 |
| Loop / touch stack margin | 8,644 / 2,284 | 8,364 / 2,300 |

Phase 2.2 includes a 6 KiB diagnostic TCP receive buffer vs 4 KiB
previously. Largest block before and after the two sessions was 42,996
bytes. Observed maxima during the two successful edits: scheduler
**38.144 ms**, touch dispatch **38.189 ms**. Single-profile blob writes
took 6.605 and 7.430 ms; separate full-list writes took 39.801 and
11.995 ms. These are samples, not worst-case guarantees.

Chromium at 360 × 720 with simulated responses exercised add, hidden
SSID, password toggle, edit, open network and confirmed deletion.
Host tests cover unavailable/incorrect candidates, timeout and alarm
discard, malformed requests, migration, interrupted commits, corrupted
readback, capacity, signal ranking, no-network backoff and alarm during
scan. No incorrect password was tried against production. The 600 s
deadline was tested on hardware in 2.1; expiry mid-edit was simulated.
Real-phone editing, channel-change behavior and movement between two
physical APs, including downstream service recovery there, remain open.

### Installed Phase 2.2 beta

Tiny 1.1.1 `066c3b403685c8fa100eaf5664d3d3829e33ed65`,
1,446,544 bytes (+10,880 vs Phase 2.1), SHA-256
`3aa9a1ed60e0162fe008f3be019903db8fe2c186cd385f1b3082534233bccc2a`.
PlatformIO reports 75,524 static RAM bytes (+880) and 1,439,969 flash
bytes (+10,884). Both Tiny and legacy builds passed. [Firmware CI](https://github.com/LukaCek/mateja-clock/actions/runs/49050862589)
passed 273 native and 49 Python tests plus 26,100 PCM and 455 adapter
assertions. Local companion source tests: 16 passed, no companion upload.

Only the CYD OTA0 application was flashed. Application and unchanged
OTA selection matched by digest. First boot migrated the production
profile to a verified 116-byte record (revision 2, 7.257 ms blob write).
A second verified boot loaded one profile without another migration or
Wi-Fi write. Both boots connected, obtained NTP time and received NTFY
HTTP 200. No test profiles were added to production. All 80 numbered
photo file sizes matched, baseline 80/reveal 76 remained viewed, and
the disabled alarm and handled occurrence matched preflight. The normal
beta logged next and random renders at 309 and 215 ms respectively.

### Phase 2.3 — unified configuration beta

Use the same temporary AP, QR or numeric HTTP address below. Open a section
to edit one group. The ten-minute timer includes validation; closing cancels
unfinished tests. Setup owns the radio, so normal online services pause.
Local forms work offline. The SD space sample is from mount time.

* **Fotografije:** leave the key blank only for the existing HTTPS server.
  Discover albums six at a time or enter a UUID. The count is Immich's
  `assetCount`, not a scan of image types. Saving checks metadata (2–128)
  and pins the UUID; synchronization and shrink checks run separately.
  Legacy name-based records keep their existing trust root and album policy.
* **Sporočila:** blank topics retain the existing pair at the same server.
  To change them, enter an inbox and optionally an acknowledgement topic.
  Re-enter the token when changing server or CA. The read-only `/auth`
  check cannot prove publish permission. Changing routes starts a new
  checkpoint generation; old messages remain readable and old pending
  acknowledgements are not forwarded to a new route.
* **Obletnica:** confirm a valid, nonfuture date. This changes elapsed
  months, not the monthly trigger on the 11th or existing reveal history.
* **Posodobitve:** confirm `owner/repository` to change the source only.
  A repository format check is not a release check or an installation.
* **Stanje naprave:** refresh to see time, connection and memory readings.
  The pre-session NTFY state is identified separately from the setup pause.

The CYD fixture used a separate namespace alongside the installed records.
Ten Wi-Fi profiles plus date, repository, Immich and NTFY (1,024-byte
CA field) used 212 entries with 178 free. A 2,048-byte synthetic CA in
that duplicate configuration was refused by the GC/alarm reserve. Treat
save errors as failures and keep the previous settings. The fixture
removed only its own keys.

### Phase 2.2.2 — physical portal access verified

The normal Tiny beta tested and restored to OTA0 was `d1446e8e63919de3042e26230d96a38e3e1b1579`
(1,448,944 bytes, SHA-256 `de01df203a921e6a30128f092c4bb0b8a7f6f145c6489a8294e7395728238a61`).
The correction is in the connection instructions. No firmware or resource
change was needed for this qualification.

* **Phone:** the user scanned the QR and tapped the Wi-Fi authentication
  prompt. The settings and editing controls opened. Browser closure returned
  the clock to Home. An unsuccessful network test used incorrect credentials.
* **Samsung tablet:** the user enabled the browser's Nearby devices permission,
  opened the numeric HTTP URL manually and reported adding a hotspot profile.
  No automatic sign-in window appeared. The session expired at 600,009 ms;
  Home, station connectivity, 80 photos, anniversary state and alarm state
  were checked afterwards.
* **Controlled comparison:** a temporary read-only build used current storage
  and station policy with the Phase 2.1 status page, parser and IP-only binding
  in AP-only mode. On one ASUS adapter association, successive variants restored
  device binding, current parsing, the full page with JS/JSON, then the current
  connection queue and idle timeout. DHCP gave `192.168.4.2` with gateway and
  DNS `192.168.4.1`. Both Android- and Apple-style probes got an empty 302
  pointing at the numeric root. All 43 TCP exchanges had acknowledged server
  FINs and no resets. The status and full responses were 1,455 and 3,183 bytes;
  both browser layouts loaded on every variant. The normal image also passed
  a separate 11-exchange capture.
* The tablet had also failed with the old status page. The phone subsequently
  loaded a minimal read-only page, the original status page and the full UI.
  No server change was isolated as a cause of the earlier phone failure.
  Android connectivity probes can fetch `/` without a user-visible navigation.
  The [ESP-IDF 4.4.7 example](https://github.com/espressif/esp-idf/blob/v4.4.7/examples/protocols/http_server/captive_portal/main/main.c)
  supplies a redirect body for iOS; both clock versions used an empty redirect.
  Simulated probe results do not establish automatic opening on iOS.

## Recovery

Preserve live NVS, SD, partition table, OTA selection and coredump. Verify
the selected slot before writing any image. Prefer a known-good matching
Storage v2 application and verify it with `verify_flash 0x10000 <firmware.bin>`
for this OTA0 selection. The private 4 MiB historical archive SHA-256 is
`e2fc7643b0b36b97a63254f29571dfb4cd4182105f968ee4c1a584bafb83a2d5`.
Never write that full dump over live data. Historical OTA0 is SD-authoritative:
keep the hardware gate off, remove the original card, prepare a separate
disabled export and reconcile settings as in [Storage v2](STORAGE-V2.md).
Check disabled status, handled occurrence and time before allowing alarms.
