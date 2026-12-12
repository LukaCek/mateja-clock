# Immich preview compatibility — 2026-12-12

**All 80 current previews now decode with JPEGDEC 1.8.4.** A genuine extended
sequential JPEG blocked the album. Regenerating one bad preview and then the
17 other confirmed incompatible assets on Immich v3.4.2 produced baseline
SOF0 images. No firmware, original files, membership or global settings
changed during this audit.

## What was measured

Queried the exact-name album with the clock's five-item metadata pagination.
Matched the recorded failing asset prefix uniquely among 80 IDs, and checked
the logged version prefix, 344,151-byte size and signature. It was item **27**
in this snapshot (one-based; not a permanent identifier). Downloaded each
`GET /api/assets/{id}/thumbnail?size=preview&edited=true` and the corresponding
`size=thumbnail` to a private host directory. The private ID manifest and
images are not part of this repository.

| Initial sample | Count | Full host image decode | Clock validator | JPEGDEC 1.8.4 |
|---|---:|---|---|---|
| 8-bit SOF0 JPEG previews | 62 | 62 passed | 62 valid | 62 decoded |
| 8-bit SOF1 JPEG previews | 18 | 18 passed | 18 `not_baseline_jpeg` | 18 unsupported |
| WebP thumbnails | 80 | 80 passed | 80 `missing_soi` | 80 invalid files |

All 160 HTTP content lengths matched. All JPEGs ended in EOI, WebP RIFF
lengths matched, and Pillow loaded every raster. No progressive previews.
All 80 originals were reported as `image/jpeg`; this sample cannot certify
other original formats. The clock consumes **generated previews**, not the
originals. All 18 SOF1 previews were last modified on August 30, as were
36 valid SOF0 previews. The other 26 previews were SOF0. Thus age alone
is not a sufficient filter. Every SOF1 scan used table ID 2: seven used
both DC2 and AC2, four used DC2 only, and seven used AC2 only.

### Single-asset comparison

Confirmed server version and configuration: JPEG 1440p quality 80,
progressive off; WebP 250p quality 80; full size disabled; sRGB. Prefer
embedded preview and wide gamut were reported off. Rechecked both input
files before submitting one authorized `POST /api/assets/jobs` with
`name=regenerate-thumbnail` and a single asset ID. HTTP 204; checked the
actual new bytes rather than treating enqueue as completion.

| Item 27 | Before | After |
|---|---|---|
| HTTP Last-Modified (UTC) | Aug 30 15:08:05 | Dec 12 14:59:33 |
| Preview | `image/jpeg`, 344,151 bytes | `image/jpeg`, 344,708 bytes |
| Frame | SOF1, 1440×1920, 8 bit, 4:4:4 | SOF0, same geometry and precision |
| DHT symbol counts | DC0=10, DC1=8, AC0=56, AC1=28, AC2=26 | DC0=10, DC1=8, AC0=56, AC1=29 |
| SOS selectors (DC/AC) | 0/0, 1/1, **1/2** | 0/0, 1/1, **1/1** |
| Thumbnail | `image/webp`, 250×333, 17,866 bytes | `image/webp`, 250×333, 18,102 bytes |
| JPEGDEC on preview | open failed, error 3 | decoded 43,200/43,200 scaled pixels |

Walked JPEG segments using their declared lengths, including entropy byte
stuffing and EOI. Independently checked with `djpeg -verbose -verbose
-outfile /dev/null <preview>` (libjpeg-turbo 3.2.0). Both files start with
SOI, APP2 at byte 2 (length 496), DQT at 500 (length 132), frame at **634**
(length 17), DHT at 653 and SOS at 870 before / 828 after. Offsets are
zero-based. The frame is **outside** APP2. Both DQT tables are byte-identical
before and after: 64 8-bit entries each, ranges 5–25 and 5–156, selected
as 0/1/1. Both scans are sequential (Ss=0, Se=63, Ah=Al=0). Neither file
was truncated. Baseline permits table selectors 0 and 1, so changing only
the SOF byte would be incorrect.

