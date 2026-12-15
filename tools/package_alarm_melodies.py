#!/usr/bin/env python3
"""Build a versioned SD melody release bundle; does not flash or upload."""
import argparse
import hashlib
import io
import json
from pathlib import Path
import re
import struct
import wave
import zipfile

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "assets/sd/audio/melodies"
MAX_BYTES = 2 * 1024 * 1024
ID = re.compile(r"[a-z0-9_]{1,48}")

def inspect(data):
    if len(data) % 2 or not 44 <= len(data) <= MAX_BYTES:
        raise ValueError("Invalid WAV size")
    if data[:4] != b"RIFF" or int.from_bytes(data[4:8], "little") + 8 != len(data):
        raise ValueError("Invalid RIFF length")
    if len(data)<44 or data[8:16]!=b"WAVEfmt " or data[36:40]!=b"data" or struct.unpack_from("<IHHIIHHI", data,16)!=(16,1,1,22050,44100,2,16,0x61746164) or int.from_bytes(data[40:44],"little")!=len(data)-44:
        raise ValueError("Noncanonical PCM header")
    with wave.open(io.BytesIO(data), "rb") as wav:
        if (wav.getnchannels(), wav.getsampwidth(), wav.getframerate(), wav.getcomptype()) != (1, 2, 22050, "NONE"):
            raise ValueError("Unsupported WAV format")
        frames = wav.getnframes()
        if not 22050 * 2 <= frames <= 22050 * 45:
            raise ValueError("Unsupported duration")
        pcm=wav.readframes(frames)
        if len(pcm) != frames * 2:
            raise ValueError("Truncated PCM")
    # Match the firmware's integer source-level admission guards exactly.
    energy=first_energy=total=0
    for i,(sample,) in enumerate(struct.iter_unpack("<h",pcm)):
        if abs(sample)>9175:
            raise ValueError("Source peak too high")
        total+=sample
        energy+=sample*sample
        if i<44100:
            first_energy+=sample*sample
    if not 164*164*frames <= energy <= 1300*1300*frames or first_energy<104*104*44100 or abs(total)>100*frames:
        raise ValueError("Source level, initial audibility or DC guard failed")
    return {"size": len(data), "sha256": hashlib.sha256(data).hexdigest(),
            "frames": frames, "duration_seconds": frames / 22050}

def build(out, version, assets=ASSETS):
    if not re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", version):
        raise ValueError("Use a numeric x.y.z asset version")
    source = json.loads((assets / "manifest.json").read_text(encoding="utf-8"))
    items = source["melodies"]
    if not 1 <= len(items) <= 5:
        raise ValueError("Invalid melody count")
    entries, seen, files = [], set(), {}
    for item in items:
        ident = item["id"]
        if not ID.fullmatch(ident) or ident in seen:
            raise ValueError("Invalid or duplicate melody ID")
        seen.add(ident)
        filename = ident + ".wav"
        data = (assets / filename).read_bytes()
        meta = inspect(data)
        if "bytes" in item and item["bytes"] != meta["size"]:
            raise ValueError("Source manifest length mismatch: " + ident)
        # Match the checked-in source Git blob identity if present.
        git_sha = hashlib.sha1(f"blob {len(data)}\0".encode() + data).hexdigest()
        if item.get("git_blob_sha", git_sha) != git_sha:
            raise ValueError("Source manifest Git blob mismatch: " + ident)
        entries.append({"id": ident, "name": item["name"], "filename": filename, **meta})
        files[filename] = data
    manifest = {"schema": 1, "product": "mateja-clock-melodies", "version": version,
                "format": {"codec": "pcm_s16le", "sample_rate": 22050, "channels": 1},
                "melodies": entries}
    raw = (json.dumps(manifest, ensure_ascii=False, indent=2) + "\n").encode()
    if len(raw)>2048:
        raise ValueError("Manifest exceeds the current firmware limit")
    out.mkdir(parents=True, exist_ok=True)
    (out / "melodies-manifest.json").write_bytes(raw)
    for filename, data in files.items():
        (out / filename).write_bytes(data)
    # Convenient for phones/PC; device integration should stream individual WAVs.
    with zipfile.ZipFile(out / "mateja-clock-melodies.zip", "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("manifest.json", raw)
        for filename, data in files.items():
            z.writestr(filename, data)
    return manifest

if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--version", required=True, help="Melody asset version x.y.z")
    p.add_argument("--output", required=True, type=Path)
    args = p.parse_args()
    m = build(args.output, args.version)
    print(f"Packaged {len(m['melodies'])} melodies in {args.output}")
