"""Run Impossible Mission C64 logic checks on host compilers and native 6502/Z80."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile
import zipfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]

D64_SHA256 = "19a712b5fed02af5799c1bff06aedf1449ccd19d25375c717499bcdec608cc77"


def read_d64_chain(d64: bytes, track: int, sector: int) -> bytes:
    sectors_per_track = [0] + [21] * 17 + [19] * 7 + [18] * 6 + [17] * 5
    offsets = [0]
    off = 0
    for t in range(1, 36):
        offsets.append(off)
        off += sectors_per_track[t] * 256
    data = bytearray()
    seen = set()
    while track != 0 and (track, sector) not in seen:
        seen.add((track, sector))
        o = offsets[track] + sector * 256
        sec = d64[o : o + 256]
        nt, ns = sec[0], sec[1]
        data.extend(sec[2 : ns + 1] if nt == 0 else sec[2:256])
        track, sector = nt, ns
    return bytes(data)


def run_decrunch_stub(mem: bytearray, start_pc: int, stop_pc: int, io_mask: bool) -> None:
    pc = start_pc
    A = X = Y = 0
    SP = 0xFF
    C = Z = N = V = 0

    def set_zn(v: int) -> int:
        nonlocal Z, N
        v &= 0xFF
        Z = 1 if v == 0 else 0
        N = 1 if (v & 0x80) else 0
        return v

    def wr(a: int, v: int) -> None:
        a &= 0xFFFF
        v &= 0xFF
        if io_mask and 0xD000 <= a <= 0xDFFF and (mem[1] & 7) >= 5:
            return
        mem[a] = v

    def push(v: int) -> None:
        nonlocal SP
        mem[0x100 + SP] = v & 0xFF
        SP = (SP - 1) & 0xFF

    def pop() -> int:
        nonlocal SP
        SP = (SP + 1) & 0xFF
        return mem[0x100 + SP]

    while pc != stop_pc:
        op = mem[pc]
        pc = (pc + 1) & 0xFFFF
        if op in (0x78, 0x58):
            pass
        elif op == 0x18:
            C = 0
        elif op == 0x38:
            C = 1
        elif op == 0xA9:
            A = set_zn(mem[pc]); pc += 1
        elif op == 0xA2:
            X = set_zn(mem[pc]); pc += 1
        elif op == 0xA0:
            Y = set_zn(mem[pc]); pc += 1
        elif op == 0xA5:
            A = set_zn(mem[mem[pc]]); pc += 1
        elif op == 0xA4:
            Y = set_zn(mem[mem[pc]]); pc += 1
        elif op == 0xAD:
            a = mem[pc] | (mem[pc + 1] << 8); pc += 2; A = set_zn(mem[a])
        elif op == 0xBD:
            a = ((mem[pc] | (mem[pc + 1] << 8)) + X) & 0xFFFF; pc += 2; A = set_zn(mem[a])
        elif op == 0xB9:
            a = ((mem[pc] | (mem[pc + 1] << 8)) + Y) & 0xFFFF; pc += 2; A = set_zn(mem[a])
        elif op == 0xB1:
            zp = mem[pc]; pc += 1
            base = mem[zp] | (mem[(zp + 1) & 0xFF] << 8)
            A = set_zn(mem[(base + Y) & 0xFFFF])
        elif op == 0x85:
            wr(mem[pc], A); pc += 1
        elif op == 0x84:
            wr(mem[pc], Y); pc += 1
        elif op == 0x8D:
            a = mem[pc] | (mem[pc + 1] << 8); pc += 2; wr(a, A)
        elif op == 0x99:
            a = ((mem[pc] | (mem[pc + 1] << 8)) + Y) & 0xFFFF; pc += 2; wr(a, A)
        elif op == 0x9D:
            a = ((mem[pc] | (mem[pc + 1] << 8)) + X) & 0xFFFF; pc += 2; wr(a, A)
        elif op == 0xAA:
            X = set_zn(A)
        elif op == 0x8A:
            A = set_zn(X)
        elif op == 0xA8:
            Y = set_zn(A)
        elif op == 0x98:
            A = set_zn(Y)
        elif op == 0xE8:
            X = set_zn((X + 1) & 0xFF)
        elif op == 0xCA:
            X = set_zn((X - 1) & 0xFF)
        elif op == 0xC8:
            Y = set_zn((Y + 1) & 0xFF)
        elif op == 0x88:
            Y = set_zn((Y - 1) & 0xFF)
        elif op == 0xE6:
            zp = mem[pc]; pc += 1; wr(zp, set_zn((mem[zp] + 1) & 0xFF))
        elif op == 0xC6:
            zp = mem[pc]; pc += 1; wr(zp, set_zn((mem[zp] - 1) & 0xFF))
        elif op == 0xEE:
            a = mem[pc] | (mem[pc + 1] << 8); pc += 2; wr(a, set_zn((mem[a] + 1) & 0xFF))
        elif op == 0xCE:
            a = mem[pc] | (mem[pc + 1] << 8); pc += 2; wr(a, set_zn((mem[a] - 1) & 0xFF))
        elif op == 0x4E:
            a = mem[pc] | (mem[pc + 1] << 8); pc += 2
            v = mem[a]; C = v & 1; wr(a, set_zn(v >> 1))
        elif op == 0x0E:
            a = mem[pc] | (mem[pc + 1] << 8); pc += 2
            v = mem[a]; C = (v >> 7) & 1; wr(a, set_zn((v << 1) & 0xFF))
        elif op == 0x26:
            zp = mem[pc]; pc += 1
            v = mem[zp]; nc = (v >> 7) & 1; wr(zp, set_zn(((v << 1) | C) & 0xFF)); C = nc
        elif op == 0x29:
            A = set_zn(A & mem[pc]); pc += 1
        elif op == 0x24:
            v = mem[mem[pc]]; pc += 1; Z = 1 if (A & v) == 0 else 0; N = (v >> 7) & 1; V = (v >> 6) & 1
        elif op == 0x2C:
            v = mem[mem[pc] | (mem[pc + 1] << 8)]; pc += 2; Z = 1 if (A & v) == 0 else 0; N = (v >> 7) & 1; V = (v >> 6) & 1
        elif op == 0x69:
            s = A + mem[pc] + C; pc += 1; C = 1 if s > 255 else 0; A = set_zn(s & 0xFF)
        elif op == 0x6D:
            a = mem[pc] | (mem[pc + 1] << 8); pc += 2
            s = A + mem[a] + C; C = 1 if s > 255 else 0; A = set_zn(s & 0xFF)
        elif op == 0x79:
            a = ((mem[pc] | (mem[pc + 1] << 8)) + Y) & 0xFFFF; pc += 2
            s = A + mem[a] + C; C = 1 if s > 255 else 0; A = set_zn(s & 0xFF)
        elif op == 0xE9:
            s = A - mem[pc] - (1 - C); pc += 1; C = 1 if s >= 0 else 0; A = set_zn(s & 0xFF)
        elif op == 0xE5:
            s = A - mem[mem[pc]] - (1 - C); pc += 1; C = 1 if s >= 0 else 0; A = set_zn(s & 0xFF)
        elif op == 0xC9:
            v = mem[pc]; pc += 1; C = 1 if A >= v else 0; set_zn((A - v) & 0xFF)
        elif op == 0xC0:
            v = mem[pc]; pc += 1; C = 1 if Y >= v else 0; set_zn((Y - v) & 0xFF)
        elif op == 0xE0:
            v = mem[pc]; pc += 1; C = 1 if X >= v else 0; set_zn((X - v) & 0xFF)
        elif op == 0xD0:
            rel = mem[pc]; pc += 1
            if not Z: pc = (pc + (rel - 256 if rel >= 128 else rel)) & 0xFFFF
        elif op == 0xF0:
            rel = mem[pc]; pc += 1
            if Z: pc = (pc + (rel - 256 if rel >= 128 else rel)) & 0xFFFF
        elif op == 0x90:
            rel = mem[pc]; pc += 1
            if not C: pc = (pc + (rel - 256 if rel >= 128 else rel)) & 0xFFFF
        elif op == 0xB0:
            rel = mem[pc]; pc += 1
            if C: pc = (pc + (rel - 256 if rel >= 128 else rel)) & 0xFFFF
        elif op == 0x10:
            rel = mem[pc]; pc += 1
            if not N: pc = (pc + (rel - 256 if rel >= 128 else rel)) & 0xFFFF
        elif op == 0x4C:
            pc = mem[pc] | (mem[pc + 1] << 8)
        elif op == 0x20:
            t = mem[pc] | (mem[pc + 1] << 8)
            ret = (pc + 1) & 0xFFFF
            push(ret >> 8); push(ret & 0xFF); pc = t
        elif op == 0x60:
            lo = pop(); hi = pop(); pc = (((hi << 8) | lo) + 1) & 0xFFFF
        else:
            raise RuntimeError(f"Unexpected decruncher opcode ${op:02X} at ${pc-1:04X}")


def extract_clean_image(path: Path) -> bytes:
    if path.suffix.lower() == ".zip":
        with zipfile.ZipFile(path) as zf:
            d64 = zf.read("Impossible Mission.d64")
    else:
        d64 = path.read_bytes()
    digest = hashlib.sha256(d64).hexdigest()
    if digest != D64_SHA256:
        raise ValueError(f"Unexpected D64 SHA-256: {digest}")

    main_prg = read_d64_chain(d64, 17, 0)
    # Stage 1: decrunch I.MISSION+5/REM into $0800..$DFB4 (stops at $1000).
    mem1 = bytearray(65536)
    load = main_prg[0] | (main_prg[1] << 8)
    mem1[load : load + len(main_prg) - 2] = main_prg[2:]
    mem1[0x00] = 0x2F
    mem1[0x01] = 0x37
    run_decrunch_stub(mem1, 0x080C, 0x1000, io_mask=True)

    # Remember intro exit ($0340): copy pages $22..$FF -> $0801..
    mem2 = bytearray(65536)
    src_hi, dst_hi = 0x22, 0x08
    while True:
        for x in range(256):
            mem2[((dst_hi << 8) + 1 + x) & 0xFFFF] = mem1[(src_hi << 8) + x]
        dst_hi = (dst_hi + 1) & 0xFF
        src_hi = (src_hi + 1) & 0xFF
        if src_hi == 0:
            break
    mem2[0x00] = 0x2F
    mem2[0x01] = 0x37

    # Stage 2: RLE decrunch $0801 -> full game image $0800..$FBFF (stops at $4168).
    run_decrunch_stub(mem2, 0x0801, 0x4168, io_mask=False)

    # Apply the $41DE copy ($C080..$CC7F -> $0880..$147F) to produce clean game RAM.
    for p in range(12):
        mem2[0x0880 + p * 256 : 0x0880 + (p + 1) * 256] = mem2[
            0xC080 + p * 256 : 0xC080 + (p + 1) * 256
        ]
    return bytes(mem2[0x0800:0xFC00])


def host(cc: str, temp: Path, test: str, data=None, trace=None) -> None:
    exe = temp / test
    subprocess.run(
        [
            cc,
            "-std=c99",
            "-O2",
            "-Wall",
            "-Wextra",
            "-Werror",
            "-I",
            str(ROOT / "compiler/include"),
            str(HERE / f"{test}.c"),
            "-o",
            str(exe),
        ],
        check=True,
    )
    subprocess.run([str(exe)] + ([str(trace)] if trace else []), input=data, check=True)


NATIVE_WRAPPER = """
static uint8_t im_irq_out[10];

