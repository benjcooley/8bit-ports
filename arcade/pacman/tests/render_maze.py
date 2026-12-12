#!/usr/bin/env python3
"""Render verified tile-memory cells, without substituting character ROM glyphs."""
import argparse
import csv
import hashlib
import json
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("csv", type=Path, help="actual original/C tile bytes from run.py")
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    with args.csv.open() as source:
        rows = list(csv.DictReader(source))
    assert len(rows) == 1024
    assert [int(row["offset"]) for row in rows] == list(range(1024))
    original = bytes(int(row["original"]) for row in rows)
    translated = bytes(int(row["c"]) for row in rows)
    assert original == translated, "the visualization cannot hide a mismatch"
    fixture_path = Path(str(args.csv).removesuffix(".tiles.csv"))
    fixture = fixture_path.read_bytes()
    assert fixture[:8] == b"PMMAZV1\0" and (len(fixture) - 8) % 2119 == 0
    record_count = (len(fixture) - 8) // 2119
    assert fixture[-2119 + 1059 + 34:-2] == original, "CSV must match the last original-derived record"
    cell, margin, gap = 14, 28, 36
    panel_width, panel_height = 28 * cell, 32 * cell
    image = Image.new("RGB", (2 * panel_width + 2 * margin + gap, panel_height + 166), "#10151f")
    draw = ImageDraw.Draw(image)
    font = ImageFont.load_default(size=14)
    title = ImageFont.load_default(size=20)
    draw.text((margin, 15), "Verified maze and pellet tile memory", font=title, fill="#f5f7ff")
    draw.text((margin, 45), "Categorical cells from actual writes; no character-ROM glyphs or game frame", font=font, fill="#b4c0d4")
    palette = {"wall": "#365cce", "blank": "#18212f", "dot": "#fff2cd", "energizer": "#f8b744", "other": "#bf59c6"}
    for panel, (label, memory) in enumerate((("Original Z80 bytes", original), ("Translated C", translated))):
        left, top = margin + panel * (panel_width + gap), 101
        draw.text((left, 76), label, font=font, fill="#e0e8fa")
        for column in range(28):
            for row in range(32):
                tile = memory[64 + column * 32 + row]
                x, y = left + (27 - column) * cell, top + row * cell
                kind = "wall" if tile >= 0xc0 else "dot" if tile == 0x10 else "energizer" if tile == 0x14 else "blank" if tile == 0x40 else "other"
                draw.rectangle((x, y, x + cell - 2, y + cell - 2), fill=palette[kind])
    y = 101 + panel_height + 12
    draw.text((margin, y), "Blue: wall tile   Cream: dot $10   Gold: energizer $14   Dark: blank $40", font=font, fill="#b4c0d4")
    draw.text((margin, y + 23), "After drawing, saving, removing one dot/energizer, saving, and redrawing: 1,024/1,024 bytes match", font=font, fill="#b4c0d4")
    image.save(args.output)
    args.output.with_suffix(".json").write_text(json.dumps({
        "source_csv": str(args.csv), "source_csv_sha256": hashlib.sha256(args.csv.read_bytes()).hexdigest(),
        "fixture": str(fixture_path), "fixture_sha256": hashlib.sha256(fixture).hexdigest(),
        "record_index": record_count - 1, "record_bytes": 2119,
        "tile_window_sha256": hashlib.sha256(original).hexdigest(), "matching_bytes": 1024,
        "displayed_original_addresses": "$4040..$43BF", "column_order": "reversed, as original coordinate convention",
        "description": "Categorical tile-memory cells from independently checked original and C output; not original character graphics or a complete gameplay frame"
    }, indent=2) + "\n")


if __name__ == "__main__":
    main()
