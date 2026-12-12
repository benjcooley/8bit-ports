#!/usr/bin/env python3
"""Original-byte checks for all three intermission state machines.

Expected output comes from original instructions reconstructed from four
hash-verified source banks. Player/Blinky movement and animation are explicit
call boundaries with controlled state changes, so ordering and post-movement
conditions are checked independently. Continuous native replay covers their
full integration. Timer producers run with at least one free timer slot, as
in the original cinematic schedule.
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

from run import compilers
from verified_reference import ROOT, reference_image

HERE = Path(__file__).resolve().parent


def run(directory, sanitize):
    directory.mkdir(parents=True, exist_ok=True)
    code=[(0x221,0x263),(8,0x38),(0x42,0x65),(0x506,0x51c),(0x5a5,0x5bf),(0xa0e,0xa7c),(0x1a70,0x1ac9),(0x1efe,0x1f25),(0x2108,0x230b)]
    image=reference_image(code+[(0x32ff,0x3307)])
    (directory/'intermissions_reference.h').write_text('static const uint8_t rom[16384]={\n'+','.join(map(str,image))+'};\nstatic const uint16_t code_ranges[][2]={'+','.join('{%d,%d}'%r for r in code)+'};\n')
    source=(ROOT/'ports/arcade/pacman/pacman_arcade.c').read_text()
    # Replace only independently verified movement/animation callees with
    # controlled boundary effects; all scene code and other helpers run intact.
    snapshot=source
    for name,call in [("arcade_intermission_player_move","player_boundary"),
                      ("arcade_intermission_blinky_move","blinky_boundary"),
                      ("arcade_animation_tick","animation_boundary")]:
        start=snapshot.index("void "+name+"(void)\n{")
        begin=snapshot.index("{",start)
        end=snapshot.index("\n}",begin)+2
        snapshot=snapshot[:begin]+"{\n    "+call+"();\n}"+snapshot[end:]
    (directory/"intermissions_snapshot.c").write_text(snapshot)
    m=[]
    def byte(a,f):m.append((a,f,1))
    def word(a,f):m.append((a,f,2))
    def coord(a,f):byte(a,f+'.row');byte(a+1,f+'.column')
    for i in range(32):byte(0x4cc0+2*i,f'queue.slots[{i}].command');byte(0x4cc1+2*i,f'queue.slots[{i}].parameter')
    for i in range(16):
     for j,f in enumerate(('countdown','command','parameter')):byte(0x4c90+3*i+j,f'timers[{i}].{f}')
    for i in range(4):
     for a,f in [(0x4d14,'ghost_step'),(0x4d1e,'ghost_next_step'),(0x4d0a,'ghost_tile'),(0x4d31,'ghost_pixel_tile')]:coord(a+2*i,f'{f}[{i}]')
     for a,f in [(0x4d28,'ghost_direction'),(0x4d2c,'ghost_next_direction'),(0x4da0,'ghost_state'),(0x4da7,'ghost_frightened'),(0x4db1,'reverse_pending')]:byte(a+i,f'{f}[{i}]')
    for a,f in [(0x4d12,'player_tile'),(0x4d26,'player_next_step'),(0x4d39,'player_pixel_tile'),(0x4d40,'steering_target')]:coord(a,f)
    word(0x4d44,'steering_distance')
    for a,f in [(0x4d30,'player_direction'),(0x4d3b,'steering_direction'),(0x4d3c,'player_next_direction'),(0x4db5,'reverse_pending[4]'),(0x4dd0,'combo'),(0x4dd1,'eaten_phase'),(0x4e00,'game_mode'),(0x4e02,'game_substate'),(0x4e04,'game_state'),(0x4e09,'current_player'),(0x4e70,'two_players'),(0x4e75,'alternate_names')]:byte(a,f)
    for a,prefix in [(0x4e0a,''),(0x4e38,'saved_player.')]:
     for off,f in [(2,'fruit_spawned[0]'),(3,'fruit_spawned[1]'),(4,'dots_eaten'),(5,'release_dots[0]'),(6,'release_dots[1]'),(7,'release_dots[2]'),(8,'release_mode'),(9,'level'),(10,'lives'),(11,'displayed_lives')]:byte(a+off,prefix+f)
     for i in range(30):byte(a+12+i,prefix+f'pellet_bits[{i}]')
     for i in range(4):byte(a+42+i,prefix+f'energizer_tiles[{i}]')
    for i in range(6):byte(0x4c02+2*i,f'sprites[{i}].image');byte(0x4c03+2*i,f'sprites[{i}].color')
    for i in range(4):coord(0x4d00+2*i,f'ghost_pixel[{i}]')
    coord(0x4d1c,'player_step');coord(0x4dd2,'fruit_pixel')
    for a,f in [(0x4d9d,'player_pause'),(0x4da6,'frightened'),(0x4db7,'elroy2'),(0x4dc4,'animation_clock'),(0x4dc8,'frightened_phase'),(0x4e06,'intermission1_state'),(0x4e07,'intermission2_state'),(0x4e08,'intermission3_state'),(0x4eac,'sound_frightened'),(0x4ebc,'sound_effects'),(0x4ecc,'audio.song_commands[0]'),(0x4edc,'audio.song_commands[1]'),(0x4eec,'audio.song_commands[2]')]:byte(a,f)
    word(0x4dbd,'frightened_duration');word(0x4dcb,'frightened_remaining');byte(0x4c8a,'clock.cadence')
    assert len({a+b for a,_,n in m for b in range(n)})==sum(n for _,_,n in m)
    f=['static void state_store(uint8_t *m) {']
    for a,k,n in m:
     f.append(f'm[0x{a:x}u]=(uint8_t)arcade_game.{k};')
     if n==2:f.append(f'm[0x{a+1:x}u]=(uint8_t)(arcade_game.{k}>>8);')
    for a,k in [(0x4c80,'queue.write_index'),(0x4c82,'queue.read_index')]:f.append(f'm[0x{a:x}u]=(uint8_t)(0xc0u+2u*arcade_game.{k});m[0x{a+1:x}u]=0x4cu;')
    for a,k in [(0x4e0a,'difficulty_index'),(0x4e38,'saved_player.difficulty_index'),(0x4e73,'difficulty_start')]:f.append(f'm[0x{a:x}u]=(uint8_t)(0x68u+arcade_game.{k});m[0x{a+1:x}u]=(uint8_t)((0x68u+arcade_game.{k})>>8);')
    f.append('m[0x4d4e]=(uint8_t)(arcade_game.player_patterns.elroy2>>16);m[0x4d4f]=(uint8_t)(arcade_game.player_patterns.elroy2>>24);m[0x4d50]=(uint8_t)arcade_game.player_patterns.elroy2;m[0x4d51]=(uint8_t)(arcade_game.player_patterns.elroy2>>8);')
    f.append('}\nstatic void state_load(const uint8_t *m) {')
    for a,k,n in m:
     f.append(f'arcade_game.{k}=m[0x{a:x}u];' if n==1 else f'arcade_game.{k}=(uint16_t)((uint16_t)m[0x{a:x}u]|((uint16_t)m[0x{a+1:x}u]<<8));')
    for a,k in [(0x4c80,'queue.write_index'),(0x4c82,'queue.read_index')]:f.append(f'arcade_game.{k}=(uint8_t)((m[0x{a:x}u]-0xc0u)/2u);')
    for a,k in [(0x4e0a,'difficulty_index'),(0x4e38,'saved_player.difficulty_index'),(0x4e73,'difficulty_start')]:f.append(f'arcade_game.{k}=(uint8_t)(m[0x{a:x}u]-0x68u);')
    f.append('arcade_game.player_patterns.elroy2=((uint32_t)m[0x4d4e]<<16)|((uint32_t)m[0x4d4f]<<24)|((uint32_t)m[0x4d50])|((uint32_t)m[0x4d51]<<8);')
    f.append('}')
    (directory/'intermissions_mapping.h').write_text('\n'.join(f)+'\n')
    configurations = [(compiler, f"host-{index}", ["-O2"])
                      for index, compiler in enumerate(compilers())]
    if sanitize:
        configurations.append((compilers()[0], "sanitized", ["-O1", "-g",
            "-fsanitize=address,undefined", "-fno-omit-frame-pointer"]))
    metadata = {
        "source_sha256": hashlib.sha256(source.encode()).hexdigest(),
        "reference_sha256": hashlib.sha256(image).hexdigest(),
        "runs": [],
    }
    for compiler, name, extra in configurations:
        executable = directory / ("intermissions-" + name)
        command = [compiler, "-std=c99", "-Wall", "-Wextra", "-Werror",
            "-pedantic", *extra, "-I", str(ROOT / "compiler/include"),
            "-I", str(HERE), "-I", str(directory),
            str(HERE / "test_intermissions.c"), "-o", str(executable)]
        print("BUILD", " ".join(command), flush=True)
        subprocess.run(command, check=True)
        result = subprocess.run([str(executable)], text=True, capture_output=True)
        print(result.stdout, end="", flush=True)
        print(result.stderr, end="", flush=True)
        result.check_returncode()
        metadata["runs"].append({"compiler": compiler, "flags": extra,
                                  "output": result.stdout})
    (directory / "intermissions-results.json").write_text(json.dumps(metadata, indent=2) + "\n")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--output-dir", type=Path, help="retain test-only source image and artifacts")
    parser.add_argument("--sanitize", action="store_true", help="also run Clang ASan/UBSan")
    args = parser.parse_args()
    if args.output_dir:
        run(args.output_dir.resolve(), args.sanitize)
    else:
        with tempfile.TemporaryDirectory(prefix="pacman-intermissions-") as temporary:
            run(Path(temporary), args.sanitize)


if __name__ == "__main__":
    main()
