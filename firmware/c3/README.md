# ESP32-C3 DS1302 RTC Coprocessor

Hardware coprocessor for the Mateja Clock CYD. The C3 SuperMini owns the DS1302
real-time clock, the physical snooze button, battery voltage and the
rear volume potentiometer, and talks to the CYD over a framed binary UART link
using the shared `rtclink-common` protocol. Common ground is mandatory.

The firmware is deliberately boring: **no Wi-Fi, no Bluetooth, no internet, no
audio, no UI, no timezone**. Every product decision lives on the CYD. This side
is an always-on poll loop (no light sleep) that is simple, deterministic, and
independently resettable.

## Wiring

### GPIO0 battery measurement (hardware revision, 2026-12-22)

Original 10 kΩ pull-up to 3.3 V removed; measured R1 21.75 kΩ from B+ sense wire to GPIO0, R2 9.96 kΩ from GPIO0 to board GND. Conversion = ADC mV × 31.71/9.96 ≈ 3.183735. At 4.20 V expect 1.319 V at GPIO0. ADC1 reads calibrated millivolts at 11 dB; median five, report every second on USB CDC. The measurement is not a state-of-charge estimate. A disconnected/invalid input does not affect the alarm, RTC, button or volume.

The B+ end must remain isolated until the power-off backfeed path and common reference are verified. Do not combine battery 5 V and USB VBUS. Disconnect the sense wire before depowering or flashing C3. Do not bridge B− and VO− unless module documentation/measurements verify the same reference. A switch on VO− can be bypassed through common grounds and USB; use appropriately rated high-side isolation and verify the measurement path separately.

GPIO0 is no longer a digital switch. Legacy UART status reports the hardware alarm gate allowed; CYD software alarm settings determine whether an alarm is enabled. CYD firmware remains unchanged. Battery telemetry is available on USB CDC and as an opt-in UART response: request type 0x04 (empty payload); response 0x19 (valid flag u8, cell mV u16 little endian; invalid reports zero). The existing status frame and protocol version remain byte-identical. No unsolicited battery messages are sent to legacy CYD firmware. The first request before a reading returns invalid.

Bench result, 2026-12-22: prior C3 ADC build, power from USB only, battery voltage on measurement input with meter reference 4.130 V. Five C3 readings 4.139, 4.161, 4.168, 4.132, 4.158 V; mean 4.152 V. Open input 0–14 mV ADC and valid=0. Temporary test only, not a power-off/backfeed qualification. RTC was invalid in standalone USB test; CYD and RTC behavior require integration testing.

### C3 SuperMini <=> DS1302 module (3-wire)

| DS1302 module | C3 SuperMini |
| --- | --- |
| VCC | 3V3 (never 5V — keep the data line at ESP32 logic levels) |
| GND | GND |
| CLK / SCLK | GPIO4 |
| DAT / I/O | GPIO5 |
| RST / CE | GPIO6 |

Insert a CR2032 battery so the clock keeps running while power is off.

### C3 SuperMini <=> CYD (UART link, production route)

| C3 SuperMini | CYD (ESP32-2432S028) | P3 header |
| --- | --- | --- |
| GPIO21 (U0TXD) | GPIO35 (UART RX, input-only) | P3 |
| GPIO20 (U0RXD) | GPIO22 (UART TX) | P3 |
| GND | GND | |

**Do not wire CYD P3 GPIO21** — it is the backlight PWM, already in use.

The CYD GPIO35 is **input-only** (no internal pull). The UART idle-high from the
C3 TX line provides the resting level; never configure GPIO35 as OUTPUT or with
a pull in CYD firmware.

### Rejected route: CYD P1 / UART0 / GPIO3 (do not use)

The earlier prototype drove the link over the CYD P1 header (UART0:
RX=GPIO3 / TX=GPIO1). Bench diagnosis proved it unusable: the onboard CH340
USB bridge shares those nets, so whenever the CYD 5 V rail is powered the CH340
TX holds GPIO3 HIGH regardless of what the C3 drives — even with the CYD's USB
cable unplugged (P1 powered by VIN). No pull-up/pull-down, no software change,
and no trace/CH340 modification fixes it. Evidence: `docs/test1.log`,
`docs/test2_full.log`, `docs/forward*.log`, `docs/passive.log`,
`docs/probe2.log`, `docs/wireprobe.log`.

## Development power

Each board is powered from its **own USB cable** during development. The inter
-board 5 V jumper is **disconnected**; do not connect inter-board 5 V while both
boards are USB-powered (voltage/ground mismatch and CH340 contention). When the
clock goes into its enclosure later, a single 5 V supply may power both, but
that change is made deliberately and re-tested.

## Protocol (framed binary, 115200 8N1)

Uses `rtclink-common` verbatim (see `RtclinkProtocol.h`). Frame:

```
SOF 0xAA | VERSION(1) | TYPE(1) | LENGTH(1) | PAYLOAD(L) | CRC16-CCITT/FALSE(2)
```

Unsolicited C3 -> CYD on boot: `RTC_TIME` (or `RTC_INVALID`), `ALARM_SWITCH_*`,
`VOLUME_CHANGED`. C3 -> CYD on change: `SNOOZE_PRESSED`,
`VOLUME_CHANGED`. CYD -> C3 commands: `SET_RTC_TIME` (u32 UTC epoch, verified by
read-back), `REQUEST_STATUS`, `PING` (answered `PONG`, `STATUS`,
`SET_RTC_RESULT`). `TIME` is always UTC on the wire; the CYD owns
`Europe/Ljubljana`, DST and display.

