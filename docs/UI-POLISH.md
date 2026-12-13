# CYD UI polish

Branch based on d06f9af (Phase 2.3). No network, storage schema, alarm
scheduling, credentials, or OTA policy changes. Immich portal validation,
unlimited gallery and the optional Wi-Fi warning setting are deferred.

- Home layout and sleep heart unchanged. Offline-only Wi-Fi symbol under
  the heart; re-render current photo on Wi-Fi state transition to clear it.
- Message notification, list and detail share a warm graphite/rose palette.
  UTF-8-safe width clipping, inline vector hearts, page-aligned list navigation
  and paginated long message bodies. Popup tracks message channel/ID rather
  than mutable list index. Repaint on background render and erase on timeout.
- Anniversary invitation, sync and gallery controls use the same palette.
  Gallery tap regions and completion semantics remain unchanged.
- Setup's two critical buttons use the same bold, centered type as the
  invitation, with explicit dark ink on rose. QR, network and session
  behavior remain unchanged.

## Hardware acceptance checklist

Check all screens on the real 320x240 display, with emphasis on:
1. Setup menu and QR close button; confirm letters readable and QR scans.
2. Home disconnect/reconnect, photo refresh and heart sleep/wake; offline icon
   vanishes when connected. No full photo rendering every loop.
3. Incoming message popup, tap inside vs outside, expiry restores the photo,
   alarm access while popup is visible, Slovenian text, vector heart,
   long text/URL, list last partial page and detail paging.
4. Anniversary invitation, progress and gallery previous/next/back/finish
   with isolated fixtures; don't consume the real invitation for a test.
5. Existing alarm controls, scheduled WAV, STOP/SNOOZE and normal operation.
Use isolated messages, preserve all production data, no flash erase or C3
changes. No merge to main or stable release without separate acceptance.

## CYD camera pass

The external Etron camera captured the display with RAM-only sample
messages, including Slovenian characters, inline hearts and a long URL.
The popup timed out cleanly. Touch-queue taps opened detail, paged the
list and detail, reached the alarm controls and blanked/woke Home.
The invitation preview used the existing gallery with in-memory viewed
state only. Previous, next, back and finish worked. The camera decoded
the setup QR; the saved review images mask both QR and password.
Muted test alarms proved WAV progress and exercised snooze and stop.
These checks do not measure acoustic output or physical finger accuracy.
