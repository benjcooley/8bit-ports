"""Boot the actual PRG and compare its first game against the packed C state."""
import argparse
from pathlib import Path
import subprocess
import tempfile

from py65.devices.mpu65c02 import MPU

import run
import video
from test_video import Vera


class Machine(Vera):
    """Model only the memory windows and VERA writes used by this PRG."""

    def __init__(self):
        super().__init__()
        self.banks = [bytearray(8192) for _ in range(run.PCM_BANK + 1)]
        self.loading = True

    def __getitem__(self, a):
        if 0xa000 <= a < 0xc000:
            assert self.loading or self.ram[0] == run.PCM_BANK
            return self.banks[self.ram[0]][a - 0xa000]
        return super().__getitem__(a)

    def __setitem__(self, a, v):
        if 0xa000 <= a < 0xc000:
            assert self.loading and self.ram[0] != 0
            self.banks[self.ram[0]][a - 0xa000] = v
        elif a == 0x9f23 and (self.loading or 0x1f9c0 <= self.addr[0] < 0x1fa00):
            self.vram[self.advance(0)] = v
        elif a == 0x9f27:
            self.ram[a] &= ~v
        else:
            super().__setitem__(a, v)


# Each record starts with the controller snapshot that produced it. Include
# the complete display shadows and all actors, even when a sprite is hidden.
ORACLE = r"""
#include <stddef.h>
#include <stdio.h>
#include <assert.h>
#pragma pack(push, 1)
#include "dkong_arcade.c"
#pragma pack(pop)
#include "preview/timing.h"
static unsigned clocks;

static void step(uint8_t stick, uint8_t switches)
{
    dk_frame(stick, 0, switches, 0x80);
    while (dk_run_task()) {}
    dk_idle();
    if (dk_game.mode == DK_PLAYING && dk_game.phase == 12)
        for (unsigned n = extra_idle_passes(&clocks); n; --n) dk_idle();
    putchar(stick);
    putchar(switches);
    fwrite(&dk_game, sizeof dk_game, 1, stdout);
    fwrite(&dk_stage, sizeof dk_stage, 1, stdout);
    fwrite(dk_tiles, sizeof dk_tiles, 1, stdout);
    fwrite(dk_sprites, sizeof dk_sprites, 1, stdout);
}

int main(void)
{
    printf("%zu %zu %zu %zu %zu %zu\n", sizeof dk_game, sizeof dk_stage, sizeof dk_tiles,
           sizeof dk_sprites, offsetof(dk_stage_t, timeout_phase), offsetof(dk_game_t, score));
    dk_reset();
    step(0, 0);
    step(0, 0);
    assert(!dk_game.credits && dk_game.mode == DK_ATTRACT);
    step(0, DK_COIN);
    step(0, 0);
    step(0, DK_START_ONE);
    for (int i = 0; i < 1200 && dk_game.phase != 12; ++i) step(0, 0);
    assert(dk_game.phase == 12 && dk_game.mode == DK_PLAYING);
    for (int i = 0; i < 267; ++i) step(dk_stage.player.x < 203 ? DK_RIGHT : DK_UP, 0);
    assert(dk_stage.player.x == 203 && dk_stage.player.y == 211);
    return 0;
}
"""


