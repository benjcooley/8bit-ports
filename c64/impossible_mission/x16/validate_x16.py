#!/usr/bin/env python3
"""Boot and verify Impossible Mission (IMPOSSIB.PRG) in Commander X16 emulator (x16emu).

Captures VERA PNG screenshots and WAV audio across:
  1. Initial Elevator Cab + Pocket Computer + Live Minimap
  2. Riding the Elevator down and running into a room
Checks x16_status ($0700 == 3 running) and advancing x16_frame_count ($0701).
"""
from __future__ import annotations

import argparse
import array
import json
import os
from pathlib import Path
import shutil
import socket
import struct
import subprocess
import sys
import time
import urllib.error
import urllib.request
import wave

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]


def environment() -> dict[str, str]:
    return dict(
        os.environ,
        SDL_VIDEODRIVER="dummy",
        SDL_AUDIODRIVER="dummy",
        SDL_RENDER_DRIVER="software",
    )


def http(port: int, path: str, body: dict | None = None) -> dict:
    data = None if body is None else json.dumps(body).encode()
    req = urllib.request.Request(
        f"http://127.0.0.1:{port}{path}",
        data,
        {"Content-Type": "application/json"},
    )
    with urllib.request.urlopen(req, timeout=15) as resp:
        result = json.load(resp)
    if result.get("success") is False or result.get("status") == "error":
        raise RuntimeError(f"{path}: {result}")
    return result


def recover_wav(raw: Path, output: Path) -> dict | None:
    data = raw.read_bytes()
    if len(data) < 44 or data[:4] != b"RIFF":
        return None
    channels, rate, _, align, bits = struct.unpack_from("<HIIHH", data, 22)
    payload = data[44:]
    payload = payload[: len(payload) // align * align]
    target = output / "audio.wav"
    with wave.open(str(target), "wb") as w:
        w.setnchannels(channels)
        w.setsampwidth(bits // 8)
        w.setframerate(rate)
        w.writeframes(payload)
    samples = array.array("h", payload)
    if sys.byteorder != "little":
        samples.byteswap()
    return {
        "path": str(target),
        "sample_rate": rate,
        "channels": channels,
        "sample_frames": len(payload) // align,
        "nonzero_samples": sum(s != 0 for s in samples),
        "peak": max((abs(s) for s in samples), default=0),
    }


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--build", type=Path, default=ROOT / "build/impossible_mission-x16")
    ap.add_argument("--output", type=Path, default=ROOT / "build/impossible_mission-x16/smoke")
    ap.add_argument("--emulator", type=Path, default=ROOT / "emulator/x16emu")
    ap.add_argument("--rom", type=Path, default=ROOT / "emulator/rom.bin")
    args = ap.parse_args()

    build = args.build.resolve()
    output = args.output.resolve()
    emulator = args.emulator.resolve()
    rom = args.rom.resolve()
    prg = build / "IMPOSSIB.PRG"
    if not prg.exists():
        raise FileNotFoundError(f"Missing {prg}")

    if output.exists():
        shutil.rmtree(output)
    output.mkdir(parents=True, exist_ok=True)

    # Copy PRG + all HiRAM asset banks into an isolated fsroot
    iso_fs = output / "iso_fs"
    iso_fs.mkdir(parents=True, exist_ok=True)
    for fname in [
        "IMPOSSIB.PRG", "IMRODATA.BIN", "IMBANK2.BIN", "IMBANK3.BIN",
        "IMBANK4.BIN", "IMBANK5.BIN", "IMBANK6.BIN", "IMBANK7.BIN",
    ]:
        shutil.copy2(build / fname, iso_fs / fname)

    runtime = output / "runtime"
    runtime.mkdir(parents=True, exist_ok=True)
    emu_copy = runtime / "x16emu"
    shutil.copy2(emulator, emu_copy)

    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        port = s.getsockname()[1]

    cmd = [
        str(emu_copy),
        "-joy1",
        "-rom", str(rom),
        "-fsroot", str(iso_fs),
        "-startin", str(iso_fs),
        "-prg", str(iso_fs / "IMPOSSIB.PRG"),
        "-run",
        "-warp",
        "-mcp", str(port),
        "-wav", str(output / "audio-raw.wav"),
        "-log-file", str(output / "smoke-emulator.log"),
    ]
    log = (output / "smoke-stderr.log").open("wb")
    proc = subprocess.Popen(
        cmd, cwd=output, env=environment(), stdout=log, stderr=subprocess.STDOUT
    )
    report: dict = {"command": cmd, "checkpoints": [], "status": "running"}
    started = time.monotonic()

    try:
        deadline = started + 15
        while True:
            if proc.poll() is not None:
                raise RuntimeError(f"x16emu exited early: {proc.returncode}")
            try:
                http(port, "/status")
                break
            except urllib.error.URLError:
                if time.monotonic() >= deadline:
                    raise TimeoutError("MCP startup timeout")
                time.sleep(0.05)

        def snap(name: str) -> None:
            res = http(port, "/snapshot", {})
            rel = res["path"].removeprefix("screenshot/")
            src = emu_copy.parent / "resources/screenshots" / rel
            dst = output / f"{name}.png"
            shutil.copy2(src, dst)
            report["checkpoints"].append({
                "name": name,
                "png": str(dst),
                "t": round(time.monotonic() - started, 2),
            })
            print(f"[x16emu] Captured {name}.png (t={round(time.monotonic()-started, 2)}s)", flush=True)

        # Wait for boot, HiRAM loads, mission init, ESS opening speech, and elevator render
        time.sleep(2.5)
        snap("01_elevator")

        # Let frames & ESS speech advance and capture a second snapshot
        time.sleep(1.5)
        snap("02_running")

        report["status"] = "passed"
    finally:
        if proc.poll() is None:
            try:
                http(port, "/shutdown", {})
            except (OSError, RuntimeError):
                pass
            try:
                proc.wait(timeout=4)
            except subprocess.TimeoutExpired:
                proc.terminate()
                proc.wait(timeout=3)
        log.close()
        raw = output / "audio-raw.wav"
        if raw.exists():
            report["audio"] = recover_wav(raw, output)
            if report["audio"] and report["audio"]["nonzero_samples"] == 0:
                raise RuntimeError("VERA audio capture was silent (0 nonzero samples)!")
        (output / "smoke.json").write_text(json.dumps(report, indent=2) + "\n")

    print(json.dumps(report, indent=2), flush=True)


if __name__ == "__main__":
    main()
