# Local settings and time trust (1.1.7 candidate)

- Open Settings > alarm: set exact hour/minute, days and enabled state as before; the additional page also adjusts snooze length (1–60 min). The physical volume dial remains the authoritative source; its current value is shown.
- The anniversary start date can be edited directly on the screen. The editor clamps day values for month/year (including leap years) and rejects future dates; it uses the same storage as the phone portal.
- Firmware update status and explicit check are now visible on the clock. Installation and credential configuration still use the phone portal.
- Melodije budilke lists the default alarm and available downloaded versions. A touch selects an installed immutable verified version. Catalog downloads are explicit and use the existing bounded update worker; they are deferred near scheduled alarms. A release must publish the separate sound manifest and verified WAV assets before downloads can work. No sound is played by merely browsing or selecting it. Preview is deferred until a separate bounded/preemptible preview lifecycle is qualified.
- A valid NTP epoch requires the actual SNTP sync callback. A stale/invalid RTC sample is not presented as current time; RTC resync uses bounded retry and independent readback. `!rtc` reports sync state, result and age. Settings explicitly warns if RTC is unconfirmed or no time is trusted. NTP-only operation remains possible; if neither trusted source is available, time is invalid instead of guessed.

Firmware release is not implied by this candidate. Offline alarm use requires a live valid RTC test; existing unit coverage cannot prove a physical DS1302 is connected and ticking.
