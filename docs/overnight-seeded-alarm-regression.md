# Overnight seeded alarm, RTC and switch regression (1.1.9 base b26f69f)

Host-only tests. No clock firmware, real alarm, serial, microphone, SD card or NVS was accessed. Production AlarmService, AlarmEngine, DeviceStore, RtcLinkCore, UART encoder/parser and AlarmSwitchGuard are linked directly. TimeService's production update and source-selection code and the real serial Test case are compiled against deterministic fake clock/radio/UI. Storage is the production implementation over in-memory NVS/SD adapters; injected commit failures model the existing host adapter, not all ESP32 power-cut behavior.

## Reproduce

```sh
python -m pytest -q -s tests/test_seeded_alarm_sequences.py
ALARM_SEED_START=0 ALARM_SEED_COUNT=3000 ALARM_SEED_STEPS=1500 \
  python -m pytest -q -s tests/test_seeded_alarm_sequences.py
# replay one individual failure
ALARM_SEED_START=42 ALARM_SEED_COUNT=1 ALARM_SEED_STEPS=1500 \
  python -m pytest -q -s tests/test_seeded_alarm_sequences.py
```

The runner reports seed, action number, step, source line and failed invariant. Assertions run with UBSan, warnings-as-errors and no recovery on sanitizer errors.

## Observed results

Seeds 0–2999, 1,500 actions per alarm sequence. All tests passed, 51.47 s.

| Observed operation | Count |
|---|---:|
| Alarm/time/storage actions | 4,500,000 |
| RTC link actions | 2,250,000 |
| Switch protocol episodes (multiple observations each) | 450,000 |
| Scheduled starts | 17,056 |
| Snooze re-rings | 414 |
| Hardware-off occurrence consumptions | 21,416 |
| Successful settings writes | 701,605 |
| Rejected settings writes | 422,298 |
| Healthy simulated reboots | 235,724 |
| Fail-closed simulated reboots | 44,864 |
| Injected acknowledgement write errors | 2,001 |

The UTC-minute reference enumeration tests the 600-second grace boundary, valid local weekday, local occurrence identity, midnight/year rollover, DST spring missing minute and fall duplicate minute, rolling wall clocks, RTC/NTP invalidity, monotonic snooze and the durable high-water mark. Successful writes are checked after simulated reboot. A failed write is not assumed durable: the storage driver can report failure before/after a commit; if durable acknowledgement was never saved, an actual abrupt reboot may replay it. No promise of power-cut-proof STOP is made for unsaved acknowledgement.

RTC actions include actual encoded packets, corrupt CRC, explicit invalidation, PONG-only connection, 90-second sample freshness expiry, 12-second link timeout, 15-second battery expiry and invalid battery. The clock uses actual RTC estimate as fallback and the scheduler does not start on invalid time. These scenarios do not emulate analog RTC drift/electrical errors or network handshake latency.

## Two independently reproduced defects

1. **Manual audition steals the occurrence.** Before fix, scheduled alarm -> Test changes its origin to Test and active key to zero. A subsequent STOP can fail to acknowledge it. The top-level serial dispatcher already blocks commands while Ringing; the real reachable case is *Snoozed*, which wasn't blocked. Also the previous Test branch called showRinging() unconditionally when the hardware gate had blocked the engine. Fix: only allow Test from Armed and hardware-allowed at both engine and serial case. Regression compiles the actual serial case and verifies no false UI opening, snooze deadline/identity retained, subsequent STOP persists, same grace does not ring again, and a normal Armed Test still works. On-device preview is a separate guarded action, not routed through this command; web setup has no Test route.

2. **Physical switch cannot dismiss after a rejected glitch.** Before fix, during the initial two-second protection window, OFF -> ON (bounce rejected) -> distinct stable OFF permanently ignored, because Guard was in a terminal state while main kept routing observations to it. Timeout behaved similarly even after a genuine fresh ON→OFF. Fix: rejected edge can start a fresh confirmation after the observed ON; timed-out edge requires fresh distinct ON before further OFF. Preserve initial 350ms / 3 distinct observations and the original two-second window; long-ring fresh OFF is immediate. The observation path now enforces the same hard one-second deadline as poll so late frames cannot confirm after timeout. Tests preserve stale sequence rejection, check counts, monotonic and sequence wrap, CRC failure, and both STATUS and switch-event packets. Fresh protocol sequence means a newly accepted frame at CYD; this protocol does not carry an independent C3 event ID, so a replayed identical on-wire packet cannot be distinguished from a separately emitted observation. No hardware testing performed.

Both fixes are isolated candidates. No flash, merge, or release was performed.
