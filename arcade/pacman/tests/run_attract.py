#!/usr/bin/env python3
"""Original-byte attract producer, scripted dispatch and automatic steering tests.

Expected outputs come from original instructions. Movement, animation, blink
and eyes-palette routines are explicit call boundaries here; their independent
routine tests and the continuous native frontend replay cover their bodies.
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
    code=[(8,0x38),(0x42,0x68),(0x413,0x5e5),(0x879,0x899),(0x1efe,0x1f9a),(0x2000,0x2052),(0x24c9,0x24d7),(0x28e3,0x291e),(0x2966,0x2a23)]
    image=reference_image(code+[(0x32ff,0x3307)])
    (directory/'attract_reference.h').write_text('static const uint8_t rom[16384]={\n'+','.join(map(str,image))+'};\nstatic const uint16_t code_ranges[][2]={'+','.join('{%d,%d}'%r for r in code)+'};\n')
    source=(ROOT/'ports/arcade/pacman/pacman_arcade.c').read_text()
    # Isolate only the four previously verified script-call boundaries. The
    # actual production attract dispatch/steering/reversal bodies are unchanged.
    start = source.index("static void arcade_attract_script_tick(void)\n{")
    end = source.index("\n}", start) + 2
    original_body = source[start:end]
    body = original_body
    for old, new, count in (
            ("arcade_movement_substep", "movement_boundary", 2),
            ("arcade_animation_tick", "animation_boundary", 1),
            ("arcade_energizer_blink", "blink_boundary", 1),
            ("arcade_eyes_palette_tick", "palette_boundary", 1)):
        assert body.count(old + "();") == count
        body = body.replace(old + "();", new + "();")
    (directory / "attract_snapshot.c").write_text(source[:start] + body + source[end:])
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
    assert len({a+b for a,_,n in m for b in range(n)})==sum(n for _,_,n in m)
    f=['static void state_store(uint8_t *m) {']
    for a,k,n in m:
     f.append(f'm[0x{a:x}u]=(uint8_t)arcade_game.{k};')
     if n==2:f.append(f'm[0x{a+1:x}u]=(uint8_t)(arcade_game.{k}>>8);')
    for a,k in [(0x4c80,'queue.write_index'),(0x4c82,'queue.read_index')]:f.append(f'm[0x{a:x}u]=(uint8_t)(0xc0u+2u*arcade_game.{k});m[0x{a+1:x}u]=0x4cu;')
    for a,k in [(0x4e0a,'difficulty_index'),(0x4e38,'saved_player.difficulty_index'),(0x4e73,'difficulty_start')]:f.append(f'm[0x{a:x}u]=(uint8_t)(0x68u+arcade_game.{k});m[0x{a+1:x}u]=(uint8_t)((0x68u+arcade_game.{k})>>8);')
    f.append('}\nstatic void state_load(const uint8_t *m) {')
    for a,k,n in m:
     f.append(f'arcade_game.{k}=m[0x{a:x}u];' if n==1 else f'arcade_game.{k}=(uint16_t)((uint16_t)m[0x{a:x}u]|((uint16_t)m[0x{a+1:x}u]<<8));')
    for a,k in [(0x4c80,'queue.write_index'),(0x4c82,'queue.read_index')]:f.append(f'arcade_game.{k}=(uint8_t)((m[0x{a:x}u]-0xc0u)/2u);')
    for a,k in [(0x4e0a,'difficulty_index'),(0x4e38,'saved_player.difficulty_index'),(0x4e73,'difficulty_start')]:f.append(f'arcade_game.{k}=(uint8_t)(m[0x{a:x}u]-0x68u);')
    f.append('}')
    (directory/'attract_mapping.h').write_text('\n'.join(f)+'\n')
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
        executable = directory / ("attract-" + name)
        command = [compiler, "-std=c99", "-Wall", "-Wextra", "-Werror",
            "-pedantic", *extra, "-I", str(ROOT / "compiler/include"),
            "-I", str(HERE), "-I", str(directory),
            str(HERE / "test_attract.c"), "-o", str(executable)]
        print("BUILD", " ".join(command), flush=True)
        subprocess.run(command, check=True)
        result = subprocess.run([str(executable)], text=True, capture_output=True)
        print(result.stdout, end="", flush=True)
        print(result.stderr, end="", flush=True)
        result.check_returncode()
        metadata["runs"].append({"compiler": compiler, "flags": extra,
                                  "output": result.stdout})
    (directory / "attract-results.json").write_text(json.dumps(metadata, indent=2) + "\n")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--output-dir", type=Path, help="retain test-only source image and artifacts")
    parser.add_argument("--sanitize", action="store_true", help="also run Clang ASan/UBSan")
    args = parser.parse_args()
    if args.output_dir:
        run(args.output_dir.resolve(), args.sanitize)
    else:
        with tempfile.TemporaryDirectory(prefix="pacman-attract-") as temporary:
            run(Path(temporary), args.sanitize)


if __name__ == "__main__":
    main()
