# Storage v2: ownership and qualification

Development only. Historical tests below are labelled separately from the
storage diagnostic. Neither test logs, microphone data, personal content,
flash readbacks nor firmware backups are part of this repository.

## Inventory and budget

The 4,194,304-byte CYD readback matched the generated partition table.
NVS is at `0x9000` (20,480 bytes), OTA data at `0xe000` (8,192 bytes),
applications at `0x10000` and `0x200000` (2,031,616 bytes each), coredump at
`0x3f0000` (65,536 bytes). No layout change. `nvs_get_stats` before provision:
**630 total / 158 used / 472 free**. Per-namespace live entries:
`nvs.net80211` 79, `phy` 66, `cyd-diag` 7, `dhcp_state` 1, `misc` 0,
plus five namespace entries. The SDK data was left alone. No credential
values were logged. `WiFi.persistent(false)` is set before enabling STA.

`mateja2` is the normal namespace. `mc2trial` is the isolated grace fixture,
`mc2dev` for other worker diagnostics. Blob totals include a 12-byte header;
entry estimates include the NVS blob index and one chunk header per copy.

| Group | Authority / source of first import | Payload / record bytes | Two copies, entries |
|---|---|---:|---:|
| Alarm | enable, hour, minute, weekday mask, snooze, volume, handled key from settings.json (141 bytes observed) | 14 / 26 | 6 |
| Display | manual brightness, previously volatile | 1 / 13 | 6 |
| Anniversary | relationship date from validated history header | 4 / 16 | 6 |
| Wi-Fi | validated wifi.json | 42 / 54 | 8 |
| ntfy | URL, topics, token and optional custom CA from ntfy.json | 156 / 168 | 16 |
| Immich | endpoint, key and album from immich.json | 130 / 142 | 14 |
| OTA | repository from ota.json | 37 / 49 | 8 |

Observed payloads, not upper bounds. **64 blob entries** plus namespace,
four service migration flags, alarm fence and completion flag = **71**
additional entries with these values before optional reset/diagnostic keys.
**Measured after seeding every group: 229 used / 401 free**, including
70 entries in the diagnostic namespace plus its namespace entry. This
leaves 275 entries above the 126-entry GC reserve. The injected mount
flag used one additional entry (230 used / 400 free). Offline with SD
mounted the diagnostic reported 198,176 B heap free / 110,580 B largest.
Boot free heap was 252,784 B vs 253,124 B in the pre-storage probe;
this delta includes diagnostic code and NVS bookkeeping.
Admission reserves 126 entries for garbage collection and another 24 for
critical changes on non-alarm writes. Large optional certs may exceed the
budget. Provisioning can fail without changing the table. The budget guard
is conservative; NVS can still reject writes because of page fragmentation.
The pinned Arduino startup's automatic format-on-error is suppressed by
linker wrapping `nvs_flash_init`; errors propagate instead.

### Phase 2.2 Wi-Fi group

The inventory above predates the saved-network list. The outer envelope,
namespace and keys `4a`/`4b` are unchanged. The payload is `WF`, format
byte 1, count and preferred index, followed by 0–10 occupied records
(33-byte SSID, 65-byte password including terminators, one hidden byte).
One profile takes 104 payload bytes. Ten take **995 bytes / 1,007 bytes
including the header per copy**. On the CYD, two full blobs consumed
68–69 entries depending on chunk placement. The isolated namespace used
70–71 including `wrev` and a test ownership key, excluding its namespace
entry. `nvs_get_stats` measured 328–329 free of 630 **while the existing
production groups were still present**. At least 202 entries remained
above the 126-entry GC reserve, or 178 after the alarm allowance.
Only fixture-owned keys were removed.

The loader recognizes the legacy JSON payload and validates the first
profile before staging a new revision. A failed migration can still use
the old record. The Wi-Fi-only `wrev` publication limit advances after
commit, CRC and byte-for-byte readback. A staged newer blob without the
publication update is ignored on reboot. No profile is evicted. Deleting
the final profile writes a valid empty list so SD import cannot revive it.
Deletion is logical, not secure erasure of old flash pages. Profile lists
are excluded from SD snapshots; re-provision after disaster recovery.
Pre-2.2 firmware cannot decode the list; keep a private copy of credentials
for USB recovery before downgrading. A routine successful reconnect to
the preferred network does not write NVS.

