# Optional alarm sound synchronization

The normal alarm remains `/clock/audio/alarm.wav`. These five existing local project recordings are packaged byte-for-byte as GitHub release assets along with a small SHA-256 manifest per sound. No external sound fetching/generation is performed by the release script.

An explicit maintenance command `!sound sync morning_dew` requests the latest release manifest and matching asset via the existing verified OTA HTTP client, including its network owner, alarm cancellation and safe-window policy. This also applies to `forest_dawn`, `sunrise_bells`, `quiet_meadow`, and `gentle_stream`. The requested ID, product, manifest version, exact asset filename, length, SHA-256, canonical 22.05 kHz mono PCM WAV header and complete byte count are checked. The staging file is not selectable; publication is a single SD rename to an immutable versioned filename. A repeated same-version request refuses to replace the existing file; older versions and the default alarm are never removed. On interrupted downloads the staging file is ignored and removed on the next transfer.

`!sound select morning_dew 1.1.6` selects an already installed valid sound for this session; `!sound select default` restores the default. The selection API is intentionally volatile until explicitly integrated into Settings persistence. `!sound status` shows the selected filename and transfer state. To preview, use the existing explicit alarm test and stop controls after selection. No sound is played merely because it was installed or selected, no SD is rewritten at boot, and no new service credentials are required.

Physical SD/TLS/alarm coexistence and the Settings GUI must be qualified on-device before release. This branch is not a flash authorization.