Resynchronizing `FrameParser` recovers from partial frames, boot garbage,
duplicate bytes, bad CRC, unknown types, and version mismatches. The C3 accepts
no other commands. Protocol diagnostics go to the **USB CDC console** (`[C3]`
lines); they never share the protocol UART.

## Physical inputs -> clock behaviour

| Input | C3 action | CYD behaviour |
| --- | --- | --- |
| DS1302 | Owns UTC, streams RTC_TIME on boot/poll | Keeps clock correct offline; never `--:--` |
| Snooze button | SNOOZE_PRESSED (debounced) | Dismiss a ringing alarm (or snooze per CYD policy) |
| Battery ADC (GPIO0) | USB CDC battery mV log | Does not affect alarm state |
| Volume pot (GPIO1 ADC) | VOLUME_CHANGED 0..100 (sent at boot and on change) | Master alarm volume |

### Potentiometer

Sample GPIO1 every 5 ms, median-filter three readings, then smooth with
an EMA of 1/2. Keep the 12-bit mapping. Wake at 26 counts from rest,
track at 32 counts from the target's center and round the final average
once ten filtered readings fit within 20 counts. STATUS and change events
share one published value; coalesce changes within 20 ms, never queue them.

On the measured unit, a stationary mid-position sometimes returned 4095
for seconds. Ignore an abrupt jump to exactly 4095 unless the preceding
input reached 3890 (95%). This can miss a very fast turn skipping that
range. A saturated boot reading is indistinguishable from true maximum.
Check the potentiometer connections if this persists; calibration cannot
recover position from a saturated input.

## Verification (all hardware, 2026-09-16)

The P3 link was vetted before any production CYD code was changed, using the
temporary `CYDTest` project on the CYD (its USB UART0 stays the diagnostic
console):

1. **Step 1 — electrical GPIO.** Both directions, asynchronous, 250/500 ms
   drivers with 5 ms samplers, 46 s capture: every CYD GPIO35 and C3 GPIO20
   transition tracked its opposite number 1:1. No flapping.
2. **Step 2 — raw UART.** Different byte rings per direction
   (`0x55 AA 00 FF` vs `0x0F F0 3C C3`) at full line rate: 0 bad bytes on the
   CYD (~298 k received), 1 initial phase-lock byte on the C3 then 0 bad over
   ~1.1 M received.
3. **Step 3 — framed protocol.** ~245 s loop of PING/PONG, REQUEST_STATUS,
   SET_RTC_TIME: 0 CRC errors, 0 unknown types, 0 version mismatches, 0 frame
   too-long, 0 timeouts, 0 unexpected/unmatched frames. DS1302 accept + read-back
   verified (`[C3] rtc updated`); out-of-range epochs were correctly rejected.
4. **Reset recovery.** C3 reset mid-run: C3 rebooted, resent RTC_TIME,
   ALARM_SWITCH and VOLUME_CHANGED, CYD resumed with 0 errors. CYD reset
   mid-run: fresh boot re-initialised the handshake, C3 kept serving, 0 errors.

## USB console

Download `pio run -t upload --upload-port /dev/ttyACM0`; console on USB CDC
`[C3]` lines. Boot prints protocol version, link pins, RTC validity, battery ADC mode,
volume, then `ready`.

### RTC debug commands (USB CDC only)

- `!rtc` reads the hardware RTC afresh and prints `[C3_RTC] valid=... epoch=...`; `[C3_RTC_RAW]` includes raw eight clock registers, CH, WP, a separate seconds register read and the library running flag. This diagnostic is read-only.
- `!rtc set <UTC_EPOCH>` uses the identical validated RTC write/read-back function as the CYD `SET_RTC_TIME` request; prints `[C3_RTC_SET] result=... target=...` plus a fresh read. `0` is success; nonzero is not a verified write.
- Commands require CR or LF. Keep the CYD disconnected from the RTC UART for isolated tests; use actual current UTC epoch, not local wall-clock seconds. No debug reply is emitted over the binary CYD UART. Existing alarm, battery, volume and snooze behavior is unchanged.

## Build / test

```bash
cd firmware/c3
pio run            # build
pio run -t upload --upload-port /dev/ttyACM0
pio test -e native # host tests
```

Flashing the C3 without a bootloader clobber needs the full image layout:

```bash
python -m esptool \
  --chip esp32c3 --port /dev/ttyACM0 --baud 460800 \
  --before default_reset --after hard_reset write_flash \
  0x0 .pio/build/c3_rtc/bootloader.bin \
  0x8000 .pio/build/c3_rtc/partitions.bin \
  0x10000 .pio/build/c3_rtc/firmware.bin
```

### CYD log relay (candidate)

At the usual USB serial monitor, `!cydlog on`, `!cydlog status`, `!cydlog off` opt into read-only diagnostic mirroring for up to 15 minutes. Existing RTC commands are unchanged. Only complete audited technical CYD application lines are forwarded; no credentials, arbitrary commands or bootloader history. See `../../docs/diagnostic-relay.md` for limits and compatibility.
