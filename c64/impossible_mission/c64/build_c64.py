#!/usr/bin/env python3
"""Build a native, self-contained Commodore 64 rebuild (IMPOSSIB_C64.PRG).

Compiles the exact same portable impossible_mission_c64.c with cc8b (--target 6502
--whole-program --outline), links it with c64_shell.s via ca65/ld65, and appends the
15,360-byte VIC Bank 3 asset block ($4400..$7FFF -> loaded at $8300..$BEFF and copied
to $C400..$FFFF under $01=$34 at boot) into a single runnable C64 .prg (SYS 2061).
"""
from __future__ import annotations

import argparse
from pathlib import Path
import re
import struct
import subprocess
import sys

HERE = Path(__file__).resolve().parent
IM_DIR = HERE.parent
ROOT = HERE.parents[3]
CC8B = ROOT / "compiler/target/release/cc8b"


def run(cmd: list[str], cwd: Path | None = None) -> str:
    res = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True)
    if res.returncode != 0:
        raise RuntimeError(f"{' '.join(cmd)} failed:\n{res.stdout}\n{res.stderr}")
    return res.stdout


def load_c64_ram(src: Path) -> bytes:
    sys.path.insert(0, str(IM_DIR / "x16"))
    import build_x16  # type: ignore
    return build_x16.load_c64_ram(src)


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("assets", type=Path, help="Path to im_clean.prg, 64KB RAM dump, or impossible_mission.zip")
    ap.add_argument("-o", "--out", type=Path, default=ROOT / "build/impossible_mission-c64")
    args = ap.parse_args()

    out_dir = args.out.resolve()
    out_dir.mkdir(parents=True, exist_ok=True)

    source_path = IM_DIR / "impossible_mission_c64.c"
    source_text = source_path.read_text()

    sys.path.insert(0, str(IM_DIR / "x16"))
    import build_x16  # type: ignore

    print("1. Extracting original VIC Bank 1 graphics ($4400..$7FFF + minimap border)...")
    mem = load_c64_ram(args.assets)
    # Build 11,776-byte ($2E pages) VIC Bank 3 payload destined for $C400..$F1FF:
    #   ($7200..$7FFF in original C64 was 6502 code, NOT sprites -> $F200..$FFF9 is FREE RAM!)
    vic_assets = bytearray(mem[0x4400:0x7200])
    vic_assets[0x0980:0x09C0] = bytes(64)
    vic_assets[0x0980] = 0xC0
    vic_assets[0x0983] = 0xC0
    vic_assets[0x0986] = 0xC0
    vic_assets[0x1B80:0x1BB0] = mem[0xB563:0xB593]

    print("2. Generating c64_layout.inc from cc8b packed struct offsets...")
    build_x16.generate_layout_inc(source_text, out_dir)
    (out_dir / "c64_layout.inc").write_text((out_dir / "x16_layout.inc").read_text())

    print("3. Compiling impossible_mission_c64.c with cc8b (6502 --whole-program --outline)...")
    core_s = out_dir / "im_core.s"
    stats = run([
        str(CC8B), "--stats", "--target", "6502", "--whole-program", "--outline",
        "--entry", "im_boot", "--entry", "im_frame",
        str(source_path), str(core_s),
    ])
    print(stats.strip())
    # Map im_screen directly to VIC Bank 3 Screen RAM ($C000) and im_color
    # directly to C64 hardware Color RAM ($D800), plus place scratch BSS tables
    # in unused $0400, $0334, and $CD80 regions so the full 1984 game fits cleanly.
    s_txt = core_s.read_text()
    c64_seg_map = {
        "im_screen": "VIC_SCREEN",
        "im_color": "VIC_COLOR",
        "im_room_screen": "LOW_BSS",
        "im_password": "LOW_BSS",
        "im_term_pal_bak": "LOW_BSS",
        "im_term_color_bak": "CHAR_BSS",
        "im_room_furn": "CHAR_BSS",
        "im_bitrev": "TAPE_BSS",
        "im_furniture": "TAPE_BSS",
        "im_map_meta": "TAPE_BSS",
        "im_robots": "TAPE_BSS",
        "im_cards": "HIGH_BSS",
        "im_piece_work": "HIGH_BSS",
        "im_map": "HIGH_BSS",
        "im_pocket_screen": "HIGH_BSS",
        "im_pieces": "HIGH_BSS",
        "im_room_grid": "HIGH_BSS",
        "im_found_pieces": "HIGH_BSS",
    }
    for sym, seg_name in c64_seg_map.items():
        s_txt = re.sub(
            rf"^((?:__eb_obj_)?{sym}:\n\s+\.res\s+\d+)$",
            rf'.segment "{seg_name}"\n\1\n.segment "BSS"',
            s_txt,
            flags=re.M,
        )
    core_s.write_text(s_txt)

    print("4. Assembling with ca65 (--cpu 6502, stock NMOS 6502/6510)...")
    objs = []
    for name, src in [
        ("im_core.o", core_s),
        ("c64_shell.o", HERE / "c64_shell.s"),
    ]:
        obj = out_dir / name
        run(["ca65", "--cpu", "6502", "-I", str(out_dir), "-I", str(HERE), str(src), "-o", str(obj)])
        objs.append(str(obj))

    print("5. Linking raw C64 executable with ld65...")
    raw_prg = out_dir / "im_c64_raw.prg"
    map_path = out_dir / "impossib_c64.map"
    lbl_path = out_dir / "impossib_c64.lbl"
    run([
        "ld65", "-C", str(HERE / "c64.cfg"),
        "-m", str(map_path), "-Ln", str(lbl_path),
        "-o", str(raw_prg),
    ] + objs, cwd=out_dir)

    raw_bytes = raw_prg.read_bytes()
    load_addr = struct.unpack_from("<H", raw_bytes, 0)[0]
    code_end = load_addr + (len(raw_bytes) - 2)
    if code_end > 0xBD40:
        raise RuntimeError(f"C64 PRG code/rodata/data ended at ${code_end:04X} > $BD40!")

    # Pad from code_end to $BD40 and append 11,776-byte VIC Bank 3 assets ($BD40..$EB3F)
    pad = bytes(0xBD40 - code_end)
    final_prg = out_dir / "IMPOSSIB_C64.PRG"
    final_prg.write_bytes(raw_bytes + pad + bytes(vic_assets))

    print(
        f"Built {final_prg} ({final_prg.stat().st_size} bytes: "
        f"$0801..${code_end - 1:04X} core + $BD40..$EB3F VIC Bank 3 assets)"
    )
    mtxt = map_path.read_text()
    seg = re.search(r"Segment list:.*?\n\n", mtxt, re.S)
    if seg:
        print(seg.group(0).strip())


if __name__ == "__main__":
    main()