The 45-second slideshow interval, 30-second invitation poll, time zone,
display rotation, touch mapping, album convention and audio pipeline are
code constants. Screen blanking, slideshow cursor, transient UI, snooze
deadline, network connections and RTC estimates are runtime only. The C3
owns RTC hardware. `admin.json` has no runtime reader. SD holds WAV, emoji,
photos, downloaded assets, working files, manifests, generations, audit,
message history, replay/ack state and anniversary history/IDs. The date
in the history header remains for file compatibility; NVS overrides it.
Without SD, ntfy ingestion and photo work are suspended.

## State and recovery

Records are little-endian: CRC32, 32-bit revision, 16-bit payload length,
schema 2, group ID, payload. The CRC covers everything after itself.
Provisioning seeds both slots at one revision. Further changes use only
the inactive slot. Each commit is read back, length/CRC/revision checked
and byte-compared. No counter wrap. Service groups migrate independently.
Original SD files remain private legacy evidence. Only a valid v1 primary
with all alarm fields and a valid `handled_occurrence` (zero or a civil
minute) can authorize a schedule. An older `.bak` cannot authorize it.
An interrupted first write can finish from a verified first record. A
completed group never depends on successful SD reads to load.

Before any later critical replacement, a separate NVS counter names the
required revision. A torn transaction, missing newest revision, incompatible
schema, conflicting pair or invalid occurrence inhibits the schedule and
displays a warning. A save error is not success: keep the clock powered,
check `!storage status` and correct the fault. If flash refuses even the
counter write there is no way to guarantee a new dismissal after power loss.
STOP silences audio first. Explicit saves are synchronous. Slider-like
changes (physical volume and brightness) settle for three seconds. No
periodic NVS writes for time, playback, network activity or redraws.

Backup checks start five seconds after changes or boot, only when armed
and idle with valid time and more than two minutes before the next alarm.
The 44-byte allow-listed snapshot contains revisions, schedule/handled key,
brightness and date. Equal content is skipped. Read both generations, write
and verify `v2.tmp`, then promote over the older slot and reopen to verify.
Keep the current good slot. Retry a failure after five minutes. Reboot to
retry mounting a missing card. No service JSON, credentials, history or
photos enter this backup. Neither SD nor NVS is assumed encrypted.

With NVS loss and v2 evidence on the card, automatic legacy import is
blocked. `!storage restore-disabled` requires an unavailable alarm and
restores disabled, retaining the greater recoverable handled key. Re-enter
service settings via `tools/upload_{wifi,ntfy,immich,ota}_config.py`.
Review settings before arming. `!storage factory-reset` writes a tombstone
before deleting app records; repeat if interrupted. It does not sanitize
old flash pages or remove legacy SD files. A completely blank or replaced
flash **and** an unmarked old card are indistinguishable from first install:
keep obsolete cards out of service.

## Rollback

Before first deployment ensure that the rollback slot is storage-aware or
that legacy media cannot arm a stale schedule. Bootloader rollback cannot
teach an old image to read NVS. Keep the hardware alarm gate off. Power
down, remove the original SD and retain it untouched. With a trusted host,
choose the latest verified `v2.a` or `v2.b` snapshot by header revision.
Prepare an empty `clock/config` on a **different** card:

```sh
python tools/export_legacy_disabled.py /path/to/v2.a /spare/clock/config
```

The tool checks CRC, schema, bounds and calendar fields, refuses a nonempty
destination and writes only a v1 disabled schedule including its handled
key. Without a trusted snapshot, boot without a card and provision from
scratch on a spare. Verify the running and selected partitions and use only
the known application slot image, never a full flash restore. If boot
selection was changed, restore and verify the corresponding slots and
original OTA data together. Check `!alarm` shows disabled, review the
clock, occurrence, volume, days and next trigger before manual activation.
Legacy changes do not flow back to v2. Retire obsolete media and reconcile
the schedule manually when crossing versions again.

