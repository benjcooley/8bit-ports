"""Compare packaged 65C02 replays to the host C game."""
import runpy
import run

if __name__ == "__main__":
    replay = runpy.run_path(str(run.HERE.parents[2] / "shared/x16/replay.py"))
    replay["check"](run, ("pilot", "idle"))
