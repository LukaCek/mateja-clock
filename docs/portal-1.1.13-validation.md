# Mateja Clock 1.1.13 — phone portal repair and physical acceptance

## What the real 1.1.12 test established

The Android captive Wi-Fi mini-browser did not open the file picker; ordinary Brave did. Photo upload was blocked within 15 minutes of the alarm without an explanation. After postponing the alarm and selecting a screenshot, the portal showed "Nalagam spomin" and lost confirmation; a status refresh did not resolve it, and the photo was not visible in the configured album. The exact physical failure point is unproven.

The firmware started a fixed channel-6 AP, then switched to AP+STA after staging the file, allowing a single-radio channel move. The browser reused general settings state and abandoned transfer tracking on a dropped response. The full settings poll allocated a 4 KiB JSON document during the concurrent TLS worker. These are concrete fragilities, not proof that one caused the user's failure.

## Fix and bounds

- The Wi-Fi QR remains a connection QR. The clock prints the ordinary browser URL; the portal offers a copy action. Android's captive browser cannot be forced to launch another browser.
- If the clock had an active STA, AP begins on its channel and saved network reconnection tries the previous profile first. A completed SD transfer is acknowledged for approximately one second before initiating STA. Channel changes may still occur; the status is reconciled with read-only requests, never automatically resending bytes or an Immich POST.
- One session lasts 10 minutes, extend once by 10 minutes with an authenticated, same-origin POST. The warning appears in the foreground webpage at 60 seconds. If an admitted media transfer is still active at the deadline, allow bounded completion, at most 5 further minutes and no more than 25 total; leave a short (20 seconds, within the cap) result window. No new mutation is allowed after expiration; physical cancel and alarm preemption always win.
- Photo/WAV upload reasons distinguish alarm guard, SD availability/free space, pending OTA, and photo configuration/time. WAV and photo validation remain bounded. Browser file stream progress, SD completion, Wi-Fi, album access, HTTPS upload, and album association use an independent progress endpoint. Lost confirmation is marked uncertain and reconciled, not replayed.
- The everyday clock settings are icon-led and omit RTC status. Advanced webpage retains technical status; remove editable anniversary date from the webpage and reject its old write operation. The stored date and anniversary behavior are unchanged. Existing home screen is untouched.

## Memory and privacy

No 12 MiB image is allocated in ESP RAM: the inbound HTTP pump reuses the 6,145-byte request buffer, writes the original to SD in chunks and hashes as it goes. The uploader uses a fixed 2,048-byte SD/TLS buffer and sequential HTTPS connections (no overlapping TLS clients). The existing 10,240-byte worker stack is unchanged. During photo transfer the phone polls a small 640-byte progress buffer with a 512-byte static JSON document instead of the full 4 KiB settings document; release previous handshake response and album-page allocation after the raw request starts. The phone sends its File directly via XHR rather than expanding into JS/base64. The host mock tests a full synthetic 12 MiB file and verifies <=2,048-byte outbound writes.

Physical heap must still be measured. Non-sensitive serial diagnostics:
- `[SETUP] AP channel=...`
- `[SETUP] STA associated channel=... heap=... largest=...`
- `[PORTAL_MEDIA] TLS before heap=... largest=...`
- `[PORTAL_MEDIA] TLS ok=... heap=... largest=...`
- `[PORTAL_MEDIA] album HTTP=...`, `asset HTTP=...`, `association HTTP=...`
- `[PORTAL_MEDIA] finished ok=... cancelled=... uploaded=... bytes=... heap=... largest=...`

No screenshots, personal photos, network passwords, API keys, album contents or private server data are required for host tests. Synthetic HTTP/TLS and browser fixtures are isolated and do not contact Immich.

## Physical order, with rollback available

1. Confirm battery output and measurement wire isolated, USB devices correct, back up and verify the exact current 1.1.12 CYD application; only CYD app partition may be written. Keep the C3 and SD contents intact. Check version, RTC before Wi-Fi, alarm configuration, installed sounds, anniversary, gallery count and idle heap before/after ordinary boot.
2. On the clock open Settings, inspect the 320×240 menu and scan the Wi-Fi QR. Open ordinary phone browser at the printed URL, never capture/share a QR password. Compare AP channel with previous connected Wi-Fi. Test session warning + one extension, countdown, and normal close. Check alarm safety (disable upload <15 min, reason displayed; restore previous alarm afterward) and closure after inactivity. No automatic OTA/install.
3. With the phone in the portal, read-only test existing Immich connectivity using advanced "Preizkusi dostop" if a configured UUID is present, otherwise "Pridobi albume" without saving changes. Confirm AP+STA reconnect and heap. Do not export the key. If WLAN changes channel, reconnect phone to the same setup Wi-Fi and reopen ordinary browser: this must not resend a mutation.
4. Only with explicit authorization for writing a test photograph to the selected album: choose a small valid synthetic JPEG/PNG (not personal image), check SD upload confirmation, Wi-Fi stage, album stage, actual asset upload/association and terminal result. Verify the one intended asset in Immich and the selected album; do not remove or alter user content. Test controlled loss of the phone connection and reconcile status without reupload. If actual upload fails, retain sanitized phase/HTTP/heap logs, stop and revert if reliability requires it. Do not assert real upload success from fixture tests.
5. Check browser settings (alarm/brightness/sound selection) and original home/RTC/alarm after closure. The selected alarm sound and real anniversary date remain unchanged. Actual phone file picker, actual Immich write, and hardware audio quality require physical acceptance. Never leave a failed candidate installed.

The existing custom-WAV upload preview remains local to the phone. Preview of the clock's already-installed built-in files is not added here; it requires a separate bounded SD-to-phone audio stream and regression against alarm/audio resource priority.