## Evidence and limits

The supervisor checked the historical 4 MiB recovery SHA-256, layout,
application bytes and OTA selection, disabled software alarm, open physical
gate and idle photo worker before testing. Only the approved CYD CH340
by-id port was used. Tests suppressed RTC writes and automatic photo sync.
The UART time was read from the unmodified C3. The grace diagnostic used
an isolated schedule and capped playback. SD absence was **injected before
SPI initialization**, not card removal. The test did not measure mechanical
contacts, battery retention or calibrated acoustic latency.

| Gate | Result |
|---|---|
| Host regression | **PASS** 263 native, 38 Python including static contracts and a UBSan build of the actual store with fault-injecting NVS/SD, 16 companion source, 26,100 Tiny core and 455 adapter assertions. Native sources and tests only on the companion. |
| Migration and independence | **PASS** Representative v1 schedule, enabled, seven days, one-minute snooze, volume 23 with an existing valid handled key. Loaded after reboot; time edit survived another reboot without SD. Disabled state survived both an SD-less reboot and return of the original, still-enabled fixture. Real service files were read only; JSON sizes above. |
| Offline sound and controls | **PASS** DS1302 scheduled occurrence recognized during the due minute without Wi-Fi or SD. PWM at 10,013 ms, serial snooze, re-ring 11 ms after its monotonic deadline, PWM at 10,012 ms. Both 22,050 Hz microphone captures contained the expected consecutive 262, 392 and 440 Hz notes. STOP saved the occurrence; reboot during grace did not ring again. These are firmware timing and separate sound evidence, not calibrated end-to-end latency. |
| Interruption and restore | **PASS** Committed a diagnostic revision fence then rebooted without writing the corresponding blob. `!storage status` reported unavailable; explicit SD restore produced a disabled schedule and preserved the handled key. This simulates the transaction cut, not power removal mid-sector. Host faults also covered individual sets/commits, corrupt readback, unsupported schema, full storage, failed promotion, reset interruption, and disabled export from a real serialized snapshot. |
| WAV, photos, ntfy | **PASS** for bounded regression. After SD return, a +180 s fixture rang during an authenticated stream. WAV microphone correlation magnitude 0.368 over two seconds, worst refill gap 22.898 ms, automatic reconnect and two pause/reconnect cycles (four HTTP 200 streams total). Three random photos rendered during settling. No live messages were sent. |
| Settling | **PARTIAL** Minimum sampled compatible free/largest during TLS 48,940 / 47,092 B; actor stack watermark 5,824 B. Immediate close readings 102,000 → 101,776 → 101,544 B; after 130 s, 102,660 B free / 94,196 B largest. The immediate decline recovered in this run. No-SD stop: 194,216 / 110,580 B. Not a multi-hour soak. |
| Live services | **PARTIAL** Earlier authenticated Immich metadata, JPEG worker validation/render, isolated generation swap, host ntfy replay/ack and anniversary gallery/history/30 s eligibility passed. **NOT TESTED** live isolated message delivery/ack, full remote Immich transfer, target anniversary refresh with new assets, HTTPS OTA download: no isolated writable services or authorized release fixture. |
| Card reliability | **FAIL** Earlier Tiny and recovery boots both hit FatFs `FR_NOT_READY`, sometimes on three successive boots; both later mounted. CS is now driven high before SD SPI, with one boot-only retry after 50 ms at 4 MHz instead of the usual 10 MHz. No format, hot-loop remount or retry while ringing. The pinned driver releases the drive on mount failure and has its own blocking timeouts. Successful subsequent boots cannot identify the cause. |
| Physical gates | **NOT TESTED** Power off both boards for two minutes and check advancing RTC before NTP; with power disconnected inspect/reseat the card, check socket contacts, test known-good supply/cable and a separate known-good FAT32 card, compare cold-boot logs and measure the rail during initialization. Then qualify physical STOP/SNOOZE, switch, pot/mute, touchscreen latency, measured sound onset and actual card absence on a storage-aware build. |