def check_unpack(prg, work):
    """Exercise the linked decoder across each offset, page and bank boundary."""
    labels = {name.lstrip("."): int(address, 16) for _, address, name in
              (line.split() for line in (work / "boot.lbl").read_text().splitlines())}
    # The unique prefix forces copies at each change of distance width.
    # Long runs exercise overlap and the special 256-byte count.
    prefix = bytes(range(16))
    cases = [b"", b"A" * 3, b"A" * 257, b"xy" * 258, bytes(range(256)) * 2]
    for distance in (32, 33, 256, 257, 2048, 2049):
        cases.append(prefix.ljust(distance, b"\xff") + prefix)
    for index, data in enumerate(cases):
        bus = Machine()
        bus.ram[0x801:0x801 + len(prg) - 2] = prg[2:]
        base = labels["base"]
        bus.ram[base:base + len(data) + 1] = b"\xa5" * (len(data) + 1)
        stream = run.pack(data)
        # Offset each test so that different control and payload bytes
        # straddle the bank boundary and the block ends in bank 2.
        split = 1 + index % (len(stream) - 1)
        bus.banks[1][-split:] = stream[:split]
        bus.banks[2][:len(stream)-split] = stream[split:]
        bus.ram[0] = 1
        src = labels["src"]
        bus.ram[src:src+2] = (0xc000 - split).to_bytes(2, "little")
        cpu = MPU(memory=bus, pc=labels["unpack"])
        cpu.sp = 0xfd
        bus.ram[0x1fe:0x200] = b"\xfe\xff"
        while cpu.pc != 0xffff:
            assert cpu.processorCycles < 200000
            cpu.step()
        assert bus.ram[base:base + len(data) + 1] == data + b"\xa5"
        assert cpu.sp == 0xff and bus.ram[0] == 2
        assert cpu.WordAt(src) == 0xa000 + len(stream) - split
        assert cpu.WordAt(labels["dst"]) == base + len(data)


