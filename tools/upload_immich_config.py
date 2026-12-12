#!/usr/bin/env python3
"""Provision the clock's SD-only Immich configuration over USB serial."""

import argparse
import json
import os
import sys
import time
import urllib.parse

PROJECT_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
if PROJECT_ROOT not in sys.path:
    sys.path.insert(0, PROJECT_ROOT)

from tools.gift_reset import (  # noqa: E402
    DEFAULT_PORT,
    STARTUP_SETTLE_SECONDS,
    list_dir_entries,
    open_serial,
    upload_putfile,
)

IMMICH_CONFIG_PATH = "/clock/config/immich.json"
IMMICH_ALBUM = "Mateja CLK"


def read_credentials(path):
    values = {}
    with open(path, "r", encoding="utf-8") as handle:
        for line_number, raw_line in enumerate(handle, start=1):
            line = raw_line.strip()
            if not line or line.startswith("#"):
                continue
            if "=" not in line:
                raise ValueError("invalid credential line %d" % line_number)
            name, value = line.split("=", 1)
            name = name.strip()
            value = value.strip()
            if name not in ("IMMICH_URL", "IMMICH_KEY"):
                raise ValueError("unknown credential name on line %d" %
                                 line_number)
            if name in values:
                raise ValueError("duplicate %s" % name)
            values[name] = value

    for name in ("IMMICH_URL", "IMMICH_KEY"):
        if not values.get(name):
            raise ValueError("%s is missing or empty" % name)
    return values


def build_config(credentials):
    raw_url = credentials["IMMICH_URL"]
    try:
        parsed = urllib.parse.urlsplit(raw_url)
        port = parsed.port
    except ValueError as error:
        raise ValueError("IMMICH_URL is invalid") from error
    path = parsed.path.rstrip("/")
    if (parsed.scheme != "https" or not parsed.hostname or
            parsed.username is not None or parsed.password is not None or
            path or parsed.query or parsed.fragment or
            parsed.netloc.startswith("[") or parsed.netloc.endswith(":") or
            port == 0):
        raise ValueError("IMMICH_URL must be an HTTPS authority")
    base_url = urllib.parse.urlunsplit((parsed.scheme, parsed.netloc, "", "", ""))
    if len(base_url.encode("utf-8")) >= 128:
        raise ValueError("IMMICH_URL is too long")

    api_key = credentials["IMMICH_KEY"]
    if len(api_key.encode("utf-8")) >= 256:
        raise ValueError("IMMICH_KEY is too long")
    if any(ord(char) < 0x21 or ord(char) == 0x7f for char in api_key):
        raise ValueError("IMMICH_KEY contains whitespace or a control character")

    return {
        "version": 1,
        "base_url": base_url,
        "api_key": api_key,
        "album": IMMICH_ALBUM,
    }


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="Upload /clock/config/immich.json to the Mateja Clock.")
    parser.add_argument("--port", default=DEFAULT_PORT,
                        help="CYD serial port (default: %s)" % DEFAULT_PORT)
    parser.add_argument("--credentials", required=True,
                        help="local IMMICH_URL/IMMICH_KEY file to read in place")
    args = parser.parse_args(argv)

    try:
        config = build_config(read_credentials(args.credentials))
    except (OSError, ValueError) as error:
        sys.exit("ERROR: %s" % error)

    payload = json.dumps(config, separators=(",", ":")).encode("utf-8")
    if len(payload) > 1024:
        sys.exit("ERROR: generated immich.json exceeds 1024 bytes")

    ser = open_serial(args.port)
    try:
        time.sleep(STARTUP_SETTLE_SECONDS)
        ser.reset_input_buffer()
        ok, detail = upload_putfile(ser, payload, IMMICH_CONFIG_PATH)
        if not ok:
            sys.exit("ERROR: immich.json upload failed: %s" % detail)
        _, files = list_dir_entries(ser, "/clock/config")
        if files.get(IMMICH_CONFIG_PATH) != len(payload):
            sys.exit("ERROR: immich.json size mismatch on SD (%s != %d)" %
                     (files.get(IMMICH_CONFIG_PATH), len(payload)))
    finally:
        ser.close()

    print("Immich config uploaded")
    print("  base URL: %s" % config["base_url"])
    print("  album: %s" % config["album"])
    return 0


if __name__ == "__main__":
    sys.exit(main())