void im_native_mission(uint8_t lo, uint8_t hi, uint8_t raster)
{
    im_state.rng_lo = lo;
    im_state.rng_hi = hi;
    im_generate_complex(raster);
    im_pick_password(raster);
    im_generate_cards(raster);
    im_generate_puzzles(raster);
    im_hide_items(raster);
}

uint8_t im_native_irq600(void)
{
    uint16_t frame;
    im_state.in_room = 0u;
    im_state.sfx_timer = 5u;
    im_state.sfx_stop_count = 0u;
    im_state.frame = 0u;
    im_state.tick_aux = 0u;
    im_state.clock_hour = 0x12u;
    im_state.clock_min = 0x59u;
    im_state.clock_sec = 0x55u;
    im_state.clock_frame = 0u;
    im_state.clock_paused = 0u;
    im_state.hours_elapsed = 0u;
    im_state.lfsr_a = 0x01u;
    im_state.lfsr_b = 0x01u;
    for (frame = 0u; frame < 600u; ++frame) {
        im_tick();
    }
    im_irq_out[0] = im_state.frame;
    im_irq_out[1] = im_state.tick_aux;
    im_irq_out[2] = im_state.clock_frame;
    im_irq_out[3] = im_state.clock_sec;
    im_irq_out[4] = im_state.clock_min;
    im_irq_out[5] = im_state.clock_hour;
    im_irq_out[6] = im_state.hours_elapsed;
    im_irq_out[7] = im_state.lfsr_a;
    im_irq_out[8] = im_state.lfsr_b;
    im_irq_out[9] = im_state.sfx_stop_count;
    return 0u;
}

