# Mateja Clock audio hardware measurement log

Date: 2026-12-15. Owner-reported measurements and visual identification; no firmware changes made by this documentation task.

## Hardware identification

| Item | Value | Evidence |
| --- | --- | --- |
| CYD PCB | ESP32-2432S028, dual USB | Owner photographs |
| ESP module | ESP-WROOM-32 | Owner photographs |
| Audio amplifier U5 | TC8002D, SOP-8 | Marking in owner photographs; datasheet pinout to be cross-checked against physical board |
| Speaker | 24 x 15 x 6 mm cavity speaker, nominal 8 ohm, advertised 1 W | Owner supplied listing matching appearance; exact purchase/specification not independently confirmed |
| Speaker DC resistance | 6.0 ohm settled, initially about 6.4 ohm | Owner reported; lead resistance and measurement isolation not yet confirmed |
| Meter | EEVblog Brymen BM235 True RMS | Owner reported |
| Supply | Not yet measured | Pending |
| Installed firmware | 1.1.3, 764ba54 | Previous OpenCode report, not rechecked during these measurements |
| Candidate firmware | 1.1.4, db68ad7 | Previous OpenCode report; not installed during this task |

## References

- TC8002D datasheet mirror: https://pdf.elecfans.com/p/5156563.html
- BM235 manual, 18 August 2017: https://storage.eleshop.eu/files/BM235-Manual-EEVblog_update_Aug_2017.pdf
- Normal AC voltage ranges specified 45–440 Hz (2% + 3 digits; tighter at 50–60 Hz). Do not use DMM to qualify broadband music, startup transient peaks, or RF noise. AC mV range has separate input peak/DC-bias and frequency limits.

## Measurements and remaining checks

Unfinished checks and corresponding observed values are distinguished below. Record polarity, meter mode/range, supply source, firmware, display state and volume where applicable. Use only voltage/resistance sockets COM and V/ohm; never current range across an output.

| ID | Conditions / points | Result |
| --- | --- | --- |
| R01 | Power disconnected; short probe tips, ohms | 0 Ω displayed; continuity beep with tips shorted |
| R02 | Speaker unplugged from PCB; measure directly across leads; subtract R01 | 6.0 Ω settled, about 6.4 Ω initially (owner-reported direct measurement); did not subtract a separate lead reading because the short displayed 0 Ω |
| C01 | Power disconnected; verify accessible board GND to U5 pin 7 | U5 pin 7 identified on ground plane; SD shell used as the ground reference |
| C02 | Power disconnected; verify speaker connector terminals map to U5 pins 5 and 8 | Continuity: U5 pin 5 to left terminal (nearest SPEAKER label); pin 8 to right terminal |
| V01 | Power on; board 5 V rail to confirmed GND, display on, idle | pending |
| V02 | 3.3 V rail to GND, display on, idle | 3.3 V DC; second power bank |
| V03 | U5 pin 6 VDD to GND, via the S5 pad verified by continuity | About 3.3 V DC initially; 3.289 V DC after stopping playback |
| V04 | U5 pin 1 shutdown to GND, idle | pending |
| V05 | U5 pin 2 bypass to GND, idle | pending |
| V06 | U5 pin 5 / mapped speaker terminal to GND, idle | 1.56 V DC; idle, speaker disconnected, USB power bank |
| V07 | U5 pin 8 / mapped speaker terminal to GND, idle | Approximately 1.56 V DC; idle, speaker disconnected, USB power bank |
| V08a | DC differential at connector, speaker disconnected, pin 5 minus pin 8, idle | About 7 mV indicated; USB power bank |
| V08 | DC differential across connected speaker, idle | pending |
| V09 | Repeat V01,V02,V03,V08 with display blanked | pending |
| N01 | Differential AC voltage across connected speaker, idle display on, normal high impedance AC V | Approximately 9–23 mV AC; repeated variation, not steady; speaker connected, USB power bank |
| N02 | Same as N01, display blanked | Approximately 6–30 mV AC in heart/night display; near 6–7 mV at times, 17 mV also observed, brief indicated 30 mV; speaker connected |
| A01 | Later: attended, bounded low-level 100/200/400 Hz sine, differential AC RMS and DC offset across connected speaker | pending |
| A02 | Supply during scheduled melody on second power bank; compare to idle | U5 VDD: 3.289 V DC indicated during playback and after stopping; USB 5 V not measured |

## Additional owner observations

- R1 and R2 each read approximately 10 kΩ in circuit with power disconnected. R1 initially showed OL in continuity mode; the 10 kΩ reading is from resistance mode.
- R7 and R8 each settled near 0 Ω in circuit and both are marked `000`. This does not establish a cause for the pop.
- C5 appeared undamaged on visual inspection; capacitance was not measured.
- With all power and the speaker disconnected, each speaker connector terminal read approximately 10 kΩ to the SD shell used as GND. Resistance directly between the terminals was not measured.
- For N01 and N02 the BM235 was in ordinary AC voltage mode, not VFD. These are displayed readings, not captured peak values or a measurement of audible level. The ranges overlap and the observations do not establish that either display state is quieter or identify the cause of the noise.

## Repeat after changing USB power source

The owner noticed display flicker with the first power bank and reported steadier display operation after switching to a second one. No supply rail or ripple was measured, and the USB cable was not independently confirmed unchanged. With the speaker connected, no playback, and the BM235 across the speaker terminals in normal AC voltage mode, the second power bank gave a steady indicated value near 0 V AC in both the normal display and heart/night display states. The first power bank readings are retained in N01/N02. The result supports a power-source-dependent difference in this setup; a zero display is not proof of no ripple, noise, or startup transients.

## Attended listening observations

With the second USB power bank, the owner still heard a brief buzz at a photo transition. A real scheduled alarm started and the owner heard a slight transient at the start; it was not bothersome to him. These are separate observations, not proof of separate root causes. Volume setting and final C3 accessory reconnection were not confirmed in this test. This is not a pass for the complete production-alarm checklist.

The physical SNOOZE button immediately silenced the alarm, and the same alarm later rang again after the snooze interval. Luka reported stopping the melody afterward; a separate repeatability or STOP test was not performed. During the re-ring, the DMM indicated 3.289 V DC at the verified S5/U5 VDD point, unchanged after stopping. This rules out a sustained drop large enough to show on that meter in this test, not a short transient.

## Safety and interpretation

BTL speaker outputs are not ground. Do not ground either output, connect an earth-referenced scope clip to a speaker terminal, or bridge IC pins. Use insulated probes on accessible verified points; power off before moving clips. Disconnect all power before resistance or continuity checks. No need to desolder anything. Stop if unexpected DC differential, supply sag, heating, distortion, or loss of control.

The advertised 1 W at nominal 8 ohm corresponds to 2.83 Vrms for an ideal resistive load; this is not a safe operating target or verified continuous rating. Real speaker impedance varies with frequency. Initial attended sine tests only after idle checks and independent physical power cutoff, starting very low and conservatively staying below 0.5 Vrms indicated (31 mW nominal resistive estimate), short duration, no max volume and no unattended playback. DMM bandwidth cannot exclude higher-frequency energy or brief peaks. For actual power, clipping and startup transient qualification use a suitable differential oscilloscope setup and, where needed, a rated dummy load. Do not infer firmware volume-to-power mapping from percentage alone.

No raw photos or personal data uploaded. This is a separate documentation branch so it does not change the qualified candidate source hash.