Run `pio test -e native`, `python -m pytest -q tests` (with Pillow,
pytest and a host C++ compiler), `bash experimental/tiny-wav/tests/run_host_tests.sh`
and `pio run -e cyd_tiny_wav_development -e cyd_quality_deploy -e cyd_grace_diagnostic`.

The first v2 diagnostic measured 6.248 ms for the no-SD time edit,
7.543 ms for STOP persistence **after silence**, and 7.222 ms to disable.
The first version's synchronous SD snapshot took 172–214 ms, motivating
separate guarded idle-loop passes. The later build also seeds both slots
on first provision. Tests of snooze and the network settling window above
used the earlier diagnostic. No background storage task was added.

**PASS — final diagnostic.** A fresh migration populated both slots.
Three rapid brightness commands produced one display revision. Initial
two-copy writes reported 4.587 ms for brightness, 4.897 ms for the
synthetic relationship date, 5.519–6.980 ms for services and 29.940 ms
for alarm seeding (blob timing excludes first fence and completion).
Subsequent schedule/enable writes including the fence took 7.213–7.665 ms.
Idle snapshot verification peaked at 15.189 ms for unchanged data and
70.532 / 76.237 ms per pass for two promotions. These samples do not bound
faulty-card latency. No snapshot step runs while ringing or snoozed.

With SD suppressed from boot and Wi-Fi off, the real DS1302 crossed
12:59 → 13:00 and triggered at second zero. A separate injected wall
sample triggered exactly 600 seconds late. Both microphone captures
matched the opening melody; fallback timestamps were 10.012 and 10.013 s.
Serial STOP persisted in 7.170 and 7.380 ms. Reboot and return to the
handled minute produced `occurrence_already_handled`; a fresh occurrence
at +601 seconds produced `outside_eligible_window`. SD returned on reboot
and a new backup was verified. Successful final SD mount attempts used
10 MHz; this does not establish that the retry fixes `FR_NOT_READY`.

Normal Tiny: 74,460 B static RAM (+136), 1,410,645 B PlatformIO flash
(+6,020), binary 1,417,216 B (614,400 B slot margin), SHA-256
`50b073730f9c495d9d1e74931445d7b5a3a0e4e3c5a5ef01cda79dc02457a54f`.
Legacy audio build: 76,616 B static RAM, 1,699,561 B PlatformIO flash.
Grace diagnostic: SHA-256
`448e877001a0a3832cb736aba45ff3ad977e2357d5af973cc7f0a54249e63fee`.

## Installed state

**PASS — local OTA and recovery.** USB-staged OTA1 entered pending validation
with SD suppressed. Forced local-health rejection logged rollback. A first
supervisor timed out matching the rejection log; a focused repeat confirmed
`running=ota_0 boot=ota_0` after rejection. A second pending OTA1 boot with
SD still absent passed normal health and reported `running=ota_1 boot=ota_1
image_state=valid`. A local manifest for the normal binary passed the
firmware parser and slot checks. No HTTPS update or release was issued.

After SD returned, diagnostic cleanup succeeded: **159 used / 471 free**
(only the empty namespace entry above baseline). The supervisor restored
and digest-verified both original slots and OTA selection, excluding NVS,
partition table and coredump. Recovery boot mounted the existing card and
loaded the original disabled schedule and four-photo manifest. **The
installed recovery is SD-dependent.** It is not the development candidate.
Cross-version schedule transfer remains **PARTIAL**: disabled export passed
host testing; no production schedule was replaced to test that export.

| SHA-256 | Image |
|---|---|
| `d652eb41b79a7804ead93a593c9ff1634870be5aa4248028e6476128cebd639b` | Installed OTA0, selected |
| `01cdb533f6336ca1abd539eea041d3c9b966a394789b2e51f76552ddd4214e05` | Restored OTA1 |
| `f94c5d786a7a8fab06ac5d10e33bf37711a6697636dc037559ea19cc410a17f0` | Original OTA selection |
| `e2fc7643b0b36b97a63254f29571dfb4cd4182105f968ee4c1a584bafb83a2d5` | Preserved private recovery archive |
