# Mateja Clock

Romantic bedside alarm clock and offline photo frame for the two-USB ESP32-2432S028 CYD.

Phases 0 through 4 are complete. The verified platform is an ESP32-D0WD-V3 revision 3.1 with 4 MB flash, ST7789 display at 320 x 240 landscape rotation 3, calibrated resistive touch, and an 8 GB FAT32 card labeled `MATEJA_CLK`.

The clock runs an offline photo slideshow with NTP time, a fully local persistent weekday alarm that plays WAV over the speaker, and a persistent love-message inbox fed by a self-hosted ntfy server and shown as popups, a list, and full-text detail on the display.

## Storage v2 development branch

Build the **normal Tiny beta** in a clean Git checkout with
`pio run -e cyd_tiny_wav_development`. Match the `[BETA]` revision and binary
hash in the [beta report](docs/BETA-1.md); OTA version `1.1.1` alone cannot
identify this build. This is a development branch, not a stable release.
The [storage qualification](docs/STORAGE-V2.md) covers separate diagnostic
namespaces and configuration-safe rollback.

Beta CI runs host regressions and checks the Tiny artifact on branch pushes
and pull requests. It does not flash hardware. The general serial reference
below also covers development targets: the normal Tiny beta excludes test
fixtures, failure injection, worker probes, synthetic messages and handled-day
reset. Use `!d` for service gaps and `!alarm test` for a manual audition.

