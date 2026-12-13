#!/usr/bin/env python3
"""Check contact priority in a linked normal or practice X16 build."""
import argparse
import os
from pathlib import Path

from py65.devices.mpu65c02 import MPU
from validate_emulator import labels, prg

BUILD = Path(os.environ.get('X16_BUILD',
             Path(__file__).resolve().parents[4] / 'build/arcade-x16'))


def call(cpu, address):
    # Simulate JSR with a sentinel return address. Reset the CPU flags,
    # including decimal mode, at the same boundary as the game driver.
    cpu.pc, cpu.sp, cpu.p = address, 0xfd, cpu.UNUSED | cpu.INTERRUPT
    cpu.memory[0x1fe:0x200] = b'\xfe\xff'
    for _ in range(2000):
        cpu.step()
        if cpu.pc == 0xffff:
            return
    raise AssertionError(f'collision did not return at ${cpu.pc:04x}')


def check(invincible):
    symbol = labels(BUILD / 'pacman.lbl')
    # Keep bank 1 visible throughout. Zeroed BSS puts all four ghosts at
    # the player's coordinates for both tile and pixel contact.
    memory = bytearray(65536)
    for filename in ('PACMAN.PRG', 'X16CORE.BIN'):
        start, data = prg(BUILD / filename)
        memory[start:start + len(data)] = data
    cpu = MPU(memory=memory)
    cases = 0
    for routine in ('arcade_collide_tiles', 'arcade_collide_pixels'):
        # Attract demo, live round, maze flash and intermission.
        for mode, state in ((1, 3), (3, 3), (3, 16), (3, 32)):
            for blue in range(16):
                for inactive in range(16):
                    memory[symbol['X16_GAME_MODE']] = mode
                    memory[symbol['X16_GAME_STATE']] = state
                    memory[symbol['X16_FRIGHTENED']] = 1
                    for field in ('X16_SELECTED', 'X16_LETHAL', 'X16_COMBO'):
                        memory[symbol[field]] = 0
                    for i in range(4):
                        memory[symbol['X16_GHOST_FRIGHTENED'] + i] = (blue >> i) & 1
                        memory[symbol['X16_GHOST_INACTIVE'] + i] = (inactive >> i) & 1
                    call(cpu, symbol[routine])

                    # Highest eligible bit wins, in cabinet order from
                    # Clyde (4) to Blinky (1). Only live play gets immunity.
                    eligible = 15 & ~inactive
                    if invincible and mode == state == 3:
                        eligible &= blue
                    winner = eligible.bit_length()
                    edible = int(bool(winner and blue & (1 << (winner - 1))))
                    expected = (winner, 0 if edible else winner, edible)
                    actual = tuple(memory[symbol[f]] for f in
                                   ('X16_SELECTED', 'X16_LETHAL', 'X16_COMBO'))
                    if actual != expected:
                        raise AssertionError((routine, mode, state, blue, inactive, actual, expected))
                    cases += 1
    print(f'Passed {cases} linked collisions with invincibility {invincible}.')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--invincible', action='store_true')
    check(parser.parse_args().invincible)
