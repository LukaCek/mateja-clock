# GitHub Release OTA

## Version and release assets

`version.txt` is the only manually maintained firmware version. PlatformIO's
`tools/pio_version.py` compiles it as `MATEJA_CLOCK_VERSION`; the release
workflow requires tag `v<version>` and generates `mateja-clock.bin` plus a
compact `manifest.json` containing product, version, filename, size, and
SHA-256.

The clock rejects wrong products/filenames, malformed numeric semantic
versions, firmware smaller than 64 KiB, firmware larger than the inactive slot,
malformed SHA-256, equal versions for installation, and downgrades.

## Flash layout

The 4 MiB CYD uses `partitions/ota_4mb.csv`:

| Partition | Offset | Size |
| --- | ---: | ---: |
| NVS | `0x9000` | `0x5000` |
| OTA metadata | `0xE000` | `0x2000` |
| `ota_0` | `0x10000` | `0x1F0000` (2,031,616 bytes) |
| `ota_1` | `0x200000` | `0x1F0000` (2,031,616 bytes) |
| coredump | `0x3F0000` | `0x10000` |

There is no flash filesystem; NVS holds device preferences and SD holds media and history. The first
installation must be a CH340 serial upload because the old `huge_app.csv` table
has no inactive app slot. Never flash the ESP32-C3 `/dev/ttyACM0` device.

## Configuration

Secrets are not compiled into release firmware. Runtime service settings
live in NVS. The public GitHub repository identifier uses this legacy
`/clock/config/ota.json` provisioning format:

```json
{"repository":"OWNER/REPO"}
```

Provision ntfy and OTA over USB and restart:

```bash
python3 tools/upload_ntfy_config.py
python3 tools/upload_ota_config.py OWNER/REPO
```

Provisioned credentials never belong in `assets/sd/`.

## Commands and safety

```text
!ota status
!ota check
!ota update
```

`check` downloads only the manifest. `update` explicitly streams a newer valid
release into the inactive slot in at most 1 KiB chunks. Installation is never
automatic at boot.

- TLS uses a Mozilla-derived CA bundle and hostname validation; there is no
  `setInsecure()` fallback.
- Redirects are HTTPS-only, limited to five, and restricted to `github.com`
  and `release-assets.githubusercontent.com`.
- Ntfy's stream is paused while OTA owns the constrained TLS heap, then resumed
  using its processed-ID checkpoint.
- The current boot slot is unchanged until byte count, release SHA-256, ESP
  image validation, and partition validation all succeed.
- OTA cannot start while Ringing/Snoozed, alarm audio is active, time is
  invalid, or a scheduled alarm is within 15 minutes.
- Alarm activity during transfer aborts OTA before boot selection. Reboot is
  deferred while alarm state/audio/safety window is unsafe.

## Rollback

Arduino's immediate first-boot confirmation is overridden. A newly installed
image remains pending until setup has a verified alarm configuration, the touch
task started, the WAV exists if SD mounted, and the normal loop has run
at least 100 times over at least 15 seconds. A definite local health
failure marks the image invalid and reboots to the previous slot. C3/network
absence is not a rollback criterion.

The historical SD-only image cannot safely consume a changed NVS schedule.
See [rollback precautions and qualification](STORAGE-V2.md#rollback).


## Phone portal (Phase 4)

The existing OTA section now supports **Preveri posodobitve** and
**Namesti najnovejšo posodobitev**. Both require confirmation against the
currently saved repository. Saving a repository never starts OTA.

1. Select the action and confirm. The request is staged in the current
   setup session only; nothing is downloaded yet.
2. Press **Zapri sejo** in the browser. Only a completed explicit browser
   close response transfers the request into the main-loop queue. The AP
   stays up for the browser to close its side of the connection within the
   existing three-second socket deadline. A reset or timeout discards it.
   Closing with the physical button, timeout, alarm, USB restart/stop,
   or an unsuccessful close response discards the staged request.
3. After the AP shuts down, its TLS worker drains, and normal station
   operation resumes, the queue waits up to 120 seconds for Wi-Fi and
   valid time. The existing alarm safety window is checked before
   dispatch. An alarm, expiry or reopening setup cancels the intent.
4. The existing OTA engine performs the requested operation. No new
   credentials, partition or persistent install flag are required.
   Open setup again after the operation finishes to see the last checked
   version or error. If a newer image boots, the installed version is
   authoritative. Installation always rechecks the latest release.

The USB commands remain available outside setup. The CYD paused alarm
evaluation for 13.30 seconds during a synchronous GitHub manifest check.
A temporary task now owns DNS, TLS, redirects and response headers. On
cancellation it can finish an in-flight call, but the main loop keeps
evaluating alarms and discards the result. Only after handoff does the
loop read the body, write flash or select a boot slot. Image verification
and flash operations remain synchronous. `[UI] ota_scheduler` reports
evaluation gaps for one operation, including the last pump turn.
The portal does not implement Internet-based remote control; a person
near the clock opens the local setup session and confirms the action.

Release qualification: install this candidate over USB first, then
exercise check against the current equal-version public release. For a
real install, use a verified higher-version normal Tiny release on a
controlled public test repository (or an explicitly approved real
release). GitHub releases/latest excludes prereleases and drafts.
Do not publish an unqualified image as the real latest release.
Restore the intended repository afterwards. Preserve production data and
verify the inactive slot, hash, boot health, alarm and service recovery.
