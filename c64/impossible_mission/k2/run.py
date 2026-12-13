"""Build, verify, and launch Impossible Mission on the Wildbits K2 (65816 PGZ)."""
import argparse
from pathlib import Path
import struct
import subprocess
import wave

from graphics import segments

HERE = Path(__file__).resolve().parent
GAME = HERE.parent
ROOT = HERE.parents[3]
BUILD = ROOT / "build/impossible_mission-k2"
EMU = ROOT / "emulators/wildbitsk2-emu/target/release/k2emu"
CC8B = ROOT / "compiler/target/release/cc8b"
DEFAULT_IMG = ROOT / "build/impossible_mission/im_clean.prg"


def pgz_seg(address: int, data: bytes = b"") -> bytes:
    return address.to_bytes(3, "little") + len(data).to_bytes(3, "little") + data


def build(image_path: Path, cheats: bool = True) -> Path:
    BUILD.mkdir(parents=True, exist_ok=True)
    source = BUILD / "impossible_mission-k2.c"
    asm_file = BUILD / "im_k2.asm"
    boot_s = BUILD / "boot.s"
    core_o = BUILD / "im_k2.o"
    boot_o = BUILD / "boot.o"
    map_file = BUILD / "im_k2.map"
    pgz = BUILD / "impossible_mission-k2.pgz"

    adapter = (HERE / "adapter.c").read_text()
    adapter = adapter.replace('#include "../impossible_mission_c64.c"',
                              (GAME / "impossible_mission_c64.c").read_text())
    if not cheats:
        adapter = "#define IM_CHEATS 0\n" + adapter
    source.write_text(adapter)

    # 1. Compile C -> 65816 assembly with outlining enabled.
    subprocess.run([
        str(CC8B), "--target", "65816", "--whole-program", "--outline", "-O1",
        "--stats", "--entry", "k2_game", str(source), "-o", str(asm_file)
    ], check=True)

    # 2. Emit 8-byte Bank-0 cold-boot stub: enter native mode (E=0, DBR=0, D=0),
    #    then JSL $01:__eb_fn_k2_game (switches PBR=1 while keeping DBR=0).
    boot_s.write_text(
        ".p816\n"
        ".import k2_game\n"
        '.segment "BOOT"\n'
        "k2_boot:\n"
        "    clc\n"
        "    xce\n"
        "    .byte $22\n"
        "    .word k2_game\n"
        "    .byte $01\n"
        "    stp\n"
    )

    # 3. Assemble & link into Bank 0 (BOOT/DATA/RODATA/BSS) + Bank 1 (CODE).
    subprocess.run(["ca65", "--cpu", "65816", str(asm_file), "-o", str(core_o)], check=True)
    subprocess.run(["ca65", "--cpu", "65816", str(boot_s), "-o", str(boot_o)], check=True)
    subprocess.run([
        "ld65", "-C", str(HERE / "k2.cfg"), "-m", str(map_file),
        str(boot_o), str(core_o)
    ], cwd=BUILD, check=True)

    bank0 = (BUILD / "bank0.bin").read_bytes()
    bank1 = (BUILD / "bank1.bin").read_bytes()
    if 0x0200 + len(bank0) > 0xC000:
        raise ValueError(f"Bank 0 DATA+RODATA overflows $C000 ({len(bank0)} B)")
    if 0x0200 + len(bank1) > 0x10000:
        raise ValueError(f"Bank 1 CODE overflows 64 KiB ({len(bank1)} B)")

    # 4. Pack bare-metal K2 PGZ (Z format: 24-bit addr, 24-bit len, entry=$000200).
    image = bytearray(b"Z")
    image.extend(pgz_seg(0x000200, bank0))
    image.extend(pgz_seg(0x010200, bank1))
    for address, block in sorted(segments(image_path)):
        image.extend(pgz_seg(address, block))
    image.extend(pgz_seg(0x000200))  # zero-length entry record at k2_boot ($000200)
    pgz.write_bytes(image)
    print(f"Built {pgz} ({pgz.stat().st_size:,} B: Bank0={len(bank0):,} B, Bank1 CODE={len(bank1):,} B)",
          flush=True)
    return pgz


def check(pgz: Path) -> None:
    """Headless verification in k2emu: Epyx title, attract hallway, ESS speech WAV, elevator & room."""
    # 1. Boot onto verbatim 1984 US Epyx title screen (frame 30)
    title_png = BUILD / "check_title.png"
    subprocess.run([str(EMU), str(pgz), "--frames", "30", "--png", str(title_png)], check=True)

    # 2. Wait past 8-second Epyx screen -> verify hidden attract hallway renders (frame 620)
    attract_png = BUILD / "check_attract.png"
    subprocess.run([str(EMU), str(pgz), "--frames", "620", "--png", str(attract_png)], check=True)

    # 3. Press Space -> record ESS speech WAV + live elevator & minimap
    elev_keys = BUILD / "check_elev.keys"
    elev_keys.write_text(
        "30 Space down\n"
        "33 Space up\n"
        "90 Space down\n"
        "93 Space up\n"
        "120 Down down\n"
        "160 Down up\n"
    )
    elev_png = BUILD / "check_elev.png"
    play_wav = BUILD / "check_play.wav"
    subprocess.run([
        str(EMU), str(pgz), "--frames", "180",
        "--keys", str(elev_keys), "--png", str(elev_png), "--wav", str(play_wav)
    ], check=True)

    # 4. Walk right from Shaft 0 into the adjacent room (works with both IM_CHEATS=1 and IM_CHEATS=0!)
    room_keys = BUILD / "check_room.keys"
    room_keys.write_text(
        "20 Space down\n"
        "23 Space up\n"
        "100 Space down\n"
        "103 Space up\n"
        "115 Right down\n"
        "270 Right up\n"
    )
    room_png = BUILD / "check_room.png"
    subprocess.run([
        str(EMU), str(pgz), "--frames", "310",
        "--keys", str(room_keys), "--png", str(room_png)
    ], check=True)

    with wave.open(str(play_wav), "rb") as wf:
        raw = wf.readframes(wf.getnframes())
        samples = struct.unpack(f"<{len(raw)//2}h", raw)
        peak = max((abs(s) for s in samples), default=0)
        if peak < 100:
            raise RuntimeError(f"Expected nonzero K2 audio in {play_wav}, got peak={peak}")
    print(f"K2 headless checks passed: title={title_png.name}, attract={attract_png.name}, "
          f"elev={elev_png.name}, room={room_png.name}, audio peak={peak}", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path, nargs="?", default=DEFAULT_IMG,
                        help="Path to im_clean.prg, 64KB RAM dump, or impossible_mission.zip")
    parser.add_argument("--no-cheats", action="store_true", help="Build with IM_CHEATS=0")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--build", action="store_true", help="Only build the PGZ")
    mode.add_argument("--check", action="store_true", help="Build and run headless k2emu checks")
    args = parser.parse_args()

    pgz = build(args.image, cheats=not args.no_cheats)
    if args.check:
        check(pgz)
    elif not args.build:
        subprocess.run([str(EMU), str(pgz)], check=True)


if __name__ == "__main__":
    main()