**80/80 photos synced and rendered on the CYD** after targeted regeneration
of 18 older SOF1 previews. Immich publishes a complete generation; one
unsupported preview can block new photos while the previous slideshow stays
available. See the [JPEG compatibility audit](docs/IMMICH-PREVIEW-AUDIT.md)
and [device results](docs/BETA-1.md#complete-80-photo-sync--2026-12-12).
The [incremental publication follow-up](docs/BETA-1.md#incremental-gallery-publication)
addresses the original 24.515 s dispatch stall. Use `!d` to check both
scheduler and touch dispatch gaps.

The monthly anniversary sync becomes eligible on the 11th at local
midnight. When the clock can sync, an awake display shows progress.
Once the invitation is ready, tap it to open the saved memories even
during a refresh. **Nazaj** returns to the invitation; **Končaj** marks
the set viewed. See the [interaction checks](docs/BETA-1.md#anniversary-interaction).

* **Internal NVS:** the alarm (enable, local time, weekdays, snooze, volume,
  handled occurrence), brightness, anniversary start date, Wi-Fi, ntfy,
  Immich and OTA repository. Each group uses versioned CRC-checked A/B blobs.
  Writes commit and verify the inactive slot. The alarm revision must also
  match a separate write-ahead counter. A suspect schedule is inhibited and
  flagged on Home; check `!storage status` and review settings before rearming.
* **SD:** WAV, photos, downloads, generations, emoji, message/checkpoint and
  anniversary history, audit, temporary files and disaster-recovery snapshots.
  Without SD the clock still uses the DS1302 or NTP, evaluates alarms through
  **600 seconds** late, supports monotonic snooze and saves STOP. It shows an
  ordinary clock with an SD notice. The existing melody starts after about
  ten seconds without WAV. Invalid time still pauses wall-clock scheduling.
* **Migration:** boot once with the original card. Existing NVS wins. Only
  validated legacy settings are imported, without deleting the originals.
  Missing or invalid settings leave a visible warning; retry with the card
  after reboot or deliberately save a schedule. Do not edit the old JSON
  to update NVS. Use the USB provisioning tools below. Treat both the original
  card and flash as private; NVS encryption is not assumed.
* **Recovery:** `/clock/config/v2.a` and `v2.b` are alternating, verified
  non-secret snapshots. With no valid alarm record, `!storage restore-disabled`
  restores alarm settings **disabled**, brightness and the saved anniversary
  date. Verify the schedule before enabling. Re-provision Wi-Fi, ntfy
  (including topics/token/custom CA), Immich and OTA. `!storage factory-reset`
  deliberately removes application settings and blocks automatic legacy
  import, even with the original card. It does not erase the card or other
  NVS namespaces. `!gift-reset-full` is a different operation: an SD rebuild.

**Rollback:** old firmware reads stale SD settings. Keep the hardware switch
off and the old card out when reverting. Use a separate card with the
[disabled legacy export procedure](docs/STORAGE-V2.md#rollback) before
reviewing/re-enabling anything. Never erase NVS or flash a full-board dump.

## Photo Preparation

Install the pinned PC dependencies and prepare photos:

```bash
uv pip install --python .venv/bin/python -r tools/requirements.txt
./.venv/bin/python tools/prepare_photos.py \
  --input ~/Downloads \
  --output ~/Downloads/mateja_clock_photos
```

The tool never changes source images. It writes display JPEGs and the ESP manifest to the output root, a private `source_manifest.json`, and paginated sheets under `contact_sheets/`.

## SD Deployment

Mount the prepared FAT32 card, then run:

```bash
./.venv/bin/python tools/copy_photos_to_sd.py \
  --source ~/Downloads/mateja_clock_photos
```

Use `--replace` only when intentionally replacing an existing clock photo dataset. The helper requires a removable FAT volume labeled exactly `MATEJA_CLK`, preserves unrelated files, verifies every copied file, and synchronizes the filesystem. It never formats the card.

## Firmware

The clock remembers up to ten 2.4 GHz Wi-Fi networks in NVS. Use
[phone setup](#phone-setup) to test and save a network. For local USB
recovery, create the ignored header from the example and provision one
profile (the matching SSID is updated, other profiles are kept):

```bash
cp include/wifi_credentials.example.h include/wifi_credentials.h
# edit the SSID/password, then:
./.venv/bin/python tools/upload_wifi_config.py
```

The USB recovery path trusts the supplied credentials without a radio test. The real
`wifi.json` is never committed. The firmware builds and boots without the file:
it stays responsive offline and shows `--:--` only without a valid time source.

The display and touch panel are mounted 180° from the original orientation, so
the firmware uses `setRotation(1)` and mirrors the calibrated touch coordinates
on both axes; the logical UI stays 320×240.

Ntfy runtime configuration is also NVS-backed. Migrate the ignored local header
without printing its access token:

```bash
./.venv/bin/python tools/upload_ntfy_config.py
```

For Immich, create a private file outside the repository with lines
`IMMICH_URL=https://photos.example.org` and `IMMICH_KEY=replace-me`.
Run `python tools/upload_immich_config.py --credentials /private/path`
and restart. The fixed album name is `Mateja CLK`.

Firmware versioning and GitHub Release OTA are documented in `docs/OTA.md`.
Use `!ota status`, `!ota check`, and `!ota update`; installation is explicit,
TLS-verified, writes only the inactive OTA slot, and defers reboot around alarms.

Build and monitor (use slot-only programming per the recovery instructions):

```bash
pio run -e cyd_tiny_wav_development
pio device monitor -e cyd_tiny_wav_development
```

The Phase 2 Home boots to a random SD photo, synchronizes Europe/Ljubljana time over NTP, and advances to a non-repeating random photo every 45 seconds. It renders a lower readability gradient while streaming each JPEG, so no full-screen framebuffer is required.

Tap the right half for the next photo or the left half for the previous photo. The top-right mail control opens the message list.

## RTC Coprocessor (DS1302)

The main board never bit-bangs an RTC. A tiny ESP32-C3 SuperMini owns a DS1302 (3-wire) and streams the UTC time to the CYD over a fixed UART link once per second. NTP stays the master time source when Wi-Fi is available; a valid RTC keeps the clock running across reboots and Wi-Fi outages.

Wiring (P3 header, common ground, framed binary `rtclink-common` at 115200 8N1):

| C3 SuperMini | CYD (ESP32-2432S028) |
| --- | --- |
| GPIO21 (U0TXD) | GPIO35 (UART RX, input-only) |
| GPIO20 (U0RXD) | GPIO22 (UART TX) |
| GND | GND |

CYD P3 GPIO21 is the backlight and is not used by the link. The old P1/UART0
(GPIO3/GPIO1) route was rejected: the CH340 shares those nets and holds GPIO3
HIGH whenever the CYD 5 V rail is powered. The C3 sends `SOF 0xAA | VERSION=1 |
TYPE | LENGTH | PAYLOAD | CRC16` frames: `RTC_TIME`/`RTC_INVALID`,
`ALARM_SWITCH_*`, `VOLUME_CHANGED`, `SNOOZE_PRESSED`; the CYD sends
`SET_RTC_TIME`, `REQUEST_STATUS`, `PING`. C3 firmware builds, all 16 self tests,
and the full link specification live in the separate `/home/luka/Work/ds1302-test` project (CYDTest P3 bench verification: electrical GPIO, raw UART, framed protocol, and reset recovery all passed).

The CYD `RtcLinkService` runs this framed protocol on P3 (GPIO35/GPIO22 over `Serial1`), so the physical snooze button, alarm switch, volume pot, and DS1302 time all reach the main firmware without sharing the USB console UART.

While NTP is unavailable the TimeService falls back to the coprocessor epoch, so Home, the alarm, and message time labels all keep working offline.

## Messages (Phase 4)

For ntfy pushes, create the ignored local migration header from the example,
fill in your self-hosted server details, then upload them to the clock:

```bash
cp include/ntfy_credentials.example.h include/ntfy_credentials.h
./.venv/bin/python tools/upload_ntfy_config.py
```

The upload helper uses `/clock/config/ntfy.json` as the NVS provisioning identifier without printing the bearer
token. Release firmware contains no private ntfy topic or token. TLS always
fails closed against the embedded public trust anchor or the optional NVS-stored
custom CA.

The clock streams `GET <base>/<topic>/json?since=<lastId>` over TLS and only ingests `event=="message"` events, deduplicating by ntfy `id`. Resuming with `since=<id>` makes the stream lossless across reconnects and reboots; an HTTP 400 "invalid since" (e.g. a stale local checkpoint) automatically falls back to `since=latest`. Messages are stored newest-first in `/clock/messages/messages.json` (up to 100, oldest-READ-first pruning) and survive reboot. When a new unread message arrives while Home is idle, a 4.5-second popup appears near the bottom edge. Tap the top-right corner to open the list, then tap a row for the full text; opening the detail marks the message read and posts a "seen" acknowledgement (`POST <ackTopic>` with `X-Sequence-ID`) back to your ntfy server. Because the CYD cannot keep two TLS connections at once, the stream pauses briefly for the ack POST and resumes from `since=<id>`, and any ack still pending at boot is re-queued automatically.

The alarm always outranks messages: it never shows a popup, and a ringing alarm overrides everything.

## Alarm (Phase 3)

Tap the bottom-right alarm control to open the Slovenian settings screen. Toggle the enable switch, wrap hour/minute with `+`/`−`, select weekdays with the P–N buttons, and press `Shrani` to save to internal flash.

### Phone setup

Tap the gear beside `Budilka`, then `Nastavi prek telefona`.
Scan the Wi-Fi QR or join `MatejaClock-Setup` using the password shown on
the clock. Stay connected even if the phone reports no internet. If Wi-Fi
settings show **Sign in** or **Authentication required**, tap that prompt.
Otherwise open `http://192.168.4.1/` in a browser, including `http://`.
Some devices never open a sign-in window automatically.

If Android shows a browser permission prompt or the address is unreachable
despite being connected, check **Settings → Apps → your browser → Permissions**.
On the tested Samsung tablet, allowing **Nearby devices** and reopening the
address enabled access. Only one device can join at a time.
The portal shows firmware version, photo count, saved networks and connection status.

Use **Dodaj Wi-Fi omrežje** to enter an SSID, including a hidden one, or
**Uredi** to edit that network. Choose a new password, keep the current one
when editing, or explicitly select an open network. **Preizkusi in shrani**
requires association and a local IP, not internet access. If the phone drops
off during a channel change, reconnect with the same QR and reload the page.
You can make several changes before closing. At ten networks, use **Odstrani**
and confirm a deletion to free a slot. No automatic eviction.

Use `Zapri sejo` on the phone or `Prekliči` on the clock. An alarm or the
ten-minute deadline also ends the session. Completed saves survive closure;
pending edits are discarded. A new session gets a new password;
forget the previous network on the phone if it tries the old one.
See [CYD results and limits](docs/BETA-1.md#saved-wi-fi-networks).

### Alarm operation

At the configured time the clock shows `Dobro jutro ♥` with the current local clock time and plays `/clock/audio/alarm.wav`. Press **Dremež +10 min** to snooze (re-rings after 10 minutes) or **Ugasni** to stop. While Snooze is active, Home shows a compact coral `Zzz` pill at the right-center; tap it to cancel Snooze and resolve the original scheduled occurrence. Stopping keeps the alarm enabled and resolves that exact local scheduled occurrence (local date plus configured HH:MM). A later alarm-time edit on the same day produces a different occurrence and can ring normally. A debug `!alarm reset-day` clears the handled occurrence for an immediate re-test.

Tiny uses mono PCM16 at 22,050 Hz, a squared volume curve and six 256-frame DMA blocks on I2S0 DAC2/GPIO26. The main loop supplies PCM between ringing-screen bands and silences audio before STOP persistence. Exactly one alarm is supported.

Tap the top-left Home heart to blank only the display backlight. The clock, alarms, C3 link, SD, messages, and slideshow remain active. The first touch anywhere wakes the backlight at the saved manual brightness and is consumed; a ringing alarm wakes the display automatically.

If `alarm.wav` is missing, the firmware falls back to a built-in melodic tone sequence.

### Local USB service (115200 baud, 8N1)

Send one ASCII command per line, prefixed with `!` and terminated by Enter.
These commands are built into normal firmware. The CYD USB console is trusted;
there is no network command endpoint or separate login.

| Command | Action |
| --- | --- |
| `!help` or `!h` | List commands for this build. |
| `!setup start` | Request the same setup session as the clock menu. A second start is busy and does not extend the session. |
| `!setup status` | Report `state`, `remaining` seconds, `ap` IPv4 address (`-` if down), associated `clients` and `http` listener state. |
| `!setup credentials` | Only while serving, print the temporary AP SSID and password. Exclude this response from logs. Stored network and service secrets are never returned. |
| `!setup stop` | Cancel a pending or active session. Wait for `idle` after driver cleanup. |
| `!setup restart` | End the old session and request a new one with a new password and deadline. Also works from idle. |

Wait for `state=serving` and `http=listening` before joining. Stay connected
despite the lack of internet, then open `http://192.168.4.1/`. Only one client
can join. The ten minutes include waiting for network ownership. Alarm and OTA
priority still apply; service commands are unavailable while ringing.

Other serial commands (including development builds):

| Command | Action |
| --- | --- |
| `!n` | Next photo |
| `!p` | Previous photo |
| `!r` | Random photo without immediate repeat |
| `!t` | Render ten complete Home screens and print statistics |
| `!x` | Test missing/corrupt JPEG and malformed-manifest recovery |
| `!e` | Show the Slovenian photo-library error screen |
| `!d` | Print photo, heap, SD, time, Wi-Fi, brightness, and alarm diagnostics |
| `!msg` | Print message and ntfy status |
| `!msg list` | List the stored message index |
| `!msg unread` | Print unread/count totals |
| `!msg read INDEX` | Mark a message read and queue its seen-ack |
| `!msg inject <text>` | Ingest a synthetic message through the real pipeline |
| `!msg ack` | Queue the seen-acknowledgement POST |
| `!ntfy` | Print ntfy connection state |
| `!ntfy reconnect` | Force a stream reconnection (replays new messages) |
| `!ota status` | Print version, OTA slots, state, progress, and last error |
| `!ota check` | Fetch and validate only the latest Release manifest |
| `!ota update` | Explicitly install a newer validated Release into the inactive slot |
| `!b 0..255` | Set the current backlight PWM level |
| `!v 0..100` | Set the persisted alarm volume |
| `!alarm` | Print alarm status |
| `!rtc` | Print time source (NTP vs DS1302) and link status |
| `!rtc sync` | Push the current NTP time to the C3 DS1302 coprocessor |
| `!alarm on` / `!alarm off` | Enable/disable the alarm (persisted) |
| `!alarm set HH MM` | Set the alarm time (persisted) |
| `!alarm days LMMJCSN` | Set days, Monday-first 7 digits, at least one on |
| `!alarm test` | Audition the ring immediately |
| `!alarm snooze` | Snooze an active ring |
| `!alarm stop` | Stop an active ring |
| `!alarm reset-day` | Debug: clear the handled occurrence so it can be re-tested |
| `!gift-reset` | Clear all user/test state (messages, handled occurrence, Ringing/Snoozed); preserves all config and assets |
| `!gift-reset-full` | Rebuild non-photo SD state while preserving photos and NVS configuration |
| `!msg processed <id>` | Restore the ntfy stream checkpoint (used by the host to avoid replaying retained messages) |
| `!msg processed clear` | Clear the ntfy stream checkpoint (future messages start from latest) |
| `!ls [dir]` | Read-only SD directory listing |
| `!rmfile <path>` | Remove an obsolete emoji `.png` under `/emoji/` only (`.raw` blocked) |
| `!wavraw BYTES` | Upload a WAV over serial after the `WAVREADY` prompt |
| `!q` / `!Q` / `!s` / `!i` | Audio diagnostics: 6-stage, focused tone, sweep, WAV header scan |

## Gift / user-state reset

Connect the clock over USB and run:

```bash
python3 tools/gift_reset.py
```

Confirm with `y` and wait for `Gift reset: PASS`.

This invokes the firmware's `!gift-reset` command, which clears only user/test
state: all local messages (read + unread), Ringing/Snoozed/test-alarm state, and
the persisted handled occurrence. Wi-Fi, ntfy configuration, alarm settings
(08:00, all days, 10 min snooze), volume, brightness, photos, RAW emoji assets,
and RTC/C3 integration are all preserved. The ntfy stream checkpoint is kept so
old retained messages are not replayed. Use `--yes` to skip the prompt and
`--flash` to also rebuild + reflash the CYD first (requires a clean git tree).

Brightness and physical volume changes settle for three seconds before persistence. Historical hardware measurements are recorded in `docs/PROGRESS.md`.

## Full SD rebuild (destructive)

For a complete SD rebuild that wipes all non-photo content and restores production assets from the repository:

```bash
python3 tools/gift_reset.py --full
```

You must type `FULL RESET` at the prompt to confirm. With `--yes` the prompt is skipped but a prominent warning is printed.

What FULL mode preserves:
- `/clock/photos/` (all Mateja photos, byte-identical set)
- `/clock/manifest.json` (photo render manifest)
- `/clock/config/ntfy.json`, `/clock/config/admin.json`, and
  `/clock/config/ota.json` when present

What FULL mode deletes and then restores:
- All messages and processed-id checkpoint (restored to the exact prior checkpoint after rebuild)
- Alarm runtime history (cleared; alarm settings re-applied from what the clock had before the wipe)
- Non-secret SD config/state files
- Emoji RAW assets (restored from `assets/sd/emoji/`)
- Alarm audio (restored from `assets/sd/audio/alarm.wav`)
- Temporary and recovery files (including `FSCK*.REC` fragments)

What FULL mode never touches:
- Firmware (no erase/reflash)
- C3 coprocessor firmware or state
- DS1302 RTC or display calibration
- OTA slots, selected boot partition, or running firmware version
- `/clock/config/ntfy.json`, `/clock/config/admin.json`, and
  `/clock/config/ota.json`
- Wi-Fi and ntfy credentials in NVS (no serial credential export)

Production assets are restored from `assets/sd/` in the repository (`assets/sd/emoji/32/*.raw`, `assets/sd/emoji/48/*.raw`, `assets/sd/audio/alarm.wav`). The script aborts immediately — without modifying the clock — if any of these assets are missing locally.

Post-rebuild verification includes photo set equality, empty inbox, preserved checkpoint, Wi-Fi connectivity, alarm configuration, emoji, WAV, C3 link and Home.

The firmware targets `partitions/ota_4mb.csv`: two 2,031,616-byte OTA slots,
NVS, OTA metadata, and flash coredumps. See `docs/OTA.md`.

### Samodejne posodobitve (od 1.1.51)

Po prvi **ročni** namestitvi 1.1.51 v spletnem vmesniku ure (Posodobitve · OTA) lastnik lahko izrecno vklopi ali izklopi samodejne posodobitve. Privzeto so izklopljene. Ročna preveritev/namestitev in običajni `manifest.json` ostaneta nespremenjena tudi za stare ure. Sprememba repoja preverljivo izklopi obstoječi opt-in.

Običajna GitHub izdaja ni samodejno odobrena. Za že uspešno objavljeno normalno izdajo skrbnik po ločenem pregledu v Actions izbere **Approve automatic firmware update → Run workflow**, vnese točen obstoječi tag `vX.Y.Z` in vključi `auto_update`. Workflow preveri uspešen normalni CI za točen tag/commit ter preveri obstoječi binarni artefakt in kanonični manifest, nato doda ločeno `auto-manifest.json` brez prepisovanja. Ni potrebe spreminjati ali ponovno zgraditi običajne izdaje. Če approval manjka, je poškodovan ali se ne ujema z običajnim manifestom, ura ne namesti sama. Odobritev za novo izdajo je ločena odločitev; ne aktivira se ob običajnem pushu taga.

Ura preveri najnovejši manifest največ enkrat na 12 ur (trajen zapis, tudi čez ponovni zagon) in le v varnem oknu 10–18, ko je vsaj pet minut nedejavna, ima veljaven RTC in Wi-Fi, svežo veljavno baterijsko meritev vsaj 50 %, več kot 30 minut do naslednje budilke in ni zasedena z drugimi opravili. Uporablja isti OTA zaslon, HTTPS, preverjanje velikosti/hash, particijo in rollback; novo samodejno preverjanje ne odpira dodatnega vzporednega TLS odjemalca. Če varni pogoji odpovejo, prenos prekine ali varno odloži ponovni zagon že preverjene slike. Pred samodejnim prenosom trajno zabeleži ciljno različico: neuspešne ali že preizkušene različice ne ponavlja samodejno; lastnik jih lahko še vedno namesti ročno. Običajna budilka, NTFY in fotografije imajo prioriteto pred začetkom. Samodejni check počaka na prenos potrditev sporočil; pri starejšem NTFY brez veljavnega replay anchorja počaka, dokler je varno začasno ustaviti sprejem. Dejanski porabljeni pomnilnik med OTA je treba dodatno potrditi na napravi.
