# Battery indicator candidate

Based on the installed 1.1.3 audio source revision 764ba54, with the C3 ADC and opt-in UART changes. This is a development candidate, not an OTA release. The display requests battery state every 5 s after legacy link establishment (RTC and ping take priority), hides stale/invalid values as --%, and displays a tilde-prefixed *voltage-based estimate* of state of charge. It is not a calibrated coulomb counter and must not be used for battery protection. The indicator updates only its small backing rectangle, not the photo, and leaves alarm logic untouched.

C3 UART: type 0x04 request, 0x19 response. Last physically verified C3 measurement: meter 4.130 V, C3 mean 4.152 V. Old CYD reported no incoming frames on the reassembled bench wiring; end-to-end UART verification is still necessary. No permanent battery wiring qualification.

Build with cyd_tiny_wav_development; no release tag. Preserve current CYD OTA slot for rollback and qualify real scheduled alarm before handback.
