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

## Pending measurements

All entries below are **NOT MEASURED**. Record polarity, meter mode/range, supply source, firmware, display state and volume where applicable. Use only voltage/resistance sockets COM and V/ohm; never current range across an output.

| ID | Conditions / points | Result |
| --- | --- | --- |
| R01 | Power disconnected; short probe tips, ohms | pending |
| R02 | Speaker unplugged from PCB; measure directly across leads; subtract R01 | pending |
| C01 | Power disconnected; verify accessible board GND to U5 pin 7 | pending |
| C02 | Power disconnected; verify speaker connector terminals map to U5 pins 5 and 8 | pending |
| V01 | Power on; board 5 V rail to confirmed GND, display on, idle | pending |
| V02 | 3.3 V rail to GND, display on, idle | pending |
| V03 | U5 pin 6 VDD to GND, display on, idle | pending |
| V04 | U5 pin 1 shutdown to GND, idle | pending |
| V05 | U5 pin 2 bypass to GND, idle | pending |
| V06 | U5 pin 5 / mapped speaker terminal to GND, idle | pending |
| V07 | U5 pin 8 / mapped speaker terminal to GND, idle | pending |
| V08 | DC differential across connected speaker, pin 5 minus pin 8, idle | pending |
| V09 | Repeat V01,V02,V03,V08 with display blanked | pending |
| N01 | Differential AC voltage across connected speaker, idle display on, normal high impedance AC V | pending |
| N02 | Same as N01, display blanked | pending |
| A01 | Later: attended, bounded low-level 100/200/400 Hz sine, differential AC RMS and DC offset across connected speaker | pending |
| A02 | Later: repeat V01 and V03 during bounded playback | pending |

## Safety and interpretation

BTL speaker outputs are not ground. Do not ground either output, connect an earth-referenced scope clip to a speaker terminal, or bridge IC pins. Use insulated probes on accessible verified points; power off before moving clips. Disconnect all power before resistance or continuity checks. No need to desolder anything. Stop if unexpected DC differential, supply sag, heating, distortion, or loss of control.

The advertised 1 W at nominal 8 ohm corresponds to 2.83 Vrms for an ideal resistive load; this is not a safe operating target or verified continuous rating. Real speaker impedance varies with frequency. Initial attended sine tests only after idle checks and independent physical power cutoff, starting very low and conservatively staying below 0.5 Vrms indicated (31 mW nominal resistive estimate), short duration, no max volume and no unattended playback. DMM bandwidth cannot exclude higher-frequency energy or brief peaks. For actual power, clipping and startup transient qualification use a suitable differential oscilloscope setup and, where needed, a rated dummy load. Do not infer firmware volume-to-power mapping from percentage alone.

No raw photos or personal data uploaded. This is a separate documentation branch so it does not change the qualified candidate source hash.
