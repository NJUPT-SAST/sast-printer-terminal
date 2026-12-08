"""Wrap a relocated STM32 application for the ESP32 HTTPS download."""
import argparse
import struct
import zlib
from pathlib import Path

BASE = 0x08010000
MAX_SIZE = 0x9F000
MAGIC = 0x31543353


def package(image, version):
    image += b"\xff" * (-len(image) % 4)
    if not 8 <= len(image) <= MAX_SIZE or not 1 <= version <= 0xFFFFFFFF:
        raise ValueError("invalid image size or version")
    stack, reset = struct.unpack_from("<II", image)
    if not 0x20000000 < stack <= 0x20030000 or stack % 8 or not (
        reset % 2 and BASE <= reset < BASE + len(image)
    ):
        raise ValueError("expected a valid STM32 application linked at 0x08010000")
    manifest = struct.pack("<5I", MAGIC, BASE, version, len(image), zlib.crc32(image))
    return manifest + image


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("app", type=Path)
    parser.add_argument("version", type=int)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.write_bytes(package(args.app.read_bytes(), args.version))
