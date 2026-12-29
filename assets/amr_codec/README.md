# Private, offline phone-side AMR decoder
Pinned upstream package: [@audio/decode-amr 1.3.1](https://audio.js.org/modules/decode-amr/) ([source](https://github.com/audiojs/decode/tree/master/packages/decode-amr)),
Apache-2.0, using the OpenCORE-AMR 0.1.6 decoder ([upstream](https://sourceforge.net/projects/opencore-amr/)).
The bundled LICENSE is directly from the package. This project adds a bounded
raw AMR-NB/WB frame preflight and simple unfragmented single-AMR-audio-track
3GP sample-table extractor. It does not expose encoder, microphone, network or
codec installation APIs. No additional ESP audio decoder is compiled.

Regenerate the deterministic compressed ES module without executing npm scripts:
```sh
npm pack @audio/decode-amr@1.3.1 --ignore-scripts
python tools/build_amr_codec.py audio-decode-amr-1.3.1.tgz
```
The script verifies the exact npm SHA512 integrity, extracts two fixed upstream
files and the license, combines them with the local bounded parser, and gzips
the result (no timestamp). npm SHA1: 8e33ca927e9344fbcdee7b62be480ad223c1c83d.
Asset SHA256: 00d5fc64e2cf22fafef81a0c0c6839132be498310b4b6ff27a0699e1982bc6a9.
Asset: 106,449 bytes compressed, 251,190 bytes uncompressed.

The portal lazily fetches this fixed module only for AMR/unsupported ISO BMFF
audio; the clock sends at most 1 KiB per nonblocking service turn, directly
from flash. No SD provisioning, arbitrary file serving, external runtime
connection or ESP decompression. CSP only adds 'wasm-unsafe-eval', not general
JavaScript 'unsafe-eval'. The WASM decoder and MP4/3GP parsing run on the phone.
Maximum input 8 MiB, maximum output 2 MiB / ~47 seconds. AMR frames are bounded
before decoding; malformed/truncated/nonmonophonic/unknown codec/fragmented or
unsupported sample tables fail closed.

Test fixture uses locally generated tones (no recordings/user files). Modern
Chromium native path: WAV, MP3, M4A/AAC, raw AAC, Ogg Vorbis, Ogg Opus,
FLAC, WebM Opus; browser support can differ. Fallback: raw AMR-NB and actual
FFmpeg 3GP AMR-NB; WB decoder tested on deterministic valid AMR-WB mode-0
frames, not a real recorder-produced WB voice recording. No guarantee for
arbitrary audio/video containers, encrypted audio or unknown codecs.
Converted WAV preview appears before explicit save. The selected alarm sound
is unchanged by upload.
