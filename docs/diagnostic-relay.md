# CYD diagnostics through the C3 USB console (1.1.40 candidate)

The CYD's original local USB output remains unchanged. Explicitly audited application diagnostic print sites mirror their **same formatted line**, only while a C3 USB console session is enabled. This covers RTC, battery, alarm/audio (not custom-file paths), storage status, setup lifecycle (not credentials), Immich/local upload, TLS errors/heap, NTFY and OTA status. Not every `Serial.print` is mirrored: arbitrary strings, photo/message/text, paths, IDs, hostnames, tokens, Wi-Fi credentials, SDK/bootloader output and diagnostics before a subscription are deliberately excluded. An initial `[CYD_DIAG]` version/uptime line and a 5-second numeric health snapshot help when the console is opened after boot.

## Console (existing C3 USB, 115200 baud)

- `!cydlog on` — enables for up to 15 minutes; initial status may show `supported=0` until a complete CYD line is received.
- `!cydlog status` — enabled, supported, complete received and dropped lines (no private fields).
- `!cydlog off` — stops locally immediately; if supported, sends stop to CYD. Otherwise the lease expires after 12 seconds.
- Existing `!rtc` and `!rtc set UTC_EPOCH` remain unchanged. No general command forwarding.

`[CYD] ` prefixes complete mirrored lines to distinguish them from `[C3]`. The text after the prefix is the existing CYD log line. The relay is intentionally best effort. Congestion discards entire/incomplete lines, not RTC/physical input events. No boot-history guarantee, no SD/NVS settings or network additions.

## Transport and safety

Protocol version remains 1. Additive framed message 0x1A (subscription, exactly 1 byte 0/1) and 0x1B (line chunks: sequence u32, offset u16, total u16, up to 32 bytes; all little-endian). Existing 40-byte payload maximum and CRC unchanged. Unknown types on old peers are discarded normally. Old C3 never subscribes, new CYD remains silent. New C3 only probes older CYD after opt-in and stops after capped attempts. Diagnostic frames cannot refresh the RTC heartbeat. The C3 lease requires regular USB presence and expires after 12 seconds without renewal; new C3 stops after 15 minutes; unplugging stops forwarding and renewal. No free-text commands or control frames are sent to CYD.

CYD queue = 3 lines × at most 224 bytes, try-lock only, no heap allocations. First writes original USB as before; no wait for queue. One diagnostic chunk at most per 100 ms, only when RTC TX did not send a frame and there is room for two maximum frames. C3 processes normal UART and controls first, then one relay attempt, checks the whole line+reserve fits HWCDC and bounds relay-specific timeout to 1 ms (restores pinned SDK default 100 ms). CRC, sequence, offset, total, printable line and allowlist must all pass; missing chunks cannot produce a partial log. Source call-site approval plus prefix/control/credential-marker defense in depth: no general-purpose redaction claims.

The 1.1.40/C3 pair was installed and the wired diagnostic relay verified on 2026-12-29. Physical USB unplug under real battery power, an actual scheduled alarm occurrence, and low-memory stress on real hardware remain unverified. Do not connect USB alongside an unisolated battery rail or measurement wire. No firmware or service settings are published by this change.


## Physical verification – 2026-12-29

Installed and checked the prior CYD/C3 pair after confirming isolation. Only the application partitions were written, verified against their build digests. The rollback copy was verified independently. No SD, NVS, or stored alarm/melody settings intentionally modified. Device-specific artifact identifiers are excluded from this public document.

- 1032 automated checks: host 101, CYD native 313, C3 native 27, real Chromium 591.
- New C3 booted and maintained ping/pong and valid RTC with previous CYD 1.1.39.
- Both USB consoles open simultaneously with CYD 1.1.40: three byte-equivalent diagnostic lines (RTC_LINK, RTC_SYNC, BATTERY) arrived on both, plus periodic health and NTFY technical logs. Enabled status reported supported=1, received=11 and dropped=0 by shutdown.
- `!cydlog off` stopped forwarding; subsequent direct CYD RTC query continued to work, with zero new relayed lines. C3 RTC remained valid.
- CYD reported compatible connected RTC link, zero rejected/CRC frames, valid NTP time, mounted SD and unchanged armed alarm settings. OTA running slot 0 valid. The battery measurement was intentionally invalid while sense wire isolated.
- No real scheduled alarm occurrence, physical battery runtime, or new GitHub OTA update was tested in this session. The normal CYD USB remains available whenever its port is physically accessible.
