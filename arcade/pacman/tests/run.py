#!/usr/bin/env python3
"""Run native C oracles against selected, verified Pac-Man program bytes."""
import argparse
import hashlib
from pathlib import Path
import shutil
import subprocess
import tempfile
from verified_reference import reference_image

HERE = Path(__file__).resolve().parent
ARCADE = HERE.parent
INCLUDE = ARCADE.parents[2] / "compiler" / "include"
SELFTEST = HERE.parents[2] / "tests" / "support" / "z80_subset_selftest.c"
CODE_RANGES = [(0x08, 0x38), (0x42, 0x68),
               (0x1DC, 0x219), (0x221, 0x247), (0x25B, 0x263),
               (0x070E, 0x0796), (0x0814, 0x0843),
               (0x0C42, 0x0E23), (0x0E36, 0x0E6C), (0x1376, 0x141F),
               (0x1004, 0x100B), (0x1047, 0x1053), (0x171D, 0x1F9A), (0x2000, 0x2018), (0x2018, 0x2069),
               (0x2069, 0x2108),
               (0x2379, 0x2387), (0x238D, 0x23A8), (0x2419, 0x24D7),
               (0x253D, 0x2675), (0x268B, 0x2698),
               (0x2730, 0x283B), (0x2966, 0x2A23),
               (0x2A5A, 0x2AE0), (0x2B0B, 0x2B17), (0x2B33, 0x2B6A), (0x2B7E, 0x2BA1)]
DATA_RANGES = [(0x219, 0x221), (0x247, 0x25B), (0x0796, 0x0814), (0x0843, 0x0879),
               (0x23A8, 0x23E8), (0x32FF, 0x3307), (0x330F, 0x3435), (0x2B17, 0x2B33),
               (0x3435, 0x35B2), (0x35B5, 0x36A5)]
RANGES = CODE_RANGES + DATA_RANGES


def reference_bytes():
    # Unselected bytes remain zero, preserving the bounded oracle image.
    return reference_image(RANGES)


def compilers():
    selected = []
    clang = shutil.which("clang")
    if clang:
        selected.append(clang)
    for name in ("gcc", "gcc-16", "gcc-15", "gcc-14", "gcc-13"):
        path = shutil.which(name)
        if path and "clang" not in subprocess.check_output([path, "--version"], text=True).lower():
            selected.append(path)
            break
    if not selected:
        raise RuntimeError("an ordinary C99 compiler (Clang or GNU GCC) is required")
    return selected


