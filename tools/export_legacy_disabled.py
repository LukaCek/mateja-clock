#!/usr/bin/env python3
"""Convert one verified v2 snapshot into disabled legacy settings on a spare card."""
import argparse
import datetime
import json
from pathlib import Path
import struct
import zlib


def disabled_settings(data):
    (crc, revision, size, version, group, alarm_rev, _, _, date, handled,
     enabled, hour, minute, days, snooze, volume, _, _) = struct.unpack(
        "<IIHBBIIIIq8B", data)
    if (zlib.crc32(data[4:]) != crc or not revision or not alarm_rev or
            (size, version, group) != (32, 2, 0x81) or enabled > 1 or
            hour > 23 or minute > 59 or not 1 <= days <= 127 or
            not 1 <= snooze <= 60 or volume > 100):
        raise ValueError("Invalid v2 snapshot")
    if date:
        datetime.datetime.strptime(str(date), "%Y%m%d")
    if handled:
        if not 197001010000 <= handled <= 220012312359:
            raise ValueError("Invalid handled occurrence")
        datetime.datetime.strptime(str(handled), "%Y%m%d%H%M")
    return {"version": 1, "alarm": {
        "enabled": False, "hour": hour, "minute": minute,
        "daysMask": days, "snoozeMinutes": snooze, "volume": volume,
    }, "handled_occurrence": handled}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("snapshot", type=Path)
    parser.add_argument("empty_config_directory", type=Path)
    args = parser.parse_args()
    settings = disabled_settings(args.snapshot.read_bytes())
    target = args.empty_config_directory
    if any(target.iterdir()):
        parser.error("Use an empty clock/config directory on a separate card")
    with (target / "settings.json").open("x", encoding="ascii") as output:
        json.dump(settings, output, separators=(",", ":"))


if __name__ == "__main__":
    main()