uint8_t im_native_scroll_test(void)
{
    uint8_t step;
    uint16_t i;
    uint8_t *p = (uint8_t *)&im_state;
    uint8_t *end = p + sizeof(im_state);
    while (p != end) *p++ = 0u;
    im_state.corr_row[0] = 0xffu;
    im_state.corr_row[1] = 0xffu;
    im_state.bg1_color = 0x02u;
    im_state.bg2_color = 0x0au;
    for (i = 0u; i < 400u; ++i) im_pocket_screen[i] = im_pocket_screen_init[i];
    for (i = 0u; i < IM_SCREEN_BYTES; ++i) {
        im_screen[i] = 0x28u;
        im_color[i] = 0x09u;
    }
    im_state.rng_lo = 0x37u;
    im_state.rng_hi = 0x91u;
    im_generate_complex(0x25u);
    im_reset_pocket_digits();
    im_draw_elevator_screen(0x25u);
    im_draw_top_cap();
    im_draw_intro_backdrop(0x25u);
    im_draw_pocket_chrome();
    for (step = 0u; step < 40u; ++step) {
        im_scroll_shaft_up();
        im_draw_shaft_bottom_row(0x25u);
        im_shaft_step();
    }
    for (step = 0u; step < 36u; ++step) {
        if (im_state.shaft_step == 0u) {
            im_state.shaft_step = 5u;
            im_state.elev_y = (uint8_t)(im_state.elev_y - 1u);
        } else {
            im_state.shaft_step = (uint8_t)(im_state.shaft_step - 1u);
        }
        im_state.shaft_phase = (im_state.shaft_phase == 0u) ? 2u : (uint8_t)(im_state.shaft_phase - 1u);
        im_scroll_shaft_down_screen();
        im_scroll_shaft_down_color();
        im_draw_shaft_top_row(0x25u);
    }
    return 0u;
}
"""


def native(cc8b: Path, temp: Path, trace, flags) -> None:
    runner = temp / "native"
    subprocess.run(
        ["rustc", "--edition=2021", "-O", str(HERE / "native.rs"), "-o", str(runner)],
        check=True,
    )
    source = temp / "selftest.c"
    game = (HERE.parent / "impossible_mission_c64.c").read_text()
    fixture = (HERE / "test_c64.c").read_text()
    source.write_text(
        fixture.replace('#include "../impossible_mission_c64.c"', game) + NATIVE_WRAPPER
    )

    for target in ("6502", "z80"):
        binary = temp / f"{target}.bin"
        subprocess.run(
            [
                str(cc8b),
                *flags,
                "--target",
                target,
                "--whole-program",
                "--link",
                "--entry",
                "im_selftest",
                "--entry",
                "im_native_mission",
                "--entry",
                "im_native_irq600",
                "--entry",
                "im_native_scroll_test",
                str(source),
                "-o",
                str(binary),
            ],
            check=True,
        )
        layout = json.loads(binary.with_suffix(".json").read_text())
        data_file = binary.parent / layout["ram_initializer"]
        data_origin = layout.get("data_origin", layout["ram_origin"])
        test = layout["exports"]["im_selftest"]
        args = [
            str(runner),
            target,
            str(binary),
            str(data_file),
            str(layout["rom_origin"]),
            str(layout["ram_origin"]),
            str(layout["ram_bytes"]),
            str(data_origin),
            str(test["entry"]),
            str(test["im_selftest__result"]),
        ]
        if trace:
            labels = {}
            for line in binary.with_suffix(".lbl").read_text().splitlines():
                parts = line.split()
                if len(parts) == 3 and parts[0] == "al":
                    labels[parts[2]] = int(parts[1], 16)
            gen = layout["exports"]["im_native_mission"]
            irq = layout["exports"]["im_native_irq600"]
            scroll = layout["exports"]["im_native_scroll_test"]
            args.extend(
                [
                    str(trace),
                    str(gen["entry"]),
                    str(gen["im_native_mission__arg0"]),
                    str(gen["im_native_mission__arg1"]),
                    str(gen["im_native_mission__arg2"]),
                    str(irq["entry"]),
                    str(irq["im_native_irq600__result"]),
                    str(scroll["entry"]),
                    str(scroll["im_native_scroll_test__result"]),
                    str(labels[".im_map"]),
                    str(labels[".im_room_grid"]),
                    str(labels[".im_password"]),
                    str(labels[".im_cards"]),
                    str(labels[".im_pieces"]),
                    str(labels[".im_furniture"]),
                    str(labels[".im_irq_out"]),
                    str(labels[".im_screen"]),
                    str(labels[".im_color"]),
                ]
            )
        subprocess.run(args, check=True)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path, nargs="?", help="path to impossible_mission.zip or .d64")
    parser.add_argument("--cc", default="cc")
    parser.add_argument("--native", action="store_true", help="execute both linked targets")
    parser.add_argument("--cc8b", type=Path, default=ROOT / "compiler/target/release/cc8b")
    parser.add_argument("--unoptimized", action="store_true", help="use cc8b -O0 with --native")
    parser.add_argument("--debug-contracts", action="store_true", help="check cc8b assumptions")
    args = parser.parse_args()
    if not args.native and (args.unoptimized or args.debug_contracts):
        parser.error("--unoptimized and --debug-contracts require --native")
    with tempfile.TemporaryDirectory() as directory:
        temp = Path(directory)
        host(args.cc, temp, "test_c64")
        host(args.cc, temp, "test_hw")
        print(f"{args.cc} ROM-free self-test passed", flush=True)
        trace = temp / "im.trace" if args.native and args.image else None
        if args.image:
            clean = extract_clean_image(args.image)
            host(args.cc, temp, "test_rom", clean, trace)
        if args.native:
            flags = ["-O0"] if args.unoptimized else ["-O1"]
            if args.debug_contracts:
                flags.append("--debug-contracts")
            native(args.cc8b, temp, trace, flags)


if __name__ == "__main__":
    main()
