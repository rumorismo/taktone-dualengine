#!/usr/bin/env python3
"""Use DigiCandy's Planet1 bitmap with elekloader's DigiSplash-derived DT 1.54 intro."""
import argparse
from pathlib import Path

from elekloader import elemod, formats, splash


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stock", required=True, type=Path, help="Local stock Digitakt OS 1.53 .syx")
    parser.add_argument("release", type=Path, help="DigiCandy v1.0 planet1-dt.elemod")
    parser.add_argument("output", type=Path, help="Output splash .elemod for personal use")
    args = parser.parse_args()
    if args.output.resolve() in (args.release.resolve(), args.stock.resolve()):
        parser.error("Choose an output path distinct from the inputs")

    original = elemod.load_any(args.release)
    if (original.id, original.version, original.sha256) != (
        "planet1", "1.0", "ad43fb1102ce3dd7bc1dc1a8eda470279dcdbf0945be8b0e0b773b32ba2945ad"
    ):
        parser.error("Expected the published DigiCandy v1.0 planet1-dt.elemod")

    section, offset = original.doc["symbols"]["digiscreen_frames"]
    stock, device, release = formats.load(args.stock)
    if device.key != original.dev.key or release != original.rel:
        parser.error("Use the stock Digitakt 1.53 image this release targets")
    image = formats.main_image(stock, device)
    # The release deduplicates some byte runs against its stock image.
    decoded = bytearray()
    for part in original.sections[section]["parts"]:
        if part[0] == "hex":
            decoded.extend(part[1])
        elif part[0] == "stock":
            start = part[1] - device.main_load
            end = start + part[2]
            if not 0 <= start <= end <= len(image):
                parser.error("Stock reference is outside the main image")
            decoded.extend(image[start:end])
        else:
            parser.error(f"Unexpected section part {part[0]}")
    frame = bytes(decoded[offset:])
    if len(frame) != 1024:
        parser.error("Expected one 128×64 monochrome frame")

    doc = splash.make(
        [frame], device="digitakt-mk1", os="1.54", title="Planet1",
        source="DigiAlchemydsp DigiCandy Planet1 v1.0",
    )
    args.output.write_bytes(splash.dumps(doc))
    print(args.output)


if __name__ == "__main__":
    main()