The old encoder output used an extra Huffman table, not a progressive scan.
Turning progressive off does not guarantee baseline. Regeneration changed
the coding and decoded pixels; the old encoder build and historical settings
cannot be inferred from these files. The [v3.4.2 media repository](https://github.com/immich-app/immich/blob/v3.4.2/server/src/repositories/media.repository.ts)
passes quality, chroma sampling and progressive options to Sharp. A single
successful regeneration does not guarantee every encoder input will yield SOF0.

### Decoder and thumbnail checks

Compiled the same pinned `JPEGDEC.cpp` on Linux (`g++ -D__LINUX__ -std=c++17
-O2`), separately calling `jpegvalidation::validate` and JPEGDEC `open`
on every file, **even if validation failed**. `jpeg.inl` rejects `0xffc1`
with `JPEG_UNSUPPORTED_FEATURE` at open. Used `photo::selectDecodeScale`
for 320×240, RGB565 little-endian, max output size 1 and checked callback
geometry and pixel counts. All accepted previews covered their complete
scaled raster. This is a decoder test, not ESP32 SD, memory or promotion proof.

Item 27's thumbnail contains about 3% of the preview pixels. It has enough
resolution for the portrait foreground (180×240), but less detail. At that
size, comparing Pillow Lanczos resizes of thumbnail and preview gave RGB
PSNR 35.93 dB before and 35.51 dB after (preview as reference, not the
original). The clock cannot decode WebP. Thumbnails are not a drop-in fix.
The [v3.4.2 endpoint schema](https://github.com/immich-app/immich/blob/v3.4.2/open-api/immich-openapi-specs.json)
offers size and edit selection but no per-request baseline-encoding switch.

## Cache and next step

`digestAsset()` hashes length-framed `updatedAt`, original checksum,
edit flag and edit digest. It does **not** hash preview bytes, ETag or
Last-Modified. The installed in-memory incompatible-source entry matches
ID and version. If regeneration leaves that version unchanged, retries in
the same boot will still fail before fetching the replacement. Reboot clears
that negative cache; it does not invalidate already published state records.
For item 27, `updatedAt` changed, checksum and edit flag did not, and the
clock logged the new version prefix. All 80 IDs stayed in order, all original
checksums matched and only item 27's metadata timestamp changed.

**Confirmed on the installed CYD after regeneration:** the ordinary sync
processed item 27 successfully (job 231, 6,734 ms, 1/8 scale, 180×240
decoded, 25,336 bytes written and verified). It advanced through item 39,
then rejected item 40's 168,356-byte HTTP 200 SOF1 JPEG. No generation
was activated; status returned to idle with 80 remote and four local.
This confirms both the cache miss for the new revision and the next
independently predicted rejection. No additional job was requested.

**After the first job: 63/80 compatible.** The 17 outstanding snapshot positions
were 40, 45, 48, 54, 55, 57, 58, 59, 61, 62, 66, 69, 70, 71, 73, 74 and 75.
Use verified IDs, not ordinals, for any future jobs. One rejection still
prevents [whole-generation publication](BETA-1.md#can-one-sof1-image-block-the-rest-yes).

As a local fallback experiment, `jpegtran -copy none -optimize -outfile
<private-output> <private-preview>` produced SOF0 from **all 18** initial
SOF1 files. All 18 passed the validator and JPEGDEC, and decoded RGB was
identical to each input in Pillow. This rewrites entropy coding without
requantizing the photo. These private test files were not uploaded or installed.
If targeted regeneration ever leaves an SOF1, this is a demonstrated host
normalization option, not an automatic server or clock fix.

## Authorized follow-up: remaining 17 (2026-12-12)

Before submitting, matched all 80 original checksums, verified 17 distinct
IDs from the private audit, then re-downloaded those 17 previews and
confirmed each was byte-identical to its archived SOF1 input. Sent one
`regenerate-thumbnail` job request listing just those IDs (HTTP 204 at
15:43:28 UTC). No album edit, original write or system configuration change.

Downloaded all 80 current edited-preview endpoint responses again. All 17
target previews changed; the other 63 were byte-identical to the preceding
audit (including item 27's first regeneration). All 80 were complete SOF0
JPEGs, within the 8 MiB limit, with valid HTTP lengths, successful firmware
validation and complete JPEGDEC output using the clock scale and callback
geometry (8 at 1/2, 65 at 1/4, 7 at 1/8). No incompatible preview remained.

Rechecked ordered membership, source checksums, metadata results and the
configuration digest. Only server-managed `thumbhash` and `updatedAt` changed,
both on 13 assets. **Four regenerated previews retained the same version**
(40, 62, 71, 74), including the currently cached rejection at 40. After the
in-flight attempt returned to idle, verified the installed OTA0 binary in
place and reset once to discard the RAM-only rejection. The same normal
`ce5d154` beta restarted the pending anniversary sync. No settings were
cleared. Successful host decoding and device publication are distinct checks.

**Device follow-up: PASS.** The installed beta matched the 80 audited
records, reused four, converted 76 and activated the full generation.
All 80 active photos rendered in one sequential wrap after reboot. See
[device results](BETA-1.md#complete-80-photo-sync--2026-12-12) for the
timings and recovered SD errors, and the [publication follow-up](BETA-1.md#incremental-gallery-publication)
for the subsequent activation timing fix.