def selftest(compiler, flags, directory, name):
    output = directory / ("oracle-selftest-" + name)
    subprocess.run([compiler, *flags, str(SELFTEST), "-o", str(output)],
                   check=True)
    subprocess.run([str(output)], check=True)
    for mode in ("unmapped", "operand", "dd_halt", "fd_halt", "exx", "adc", "sbc_a"):
        rejected = subprocess.run([str(output), mode], capture_output=True, text=True)
        expected = "outside verified code" if mode in ("unmapped", "operand") else "unsupported"
        if rejected.returncode == 0 or expected not in rejected.stderr:
            raise AssertionError(f"oracle rejection {mode}: {rejected.returncode}, {rejected.stderr}")
    print("Oracle rejection checks: 7 passed", flush=True)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--sanitize", action="store_true", help="also run Clang ASan/UBSan")
    parser.add_argument("--fixture", type=Path, help="write bounded native input/Z80-output records")
    parser.add_argument("--scheduler-fixture", type=Path, help="write canonical task/clock operation records")
    parser.add_argument("--movement-fixture", type=Path, help="write canonical ghost movement records")
    parser.add_argument("--player-fixture", type=Path, help="write canonical player/collision records")
    parser.add_argument("--interaction-fixture", type=Path, help="write canonical fruit/pellet/energizer records")
    parser.add_argument("--scoring-fixture", type=Path, help="write canonical scoring and ordered video records")
    parser.add_argument("--lifecycle-fixture", type=Path, help="write canonical ghost release/house/phase records")
    parser.add_argument("--startup-fixture", type=Path, help="write canonical actor/difficulty initialization records")
    parser.add_argument("--sequence-fixture", type=Path, help="write coherent four-ghost movement records")
    parser.add_argument("--maze-fixture", type=Path, help="write maze/pellet tile-memory records")
    args = parser.parse_args()
    image = reference_bytes()
    print("Selected-byte test image SHA-256 (other bytes zero):",
          hashlib.sha256(image).hexdigest(), flush=True)
    with tempfile.TemporaryDirectory(prefix="pacman-arcade-") as temporary:
        directory = Path(temporary)
        rows = [", ".join(f"0x{byte:02x}" for byte in image[start:start + 16])
                for start in range(0, len(image), 16)]
        (directory / "reference_bytes.h").write_text(
            "static const uint8_t reference_rom[16384] = {\n" + ",\n".join(rows) + "\n};\n"
            + "static const uint16_t reference_code_ranges[][2] = {\n"
            + ",\n".join(f"{{0x{begin:04x}, 0x{end:04x}}}" for begin, end in CODE_RANGES)
            + "\n};\n")
        selected = compilers()
        fixture = None
        scheduler_fixture = None
        movement_fixture = None
        player_fixture = None
        interaction_fixture = None
        scoring_fixture = None
        lifecycle_fixture = None
        startup_fixture = None
        sequence_fixture = None
        maze_fixture = None
        maze_access_fixture = None
        for index, compiler in enumerate(selected):
            output = directory / f"test-{index}"
            flags = ["-std=c99", "-O2", "-Wall", "-Wextra", "-Werror", "-pedantic",
                     "-I", str(INCLUDE)]
            print(Path(compiler).name + " oracle:", flush=True)
            selftest(compiler, flags, directory, str(index))
            subprocess.run([compiler, *flags, "-c", str(ARCADE / "pacman_arcade.c"),
                            "-o", str(directory / f"standalone-{index}.o")], check=True)
            subprocess.run([compiler, *flags, "-I", str(directory), str(HERE / "test_arcade.c"),
                            "-o", str(output)], check=True)
            print(Path(compiler).name + ":", flush=True)
            trace = directory / f"trace-{index}.bin"
            scheduler_trace = directory / f"scheduler-{index}.bin"
            movement_trace = directory / f"movement-{index}.bin"
            player_trace = directory / f"player-{index}.bin"
            interaction_trace = directory / f"interaction-{index}.bin"
            scoring_trace = directory / f"scoring-{index}.bin"
            lifecycle_trace = directory / f"lifecycle-{index}.bin"
            startup_trace = directory / f"startup-{index}.bin"
            sequence_trace = directory / f"sequence-{index}.bin"
            maze_trace = directory / f"maze-{index}.bin"
            arguments = [str(output)]
            if args.fixture or args.scheduler_fixture or args.movement_fixture or args.player_fixture or args.interaction_fixture or args.scoring_fixture or args.lifecycle_fixture or args.startup_fixture or args.sequence_fixture or args.maze_fixture:
                arguments.append(str(trace) if args.fixture else "-")
            if args.scheduler_fixture or args.movement_fixture or args.player_fixture or args.interaction_fixture or args.scoring_fixture or args.lifecycle_fixture or args.startup_fixture or args.sequence_fixture or args.maze_fixture:
                arguments.append(str(scheduler_trace) if args.scheduler_fixture else "-")
            if args.movement_fixture or args.player_fixture or args.interaction_fixture or args.scoring_fixture or args.lifecycle_fixture or args.startup_fixture or args.sequence_fixture or args.maze_fixture:
                arguments.append(str(movement_trace) if args.movement_fixture else "-")
            if args.player_fixture or args.interaction_fixture or args.scoring_fixture or args.lifecycle_fixture or args.startup_fixture or args.sequence_fixture or args.maze_fixture:
                arguments.append(str(player_trace) if args.player_fixture else "-")
            if args.interaction_fixture or args.scoring_fixture or args.lifecycle_fixture or args.startup_fixture or args.sequence_fixture or args.maze_fixture:
                arguments.append(str(interaction_trace) if args.interaction_fixture else "-")
            if args.scoring_fixture or args.lifecycle_fixture or args.startup_fixture or args.sequence_fixture or args.maze_fixture:
                arguments.append(str(scoring_trace) if args.scoring_fixture else "-")
            if args.lifecycle_fixture or args.startup_fixture or args.sequence_fixture or args.maze_fixture:
                arguments.append(str(lifecycle_trace) if args.lifecycle_fixture else "-")
            if args.startup_fixture or args.sequence_fixture or args.maze_fixture:
                arguments.append(str(startup_trace) if args.startup_fixture else "-")
            if args.sequence_fixture or args.maze_fixture:
                arguments.append(str(sequence_trace) if args.sequence_fixture else "-")
            if args.maze_fixture:
                arguments.append(str(maze_trace))
            subprocess.run(arguments, check=True)
            if args.fixture:
                captured = trace.read_bytes()
                if fixture is not None and captured != fixture:
                    raise AssertionError("host compilers disagree on original Z80 fixture")
                fixture = captured
            if args.scheduler_fixture:
                captured = scheduler_trace.read_bytes()
                if scheduler_fixture is not None and captured != scheduler_fixture:
                    raise AssertionError("host compilers disagree on original scheduler fixture")
                scheduler_fixture = captured
            if args.movement_fixture:
                captured = movement_trace.read_bytes()
                if movement_fixture is not None and captured != movement_fixture:
                    raise AssertionError("host compilers disagree on original movement fixture")
                movement_fixture = captured
            if args.player_fixture:
                captured = player_trace.read_bytes()
                if player_fixture is not None and captured != player_fixture:
                    raise AssertionError("host compilers disagree on original player fixture")
                player_fixture = captured
            if args.interaction_fixture:
                captured = interaction_trace.read_bytes()
                if interaction_fixture is not None and captured != interaction_fixture:
                    raise AssertionError("host compilers disagree on original interaction fixture")
                interaction_fixture = captured
            if args.scoring_fixture:
                captured = scoring_trace.read_bytes()
                if scoring_fixture is not None and captured != scoring_fixture:
                    raise AssertionError("host compilers disagree on original scoring fixture")
                scoring_fixture = captured
            if args.lifecycle_fixture:
                captured = lifecycle_trace.read_bytes()
                if lifecycle_fixture is not None and captured != lifecycle_fixture:
                    raise AssertionError("host compilers disagree on original lifecycle fixture")
                lifecycle_fixture = captured
            if args.startup_fixture:
                captured = startup_trace.read_bytes()
                if startup_fixture is not None and captured != startup_fixture:
                    raise AssertionError("host compilers disagree on original startup fixture")
                startup_fixture = captured
            if args.sequence_fixture:
                captured = sequence_trace.read_bytes()
                if sequence_fixture is not None and captured != sequence_fixture:
                    raise AssertionError("host compilers disagree on original sequence fixture")
                sequence_fixture = captured
            if args.maze_fixture:
                captured = maze_trace.read_bytes()
                if maze_fixture is not None and captured != maze_fixture:
                    raise AssertionError("host compilers disagree on original maze fixture")
                maze_fixture = captured
                accesses = Path(str(maze_trace)+".access.bin").read_bytes()
                if maze_access_fixture is not None and accesses != maze_access_fixture:
                    raise AssertionError("host compilers disagree on original ordered maze accesses")
                maze_access_fixture = accesses
                shutil.copyfile(str(maze_trace)+".tiles.csv",str(args.maze_fixture)+".tiles.csv")
        if args.sanitize:
            clang = shutil.which("clang")
            if clang is None:
                raise RuntimeError("--sanitize requires clang")
            output = directory / "test-sanitize"
            flags = ["-std=c99", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-pedantic",
                     "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                     "-I", str(INCLUDE)]
            print("Clang ASan/UBSan oracle:", flush=True)
            selftest(clang, flags, directory, "sanitize")
            subprocess.run([clang, *flags, "-I", str(directory), str(HERE / "test_arcade.c"),
                            "-o", str(output)],
                           check=True)
            print("Clang ASan/UBSan:", flush=True)
            subprocess.run([str(output)], check=True)
        if args.fixture:
            args.fixture.write_bytes(fixture)
            print("Canonical fixture SHA-256:", hashlib.sha256(fixture).hexdigest(), flush=True)
        if args.scheduler_fixture:
            args.scheduler_fixture.write_bytes(scheduler_fixture)
            print("Scheduler fixture SHA-256:", hashlib.sha256(scheduler_fixture).hexdigest(), flush=True)
        if args.movement_fixture:
            args.movement_fixture.write_bytes(movement_fixture)
            print("Movement fixture SHA-256:", hashlib.sha256(movement_fixture).hexdigest(), flush=True)
        if args.player_fixture:
            args.player_fixture.write_bytes(player_fixture)
            print("Player fixture SHA-256:", hashlib.sha256(player_fixture).hexdigest(), flush=True)
        if args.interaction_fixture:
            args.interaction_fixture.write_bytes(interaction_fixture)
            print("Interaction fixture SHA-256:", hashlib.sha256(interaction_fixture).hexdigest(), flush=True)
        if args.scoring_fixture:
            args.scoring_fixture.write_bytes(scoring_fixture)
            print("Scoring fixture SHA-256:", hashlib.sha256(scoring_fixture).hexdigest(), flush=True)
        if args.lifecycle_fixture:
            args.lifecycle_fixture.write_bytes(lifecycle_fixture)
            print("Lifecycle fixture SHA-256:", hashlib.sha256(lifecycle_fixture).hexdigest(), flush=True)
        if args.startup_fixture:
            args.startup_fixture.write_bytes(startup_fixture)
            print("Startup fixture SHA-256:", hashlib.sha256(startup_fixture).hexdigest(), flush=True)
        if args.sequence_fixture:
            args.sequence_fixture.write_bytes(sequence_fixture)
            print("Sequence fixture SHA-256:", hashlib.sha256(sequence_fixture).hexdigest(), flush=True)
        if args.maze_fixture:
            args.maze_fixture.write_bytes(maze_fixture)
            Path(str(args.maze_fixture)+".access.bin").write_bytes(maze_access_fixture)
            print("Maze fixture SHA-256:", hashlib.sha256(maze_fixture).hexdigest(), flush=True)
            print("Maze ordered-access SHA-256:", hashlib.sha256(maze_access_fixture).hexdigest(), flush=True)


if __name__ == "__main__":
    main()
