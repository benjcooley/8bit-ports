#!/usr/bin/env python3
"""Check both direction tables against original instructions and ordered tile reads."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

from run import compilers
from verified_reference import ROOT, packed_directions, reference_image, verified_rng_bytes

HERE = Path(__file__).resolve().parent
ARCADE = HERE.parent
CODE = [(0x65, 0x68), (0x2000, 0x2052), (0x283B, 0x28E3), (0x291E, 0x2A35)]


def run(directory, sanitize):
    directory.mkdir(parents=True, exist_ok=True)
    image = reference_image([(0, 0x2000), *CODE, (0x32FF, 0x330F)])
    assert image[:0x2000] == verified_rng_bytes()
    rows = [", ".join(f"0x{x:02x}" for x in image[i:i + 16])
            for i in range(0, len(image), 16)]
    (directory / "frightened_reference.h").write_text(
        "static const uint8_t frightened_reference[16384] = {\n"
        + ",\n".join(rows) + "\n};\n"
        + "static const uint16_t frightened_code_ranges[][2] = {\n"
        + ",\n".join(f"{{0x{a:x},0x{b:x}}}" for a, b in CODE) + "\n};\n")
    metadata = {
        "source_sha256": hashlib.sha256((ARCADE / "pacman_arcade.c").read_bytes()).hexdigest(),
        "reference_sha256": hashlib.sha256(image).hexdigest(),
        "runs": [],
    }
    selected = compilers()
    variants = [(compiler, f"host-{index}", ["-O2"])
                for index, compiler in enumerate(selected)]
    if sanitize:
        variants.append((selected[0], "sanitized", ["-O1", "-g",
            "-fsanitize=address,undefined", "-fno-omit-frame-pointer"]))
    for mode in ("compact", "full"):
        full = mode == "full"
        defines = ["-DARCADE_FULL_DIRECTIONS=1"] if full else []
        packed = packed_directions(full_directions=full)
        digest = hashlib.sha256(packed).hexdigest()
        for compiler, name, extra_flags in variants:
            output = directory / f"frightened-{mode}-{name}"
            flags = ["-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic",
                     *defines, *extra_flags, "-I", str(ROOT / "compiler/include"),
                     "-I", str(directory)]
            command = [compiler, *flags, str(HERE / "test_frightened.c"), "-o", str(output)]
            print("BUILD", " ".join(command), flush=True)
            subprocess.run(command, check=True)
            result = subprocess.run([str(output)], check=True, text=True, stdout=subprocess.PIPE)
            print(result.stdout, end="", flush=True)
            metadata["runs"].append({"mode": mode, "packed_bytes": len(packed),
                                     "packed_sha256": digest, "compiler": compiler,
                                     "flags": flags, "output": result.stdout})
    (directory / "frightened-results.json").write_text(json.dumps(metadata, indent=2) + "\n")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--output-dir", type=Path, help="retain test-only source image and host artifacts")
    parser.add_argument("--sanitize", action="store_true", help="also run Clang ASan/UBSan")
    args = parser.parse_args()
    if args.output_dir:
        run(args.output_dir.resolve(), args.sanitize)
    else:
        with tempfile.TemporaryDirectory(prefix="pacman-frightened-") as temporary:
            run(Path(temporary), args.sanitize)


if __name__ == "__main__":
    main()
