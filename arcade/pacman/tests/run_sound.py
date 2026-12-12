#!/usr/bin/env python3
"""Original sound control instructions versus independently serialized C."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import tempfile
import zlib

from run import compilers
from verified_reference import ROOT, reference_image

HERE = Path(__file__).resolve().parent
ARCADE = HERE.parent
CODE = [(0x10, 0x28), (0x9D, 0xD5), (0x2CC1, 0x2FBA)]
DATA = [(0x3B30, 0x3CE0)]


def prepare(directory):
    image = reference_image(CODE + DATA)
    rows = [",".join(str(x) for x in image[i:i + 32])
            for i in range(0, len(image), 32)]
    (directory / "sound_reference.h").write_text(
        "static const uint8_t sound_rom[16384] = {\n" + ",\n".join(rows)
        + "\n};\nstatic const uint16_t sound_code_ranges[][2]={"
        + ",".join(f"{{{a},{b}}}" for a, b in CODE) + "};\n")
    fields = []

    def byte(address, field):
        fields.append((address, field, 1))

    for i in range(3):
        for j, field in enumerate([
            "active", "waveform", "initial_frequency", "frequency_step", "period",
            "frequency_delta", "repeats", "initial_volume", "volume_delta", "envelope",
            "countdown", "phase", "frequency", "volume",
        ]):
            byte(0x4E9E + 16 * i + j, f"audio.effects[{i}].{field}")
        for offset, field in [
            (2, "active"), (3, "waveform"), (4, "shift"), (9, "initial_volume"),
            (11, "envelope"), (12, "countdown"), (13, "note"), (14, "frequency"), (15, "volume"),
        ]:
            byte(0x4ECC + 16 * i + offset, f"audio.songs[{i}].{field}")
        fields.append((0x4ED2 + 16 * i, f"audio.songs[{i}].cursor", 2))
        byte(0x4ECC + 16 * i, f"audio.song_commands[{i}]")
        byte(0x5045 + 5 * i, f"audio.presented_waveform[{i}]")
    for i in range(16):
        byte(0x4E8C + i, f"audio.registers[{i}]")
        byte(0x5050 + i, f"audio.presented_registers[{i}]")
    byte(0x4E9C, "sound_extra_life")
    byte(0x4EAC, "sound_frightened")
    byte(0x4EBC, "sound_effects")
    byte(0x4C84, "clock.forward")
    assert len({address + k for address, _, width in fields for k in range(width)}) == sum(
        width for _, _, width in fields)
    text = "static void sound_store(uint8_t *m) {\n"
    for address, field, width in fields:
        if width == 1:
            text += f"m[0x{address:x}u]=arcade_game.{field};\n"
        else:
            text += (f"{{uint16_t v=(uint16_t)(arcade_game.{field}+0x3bd4u); "
                     f"m[0x{address:x}u]=(uint8_t)v; m[0x{address+1:x}u]=(uint8_t)(v>>8);}}\n")
    text += "}\nstatic void sound_load(const uint8_t *m) {\n"
    for address, field, width in fields:
        if width == 1:
            text += f"arcade_game.{field}=m[0x{address:x}u];\n"
        else:
            text += (f"arcade_game.{field}=(uint16_t)((uint16_t)((uint16_t)m[0x{address:x}u]"
                     f"|((uint16_t)m[0x{address+1:x}u]<<8))-0x3bd4u);\n")
    (directory / "sound_mapping.h").write_text(text + "}\n")
    source = (ARCADE / "pacman_arcade.c").read_text()
    match = re.search(r"const uint8_t arcade_sound_wavetable\[256\] = \{(.*?)\};", source, re.S)
    assert match is not None
    wave = bytes(int(x, 16) for x in re.findall(r"0x([0-9a-f]+)", match[1]))
    assert len(wave) == 256
    assert zlib.crc32(wave) == 0xA9CC86BF
    assert hashlib.sha1(wave).hexdigest() == "bbcec0570aeceb582ff8238a4bc8546a23430081"
    return {
        "source_sha256": hashlib.sha256(source.encode()).hexdigest(),
        "selected_reference_sha256": hashlib.sha256(image).hexdigest(),
        "waveform_crc32": "a9cc86bf",
        "waveform_sha1": hashlib.sha1(wave).hexdigest(),
        "runs": [],
    }


def run(directory, sanitize):
    directory.mkdir(parents=True, exist_ok=True)
    metadata = prepare(directory)
    selected = compilers()
    variants = [(compiler, f"host-{i}", ["-O2"]) for i, compiler in enumerate(selected)]
    if sanitize:
        variants.append((selected[0], "sanitized", ["-O1", "-g",
            "-fsanitize=address,undefined", "-fno-omit-frame-pointer"]))
    for compiler, name, extra_flags in variants:
        output = directory / ("sound-" + name)
        flags = ["-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic", *extra_flags,
                 "-I", str(ROOT / "compiler/include"), "-I", str(directory)]
        command = [compiler, *flags, str(HERE / "test_sound.c"), "-o", str(output)]
        print("BUILD", " ".join(command), flush=True)
        subprocess.run(command, check=True)
        result = subprocess.run([str(output)], check=True, text=True, capture_output=True)
        print(result.stdout, end="", flush=True)
        metadata["runs"].append({"compiler": compiler, "flags": flags, "output": result.stdout})
    (directory / "sound-results.json").write_text(json.dumps(metadata, indent=2) + "\n")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--output-dir", type=Path, help="retain test-only source image and host artifacts")
    parser.add_argument("--sanitize", action="store_true", help="also run Clang ASan/UBSan")
    args = parser.parse_args()
    if args.output_dir:
        run(args.output_dir.resolve(), args.sanitize)
    else:
        with tempfile.TemporaryDirectory(prefix="pacman-sound-") as temporary:
            run(Path(temporary), args.sanitize)


if __name__ == "__main__":
    main()
