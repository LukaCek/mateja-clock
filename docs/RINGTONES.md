# Alarm ringtone catalog (phase 5.4)
The public GitHub branch **ringtones** contains ringtones/manifest.json and
immutable SHA-256-named WAVs. The initial catalog has three original
synthesized four-second melodies. No firmware release is required to add or
replace catalog entries. Keep old assets available for in-flight requests.
The catalog has version 1 and at most six entries, each with name (1–40 bytes),
sha256 (64 lowercase hex characters) and size (44,144–2,097,152 bytes).
Use canonical 44-byte WAV headers: PCM16 mono, 22050 Hz, little endian.
An asset is downloaded only on explicit request from the local setup portal.
The fixed GitHub HTTPS origin is authenticated using the existing CA bundle;
no external requests originate from the phone and no credential is forwarded.

The temporary existing portal worker performs the network operation with
bounded time and size. An unused SD slot is streamed in chunks, read back and
SHA-256 verified before rename and main-loop metadata publication. Each SD
operation has its own guard and no network operation holds the SD lock. The
six cached additional tones are not overwritten. A failed transfer leaves
the original alarm.wav and every published tone unchanged. Incomplete files
in unused slots are reclaimed on retry. No automatic eviction is implemented.
A successful download selects the tone through a small NVS key. Selection
is also available offline, on the clock (Alarm > settings gear > Zvok budilke)
or in the phone portal. The default original alarm.wav is never replaced.
If a selected WAV cannot start, try the original before the existing delayed
built-in fallback. The selection key is cleared by factory reset; cached SD
assets are retained, consistent with the separate SD media lifecycle.

The original and all existing alarm scheduling/volume/audio logic remain
unchanged other than path choice and fallback. No new permanent worker.
No ringtone preview yet; acoustic and physical integration tests are pending.
The selected WAV is hash-verified on download, not on every alarm startup.

Physical acceptance: fetch catalog via real AP+STA setup, download a tone,
verify selected hash and cached file, cancel another transfer, return to Home,
change offline selection on clock, reboot and test chosen WAV/STOP/SNOOZE.
Test corrupt/missing selected file, SD absence, alarm preemption and memory.
Do not install this branch on top of unmerged local audio refinements; merge
or cherry-pick those independently first and rerun combined CI.
