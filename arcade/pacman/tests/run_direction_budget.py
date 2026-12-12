#!/usr/bin/env python3
"""Check the compact direction budget and compare both frame traces."""
from pathlib import Path
import subprocess
import tempfile

from run import INCLUDE, compilers

HERE = Path(__file__).resolve().parent


def main():
    reference = None
    with tempfile.TemporaryDirectory(prefix="direction-budget-") as directory:
        exe = Path(directory) / "budget"
        for compiler in compilers():
            for mode in ("compact", "full"):
                flags = ["-DARCADE_FULL_DIRECTIONS=1"] if mode == "full" else []
                subprocess.run([compiler, "-std=c99", "-O2", "-pedantic", "-Wall", "-Wextra",
                                "-Werror", "-I", INCLUDE, *flags, HERE / "test_direction_budget.c",
                                "-o", exe], check=True)
                report = subprocess.check_output([exe], text=True)
                print(f"{compiler} {mode} {report}", end="", flush=True)
                if reference is not None and report != reference:
                    raise ValueError("Direction budgets or frame traces disagree")
                reference = report


if __name__ == "__main__":
    main()
