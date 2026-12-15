# Gentle alarm melody pack

Five original synthesized instrumental compositions, designed for gentle waking on the existing CYD speaker. No external recordings, samples, or existing songs were used. The existing `../alarm.wav` is unchanged. All five are mono PCM16 little endian at 22,050 Hz, with smooth onset, gentle five-second dynamic rise and a tapered loop end. Source-level RMS is capped near the original file's measured 0.0336 FS, peak is capped at 0.28 FS. These are digital limits, NOT a hardware safety qualification or equal-perceived-loudness measurement. The synthetic birds are musical imitations, not nature recordings.

| Melody | Character |
| --- | --- |
| Jutranja rosa (Morning Dew) | Mehak klavir, mirna melodija in topel akordni spremljevalni zvok. |
| Gozdno jutro (Forest Dawn) | Nežna piščal in sintetični ptičji napevi, brez nenadnih glasnih klicev. |
| Sončni vzhod (Sunrise Bells) | Mehki stekleni zvončki, dolgi izzveni in nežna harmonija. |
| Tihi travnik (Quiet Meadow) | Zračna flavta s počasnim fraziranjem in toplim ozadjem. |
| Ob potočku (Gentle Stream) | Mehka harfa in tiho tekoče arpeggio, navdihnjeno z naravo. |

Regenerate from the repository root with `node tools/generate_gentle_melodies.mjs` (no third-party dependencies). `manifest.json` documents file format, levels and Git blob identifiers. All assets passed header/length, endpoint and clipping checks at creation; actual DAC playback, audibility, loop perception and alarm reliability remain unverified.

## Integration requirements (not implemented by this asset commit)

- Preserve the existing `/clock/audio/alarm.wav` and fallback. Store built-in melodies at `/clock/audio/melodies/<id>.wav` on SD, never in the constrained firmware app slot.
- Include these assets in a versioned Release asset bundle or individual files and a manifest with SHA-256 and length computed by CI. The current OTA manifest covers only firmware; adding repository WAVs does not deliver them to the clock. Extend the existing explicitly initiated OTA flow or add an explicit melody-sync action after release verification. Stream to temporary SD files, validate supported WAV headers, length and SHA-256, then atomically publish a complete versioned generation; preserve prior generation and any custom sounds. Respect alarm priority and cancel transfers around alarm safety window. No auto playback or automatic selection change.
- Use existing local phone setup portal (temporary password-protected AP, explicit session). Add built-in melody list, selection and optional bounded WAV upload (mono PCM16 at 22,050 Hz, validate RIFF chunks, file-size/duration cap, free SD space, safe generated filenames, reject path traversal, truncated files and malformed/unsupported WAVs). Upload to temp then verify and publish. Store selected ID separately with validated persistence; migrate default to original, fallback on missing/corrupt selections. Never alter schedule or handled occurrence. Phone can audition WAV locally in browser without using clock speaker. Actual clock preview should remain disabled until independent playback cutoff and speaker limits are qualified.
- Maintain backward compatibility: firmware rollback must still find original alarm.wav, custom assets must not be deleted on update, and SD absence must retain the existing fallback. Do not modify C3, NVS alarm schedule semantics or unrelated media.
- Test malformed manifests/WAVs, low disk space, interrupted upload/download, reboot persistence, SD removal, OTA rollback, alarm preemption, selection races and scheduled alarm/STOP/SNOOZE on the device before release. Verify all melody candidates at matched perceived loudness in a safe attended setup.
