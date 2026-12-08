"""Pack the Noto Sans SC cmap and the terminal's native-size UI strikes."""

import argparse
from pathlib import Path
import re
import struct
import zlib

from fontTools.ttLib import TTFont
import numpy as np
from PIL import ImageFont


HEADER = struct.Struct("<8sIIII")
STRIKE = struct.Struct("<IIhh")
GLYPH = struct.Struct("<IIHBBbbH")
CAPACITY = 4 * 1024 * 1024
STRIKES = ((14, 500, 17, 4), (18, 500, 21, 5), (24, 700, 30, 7), (36, 750, 44, 10))


def rasterize(font, codepoint):
    char = chr(codepoint)
    mask, (left, top) = font.getmask2(char, mode="L", anchor="ls")
    bounds = mask.getbbox()
    advance = round(font.getlength(char))
    if bounds is None:
        return advance, 0, 0, 0, 0, b""
    x1, y1, x2, y2 = bounds
    width, height = x2 - x1, y2 - y1
    pixels = np.asarray(mask, dtype=np.uint16).reshape(mask.size[1], mask.size[0])
    levels = (pixels[y1:y2, x1:x2].reshape(-1) * 3 + 127) // 255
    packed = np.pad(levels.astype(np.uint8), (0, -levels.size % 4)).reshape(-1, 4)
    bitmap = ((packed[:, 0] << 6) | (packed[:, 1] << 4) |
              (packed[:, 2] << 2) | packed[:, 3]).tobytes()
    if len(bitmap) > 512:
        raise ValueError(f"Glyph U+{codepoint:04X} exceeds the firmware cache slot")
    return advance, width, height, left + x1, -(top + y2), bitmap


def build(source, output):
    root = Path(__file__).resolve().parents[2]
    strings = "".join((root / "Core" / "Src" / name).read_text(encoding="utf-8")
                      for name in ("printer_ui.c", "printer_ui_mock.c"))
    ui = {ord(c) for c in re.findall(r"[^\x00-\x7f]", strings)} | set(range(0x20, 0x7F))
    large = set(map(ord, " 印打印中待翻面不可用已停止空闲"))
    with TTFont(source) as original:
        complete = {cp for cp, name in original.getBestCmap().items()
                    if cp >= 0x20 and name != ".notdef"}

    strikes = [sorted(complete & ui), sorted(complete), sorted(complete & ui), sorted(complete & large)]
    index_bytes = len(STRIKES) * STRIKE.size + sum(map(len, strikes)) * GLYPH.size
    directory = bytearray()
    rows = bytearray()
    pixels = bytearray()

    for (size, weight, height, baseline), points in zip(STRIKES, strikes):
        font = ImageFont.truetype(str(source), size)
        font.set_variation_by_axes([weight])
        directory.extend(STRIKE.pack(len(STRIKES) * STRIKE.size + len(rows),
                                     len(points), height, baseline))
        for point in points:
            advance, w, h, dx, dy, bitmap = rasterize(font, point)
            offset = HEADER.size + index_bytes + len(pixels)
            rows.extend(GLYPH.pack(point, offset, advance, w, h, dx, dy, 0))
            pixels.extend(bitmap)
        print(f"{size}px: {len(points):,} glyphs", flush=True)

    index = directory + rows
    length = HEADER.size + len(index) + len(pixels)
    if length > CAPACITY or len(index) > 640 * 1024:
        raise ValueError(f"Font pack does not fit: {length:,} bytes, index {len(index):,} bytes")
    header = HEADER.pack(b"SASTFNT1", length, len(index), zlib.crc32(index), zlib.crc32(pixels))
    output.parent.mkdir(parents=True, exist_ok=True)
    with output.open("wb") as file:
        file.write(header)
        file.write(index)
        file.write(pixels)
    print(f"{output}: {length:,} bytes of {CAPACITY:,}, index {len(index):,} bytes", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="NotoSansSC-VF.ttf")
    parser.add_argument("output", type=Path, help="binary asset for the W25Q32")
    args = parser.parse_args()
    build(args.source, args.output)
