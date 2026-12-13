# CYD playback measurements — 13 December 2026

One original ESP32 CYD, internal DAC2, existing speaker, SD WAV and volume
100 unless noted. Original application `f2a5c38`, 1.1.3, followed by local
instrumented builds with the `177a8f3` overlay. Tests used the test-ring
path and serial STOP/SNOOZE. Temporary tone generation replaced PCM samples
after SD reads, before DAC quantization. No change to the SD file or alarm
configuration. The repository WAV matches the observed loop length (824951
frames at 22050 Hz); its SHA-256 is
`1b521f5f03996d32c6f6c02d813c91fb9b06df72b3ac95683e58032954855596`.

Recordings: laptop analog mic, same placement, 48 kHz mono signed 16-bit,
PipeWire source 17990/65536 (27%). Room, speaker and microphone response
are included. Levels are relative to recording full scale, not calibrated SPL.
The early original recording and the later matched runs differed in room
level; use the interleaved runs for comparisons. No private recordings in Git.

## What changed the sound

The original ESP32 legacy I2S mono FIFO plays the high halfword first.
Sending PCM in chronological memory order created strong images around
half the sample rate. Each test sine had peak PCM 24000 multiplied by
`level² / 441`. Hann-windowed 580 ms analysis started 240 ms into each
one-second segment. Summed energy within ±6 Hz of `11025 ± tone`, relative
to the fundamental:

| Tone, level | Original | Pair swap only | Pair swap + rounding |
|---|---:|---:|---:|
| 997 Hz, 4 | +20.1 dBc | −23.4 dBc | −19.4 dBc |
| 997 Hz, 8 | +17.6 dBc | −28.3 dBc | −26.8 dBc |
| 997 Hz, 12 | +17.3 dBc | −28.1 dBc | −27.9 dBc |
| 1733 Hz, 4 | +13.0 dBc | — | −28.6 dBc |

Excluded higher clipped 1733 Hz baseline windows. At 997 Hz the rounded
signal's recorded third harmonic rose from −14.0 to +11.0 dBc between
levels 4 and 12, while the peak input went from 3 to 31 DAC steps and the
ideal quantized sequence's third harmonic fell from about −28 to −66 dBc.
The recorded fundamental barely increased from levels 8 to 12. This is
consistent with compression/distortion downstream of digital quantization.
It does not identify a faulty DAC, amplifier or speaker. Compare GPIO26
against ground, amplifier input and **differential** speaker output at the
same levels with a scope to localize it. Do not ground a bridged speaker
terminal.

The WAV is only 1.40 DAC codes RMS at maximum, 0.35 at 50%. Nearest
rounding would produce all midpoint codes at level 1, and 92.5% midpoint
at 50%. At 50%, source-weighted coherence over 350–1200 Hz was 0.390
with pair correction, 0.186 with added rounding, 0.250 with first-order
error feedback. Feedback raised 8–13 kHz noise-band energy from −37.1 to
−29.5 dBFS. Triangular dither did not consistently improve the tones:
997 Hz at level 4, first segment, harmonic sum −7.5 dBc rounded vs +3.1
dBc dithered. Retain the capped gain curve and quantization. Raising the
drive to gain resolution would push peaks deeper into compression.

## DMA, clicks and controls

| Matched test | 6 × 256 | 12 × 256 |
|---|---:|---:|
| Nominal capacity | 69.7 ms | 139.3 ms |
| Heap delta at driver install, 40 s WAV | 3924 B | 7224 B |
| Longest SD read | 5.94 ms | 5.81 ms |
| Cumulative SD read time | 2.165 s | 2.156 s |
| Longest interval between accepted writes | 23.14 ms | 22.47 ms |
| Gain edge to recorded half amplitude, median | 91 ms | 152 ms |
| STOP command to recorded half amplitude | 39 ms | 42 ms |
| Instrumented stop routine | 3.15 ms | 3.57 ms |

Heap deltas include allocator variation. Timing used nine 600 ms-spaced
0↔28% steps on a 1733 Hz tone and 10 ms host microphone chunks in one
continuous recording. Includes transport, capture buffering (roughly
±10 ms timing scatter) and acoustic decay. With a 128-frame gain ramp
and six blocks, median was 87 ms; SNOOZE took 46 ms recorded, 3.16 ms
in the stop routine. The peak 350–1450 Hz transient in ±35 ms windows
around gain edges fell from −22.5 to −26.4 dBFS. Ramp only live gain;
STOP and SNOOZE bypass it. Keep six blocks.

The strongest short HF bursts repeat at 6.404, 17.786 and 31.232 seconds
in both buffer configurations and coincide with large transients in the
source (31–33 DAC codes peak). No gain changes or long refills there.
The loop seam is in silence: no comparable burst around 37.41 s. No
evidence of starvation in these runs; accepted writes are not a hardware
underrun counter and cannot exclude rare stalls.

## Same-session WAV comparison

First eight aligned seconds of the same volume-100 playback, old packing,
corrected packing, and corrected packing with a five-tap binomial low-pass.
After resampling the reference to 48 kHz, align by 400–3200 Hz cross-correlation.
Band levels are fourth-order Butterworth RMS dBFS; peak is the highest
2 ms RMS in the last band. Coherence is Welch magnitude-squared coherence
(6144 samples), weighted by source power in the indicated band.

| Metric | Old | Pair correction | Pair + filter |
|---|---:|---:|---:|
| 350–1200 Hz | −35.7 | −35.5 | −35.2 |
| 1200–4000 Hz | −34.8 | −32.8 | −34.5 |
| 8–13 kHz | −27.0 | −30.6 | −34.9 |
| 8–13 kHz peak | −10.5 | −11.7 | −20.8 |
| 1200–4000 Hz coherence | 0.439 | 0.474 | 0.533 |

Use `[1,4,6,4,1]/16` on alarm PCM before gain and quantization. It trades
treble for smaller spikes while retaining the main melody. Its group delay
is two frames (91 µs). At 50%, the HF peak also fell (−22.6 to −30.0 dBFS
versus pair correction alone), though midband coherence was slightly worse.
These are relative acoustic measurements, not a listening score.