def verify(archive, work, invincible=False):
    program = run.build(archive, work, invincible=invincible)
    work = program.parents[1]
    prg = program.read_bytes()
    assert prg[:2] == b'\x01\x08' and prg[6:12] == b'\x9e2061\0'
    assert 0x801 + len(prg) - 2 <= 0x9f00
    check_unpack(prg, work)
    labels = {name.lstrip("."): int(address, 16) for _, address, name in
              (line.split() for line in (work / "game.lbl").read_text().splitlines())}
    bus = Machine()
    bus.ram[0x801:0x801 + len(prg) - 2] = prg[2:]
    cpu = MPU(memory=bus, pc=2061)

    def until(name, limit):
        start = cpu.processorCycles
        while cpu.pc != labels[name]:
            assert cpu.processorCycles - start < limit, (name, hex(cpu.pc))
            cpu.step()
        return cpu.processorCycles - start

    boot_cycles = until("dk_boot", 5000000)
    game = (work / "game.bin").read_bytes()
    assert bus.ram[0xa00:0xa00 + len(game)] == game
    assert bus.vram[:0x6000] == video.assets(archive)[0][1]
    samples = (work / "walk.bin").read_bytes() + (work / "call.bin").read_bytes()
    assert bus.banks[run.PCM_BANK] == samples.ljust(8192, b"\0")
    assert bus.ram[0:2] == bytes(2) and not any(bus.banks[0])
    print(f"Unpacked graphics, banked PCM and resident game in {boot_cycles} cycles.")
    bus.loading = False
    (work / "oracle.c").write_text(ORACLE)
    subprocess.run(["cc", "-std=c99", "-O2", "-I", run.ROOT / "compiler/include",
                    "-I", run.GAME.parent, "oracle.c", "-o", "oracle"], check=True, cwd=work)
    sizes, records = subprocess.check_output([work / "oracle"]).split(b"\n", 1)
    *sizes, timeout_offset, score_offset = map(int, sizes.split())
    fields = dict(zip(("dk_game", "dk_stage", "dk_tiles", "dk_sprites"), sizes))
    stride = 2 + sum(fields.values())
    assert len(records) % stride == 0
    until("dk_ready", 500000)
    peak = frames = playing_peak = setup = 0
    for pos in range(0, len(records), stride):
        if pos:
            # Enter after input sampling. The live emulator and test_input.py
            # cover the KERNAL calls that produce these two bytes.
            bus.ram[labels["dk_input_buttons"]] = records[pos]
            bus.ram[labels["dk_input_system"]] = records[pos + 1]
            cpu.pc = labels["dk_tick"]
            phase = bus.ram[labels["DK_PHASE"]]
            mode = bus.ram[labels["DK_MODE"]]
            cycles = until("dk_ready", 300000)
            assert bus.ram[0:2] == bytes(2)
            # The one-off board draw runs at the end of the height card.
            # It may borrow one refresh, which the polling loop catches up
            # on during the spawn delay. Keep the steady-state budget strict.
            if mode == 3 and phase == 10 and bus.ram[labels["DK_PHASE"]] == 11:
                setup = cycles
            else:
                peak = max(peak, cycles)
            if mode == 3 and phase == 12:
                playing_peak = max(playing_peak, cycles)
        cursor = pos + 2
        for name, size in fields.items():
            base = labels[name]
            assert bus.ram[base:base + size] == records[cursor:cursor + size], (frames, name)
            cursor += size
        frames += 1
    assert bus.ram[0xa00:0xa00 + len(game)] == game
    print(f"PRG boot, graphics and {frames} snapshots matched. Cycles after input "
          f"peaked at {playing_peak} playing, {setup} drawing the board, {peak} outside setup.")
    assert 0 < playing_peak <= peak < 8000000 // 60
    assert 0 < setup < 2 * (8000000 // 60)

    # The climb should be identical in both builds. Expire the grace period
    # on the next tick and check that only practice stays in active play.
    assert bus.ram[labels["DK_PHASE"]] == 12
    bus.ram[labels["dk_stage"] + timeout_offset] = 3
    bus.ram[labels["dk_input_buttons"]] = 0
    cpu.pc = labels["dk_tick"]
    until("dk_ready", 300000)
    assert bus.ram[labels["DK_PHASE"]] == (12 if invincible else 13)
    print("Timeout survived in practice." if invincible else "Timeout started normal death.")

    if invincible:
        return

    # Finish this death as the last life with a qualifying score. The
    # independent native replay also earns a place without injecting state.
    bus.ram[labels["DK_LIVES"]] = 1
    score = labels["dk_game"] + score_offset
    bus.ram[score:score+4] = (0x006200).to_bytes(4, "little")

    def tick(buttons=0, switches=0):
        bus.ram[labels["dk_input_buttons"]] = buttons
        bus.ram[labels["dk_input_system"]] = switches
        cpu.pc = labels["dk_tick"]
        until("dk_ready", 300000)
        assert bus.ram[0:2] == bytes(2)
        return bus.ram[labels["DK_PHASE"]]

    for _ in range(310):
        if tick() == 16:
            break
    else:
        raise AssertionError("GAME OVER did not appear")
    assert bus.ram[labels["dk_tiles"] + 0x296] == 0x17  # G
    for _ in range(191):
        assert tick() == 16
    assert tick() == 20 and tick() == 21
    # Let the cursor settle on A, choose it, wrap left to END and submit.
    for buttons in (0, 16, 0, 2, 0):
        assert tick(buttons) == 21
    assert tick(16) == 20
    for _ in range(128):
        tick()
    assert bus.ram[labels["DK_MODE"]] == 1
    tick(switches=0x80)
    tick()
    assert bus.ram[labels["DK_MODE"]] == 2
    assert bus.ram[labels["dk_tiles"] + 0x1f6] == 0x11  # A in second place
    tick(switches=0x80)
    tick()
    for _ in range(4):
        tick(switches=8)
    assert bus.ram[labels["DK_MODE"]] == 3 and bus.ram[labels["DK_CREDITS"]] == 0
    assert bus.ram[0xa00:0xa00 + len(game)] == game
    print("GAME OVER, initials, rankings, attract and a new two-player start passed.")


if __name__ == "__main__":
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument("archive", type=Path, nargs="?", default=run.ARCHIVE)
    args.add_argument("--invincible", action="store_true")
    options = args.parse_args()
    with tempfile.TemporaryDirectory() as temp:
        verify(options.archive, Path(temp), options.invincible)
