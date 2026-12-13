"""Run host and linked target checks. The SDL tests have separate entry points."""
import argparse
import json
from pathlib import Path
from shutil import which
from subprocess import check_output, run
from rom import ARCHIVE, BUILD, HERE, ROOT, TOOLS, images

TESTS = HERE / "tests"


def compilers():
    for name in ("gcc", "gcc-16", "gcc-15", "gcc-14", "gcc-13"):
        if which(name) and "clang" not in check_output([name, "--version"], text=True).lower():
            return "clang", name
    raise SystemExit("GNU GCC and Clang are required")


def host(cc, program, vectors):
    binary = BUILD / f"{program}-{cc}"
    run([cc, "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror", "-I", ROOT / "compiler/include",
         TESTS / f"{program}.c", "-o", binary], check=True)
    trace = binary.with_suffix(".trace")
    if program == "dvg":
        run([binary, trace], check=True)
    else:
        with trace.open("wb") as output:
            run([binary], input=vectors, stdout=output, check=True)
    return trace


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", nargs="?", type=Path, default=ARCHIVE)
    args = parser.parse_args()
    _, vectors = images(args.archive)
    BUILD.mkdir(parents=True, exist_ok=True)
    np3 = BUILD / "035127-02.np3"
    np3.write_bytes(vectors)
    traces = {}
    for program in ("game", "dvg"):
        one, two = [host(cc, program, vectors) for cc in compilers()]
        if one.read_bytes() != two.read_bytes():
            raise ValueError(f"{program} host traces differ")
        traces[program] = one

    native = BUILD / "native"
    run(["rustc", "--edition", "2021", "-O", TESTS / "native.rs", "-o", native], check=True)
    exports = ("asteroid_reset", "asteroid_frame", "dvg_reset", "dvg_step")
    entries = [arg for name in exports for arg in ("--entry", name)]
    for cpu in ("6502", "z80", "65816"):
        for mode in ("-O1", "-O0"):
            image = BUILD / f"{cpu}{mode}.bin"
            flags = [mode] if mode == "-O1" else [mode, "--debug-contracts"]
            run([TOOLS / "cc8b", "--whole-program", "--link", "--target", cpu, *flags,
                 *entries, HERE / "asteroids_arcade.c", "-o", image], check=True)
            if cpu == "65816":
                continue  # Link only. Neither of the replay CPUs executes 65816.
            layout = json.loads(image.with_suffix(".json").read_text())
            addresses = [str(layout[key]) for key in ("rom_origin", "ram_origin", "ram_bytes")]
            run([native, cpu, image, *addresses, traces["dvg"], np3, traces["game"]], check=True)


if __name__ == "__main__":
    main()
