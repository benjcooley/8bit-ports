#!/usr/bin/env python3
"""Build the native Commander X16 port of Impossible Mission (IMPOSSIB.PRG).

Pipeline:
  1. Extract VIC Bank 1 ($4000..$7FFF) & minimap border tiles ($B563..$B592)
     from an unpacked C64 image (.prg/.bin) or original impossible_mission.zip.
  2. Emit HiRAM asset banks IMBANK2.BIN, IMBANK3.BIN, IMBANK4.BIN (with $A000 PRG header).
  3. Query cc8b itself for exact packed C struct field offsets -> x16_layout.inc.
  4. Compile impossible_mission_c64.c with cc8b --target 6502 --whole-program --outline.
  5. Assemble im_core.s, startup.s, video.s, audio.s with ca65 and link with ld65
     into IMPOSSIB.PRG + IMRODATA.BIN (with $A000 PRG header prepended).
"""
from __future__ import annotations

import argparse
from pathlib import Path
import re
import struct
import subprocess
import sys

HERE = Path(__file__).resolve().parent
IM_DIR = HERE.parent
ROOT = HERE.parents[3]
CC8B = ROOT / "compiler/target/release/cc8b"

# C64 Colodore RGB palette -> VERA 12-bit RGB (little-endian: GB, 0R)
COLODORE = [
    (0x00, 0x00, 0x00), (0xFF, 0xFF, 0xFF), (0x81, 0x33, 0x38), (0x75, 0xCE, 0xC8),
    (0x8E, 0x3C, 0x97), (0x56, 0xAC, 0x4D), (0x2E, 0x2C, 0x9B), (0xED, 0xF1, 0x71),
    (0x8E, 0x50, 0x29), (0x55, 0x38, 0x00), (0xC4, 0x6C, 0x71), (0x4A, 0x4A, 0x4A),
    (0x7B, 0x7B, 0x7B), (0xA9, 0xFF, 0x9F), (0x70, 0x6D, 0xEB), (0xB2, 0xB2, 0xB2),
]


def run(cmd: list[str], cwd: Path | None = None) -> str:
    res = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True)
    if res.returncode != 0:
        raise RuntimeError(f"{' '.join(cmd)} failed:\n{res.stdout}\n{res.stderr}")
    return res.stdout


def patch_chargen_alnum(mem: bytearray) -> None:
    """Apply $39B1..$39D4 C64 CHARGEN A-Z & 0-9 glyph copies from shared c64_chargen_alnum.h."""
    hdr = (IM_DIR.parent / "shared/c64_chargen_alnum.h").read_text()
    def parse_arr(name: str) -> bytes:
        m = re.search(rf"{name}\[[^\]]*\]\s*=\s*\{{(.*?)\}};", hdr, re.S)
        if not m:
            raise RuntimeError(f"Could not parse {name} from c64_chargen_alnum.h")
        return bytes(int(x, 16) for x in re.findall(r"0x([0-9a-fA-F]{2})u", m.group(1)))
    az = parse_arr("c64_chargen_az")
    dg = parse_arr("c64_chargen_09")
    mem[0x4B88:0x4B88 + len(az)] = az
    mem[0x5B30:0x5B30 + len(az)] = az
    mem[0x4C58:0x4C58 + len(dg)] = dg
    mem[0x5C00:0x5C00 + len(dg)] = dg


def load_c64_ram(src: Path) -> bytes:
    """Return a 65536-byte C64 RAM image from .prg/.bin or impossible_mission.zip."""
    if src.suffix.lower() == ".zip":
        sys.path.insert(0, str(IM_DIR / "tests"))
        import run as test_run  # type: ignore
        raw = test_run.extract_clean_image(src)
        mem = bytearray(65536)
        mem[0x0800:0x0800 + len(raw)] = raw
        patch_chargen_alnum(mem)
        return bytes(mem)
    data = src.read_bytes()
    mem = bytearray(65536)
    if len(data) == 65536:
        mem[:] = data
        patch_chargen_alnum(mem)
        return bytes(mem)
    if len(data) == 62466 and data[0] == 0x00 and data[1] == 0x08:
        mem[0x0800:0xFC00] = data[2:]
        patch_chargen_alnum(mem)
        return bytes(mem)
    if len(data) >= 62464:
        mem[0x0800:0xFC00] = data[:62464]
        patch_chargen_alnum(mem)
        return bytes(mem)
    raise ValueError(f"Unrecognized C64 image format: {src} ({len(data)} bytes)")


def write_prg(path: Path, load_addr: int, payload: bytes) -> None:
    path.write_bytes(struct.pack("<H", load_addr) + payload)


def build_asset_banks(mem: bytes, out_dir: Path) -> None:
    # Bank 2: elevator charset ($4800), room charset ($5000), pocket charset ($5800),
    # minimap border tiles ($B563..$B592), Colodore VERA RGB table ($B840).
    bank2 = bytearray(0x1860)
    bank2[0x0000:0x0800] = mem[0x4800:0x5000]
    bank2[0x0800:0x1000] = mem[0x5000:0x5800]
    bank2[0x1000:0x1800] = mem[0x5800:0x6000]
    bank2[0x1800:0x1830] = mem[0xB563:0xB593]
    for i, (r, g, b) in enumerate(COLODORE):
        gb = ((g >> 4) << 4) | (b >> 4)
        rr = (r >> 4)
        bank2[0x1840 + i * 2] = gb
        bank2[0x1840 + i * 2 + 1] = rr
    write_prg(out_dir / "IMBANK2.BIN", 0xA000, bytes(bank2))

    # Bank 3: VIC Bank 1 sprites $00..$7F ($4000..$5FFF), with sprite $36 ($0D80)
    # pre-populated with the 2x3 minimap cursor ($B716..$B725).
    bank3 = bytearray(mem[0x4000:0x6000])
    bank3[0x0D80:0x0DC0] = bytes(64)
    bank3[0x0D80] = 0xC0
    bank3[0x0D83] = 0xC0
    bank3[0x0D86] = 0xC0
    write_prg(out_dir / "IMBANK3.BIN", 0xA000, bytes(bank3))

    # Bank 4: VIC Bank 1 sprites $80..$FF ($6000..$7FFF)
    write_prg(out_dir / "IMBANK4.BIN", 0xA000, mem[0x6000:0x8000])

    # Bank 7: Verbatim C64 ESS speech ROM ($E000..$FBFF, 7,168 bytes)
    write_prg(out_dir / "IMBANK7.BIN", 0xA000, mem[0xE000:0xFC00])


def generate_layout_inc(source_text: str, out_dir: Path) -> None:
    """Ask cc8b itself for the exact packed struct offsets of im_state/im_sprites/im_input."""
    decl_end = source_text.find("static CC8B_HOT im_state_t im_state;")
    if decl_end < 0:
        raise RuntimeError("Could not find im_state declaration in impossible_mission_c64.c")

    state_fields = [
        ("IM_IN_ROOM", "in_room"),
        ("IM_LFSR_A", "lfsr_a"),
        ("IM_LFSR_B", "lfsr_b"),
        ("IM_FRAME", "frame"),
        ("IM_ELEV_DIR", "elev_dir"),
        ("IM_JUMP_STATE", "jump_state"),
        ("IM_ROBOT_LIST_END", "robot_list_end"),
        ("IM_TERMINAL_REQ", "terminal_req"),
        ("IM_ELEV_PITCH_A", "elev_pitch_a"),
        ("IM_ELEV_PITCH_B", "elev_pitch_b"),
        ("IM_ELEV_MOTOR_ON", "elev_motor_on"),
        ("IM_BG_COLOR", "bg_color"),
        ("IM_BG1_COLOR", "bg1_color"),
        ("IM_BG2_COLOR", "bg2_color"),
        ("IM_SPR_SHARED_COL", "spr_shared_col"),
        ("IM_SPR_MC2_COLOR", "spr_mc2_color"),
        ("IM_CHARSET_SEL", "charset_sel"),
        ("IM_POCKET_MODE", "pocket_mode"),
        ("IM_FOOTSTEP_SFX", "footstep_sfx"),
        ("IM_ROBOT_TURN_SFX", "robot_turn_sfx"),
        ("IM_ROBOT_PLASMA", "robot_plasma"),
        ("IM_SPEECH_REQ", "speech_req"),
        ("IM_TIMEOUT", "timeout"),
        ("IM_DEATH_TIMER", "death_timer"),
        ("IM_DEATH_VOL", "death_vol"),
        ("IM_ROOM_MODE", "room_mode"),
        ("IM_SEARCH_POPUP", "search_popup"),
        ("IM_SIMON_FREQ", "simon_freq"),
        ("IM_SFX_FREQ", "sfx_freq"),
        ("IM_SFX_TIMER", "sfx_timer"),
        ("IM_POCKET_UI", "pocket_ui"),
        ("IM_POCKET_DRAG", "pocket_drag"),
    ]
    spr_fields = [
        ("IM_SPR_X_LO", "x_lo"),
        ("IM_SPR_Y", "y"),
        ("IM_SPR_IMAGE", "image"),
        ("IM_SPR_COLOR", "color"),
        ("IM_SPR_X_MSB", "x_msb"),
        ("IM_SPR_ENABLED", "enabled"),
        ("IM_SPR_MC", "multicolor"),
        ("IM_SPR_EXPX", "expand_x"),
        ("IM_SPR_EXPY", "expand_y"),
        ("IM_SPR_FLIPX", "flip_x"),
    ]
    inp_fields = [
        ("IM_INPUT_JOY", "joy_mask"),
        ("IM_INPUT_OVERLAP", "overlap_mask"),
        ("IM_INPUT_RASTER", "raster"),
        ("IM_INPUT_TERM", "term_opt"),
    ]

    probe = [
        "#include <stddef.h>\n",
        source_text[:decl_end],
        "\n",
    ]
    entries: list[str] = []
    specs: list[tuple[str, str]] = []
    for sym, fld in state_fields:
        probe.append(f"uint16_t {sym}(void) {{ return (uint16_t)offsetof(im_state_t, {fld}); }}\n")
        entries.append(sym)
        specs.append((sym, "im_state"))
    for sym, fld in spr_fields:
        probe.append(f"uint16_t {sym}(void) {{ return (uint16_t)offsetof(im_sprites_t, {fld}); }}\n")
        entries.append(sym)
        specs.append((sym, "im_sprites"))
    for sym, fld in inp_fields:
        probe.append(f"uint16_t {sym}(void) {{ return (uint16_t)offsetof(im_input_t, {fld}); }}\n")
        entries.append(sym)
        specs.append((sym, "im_input"))

    probe_c = out_dir / "layout_probe.c"
    probe_s = out_dir / "layout_probe.s"
    probe_c.write_text("".join(probe))

    cmd = [str(CC8B), "--target", "6502", "--whole-program"]
    for e in entries:
        cmd.extend(["--entry", e])
    cmd.extend([str(probe_c), str(probe_s)])
    run(cmd)

    asm = probe_s.read_text()
    out_lines = [
        "; Auto-generated from cc8b packed C struct layout. Do not edit.\n",
        ".import im_state, im_sprites, im_input\n",
    ]
    for sym, base in specs:
        m = re.search(rf"^__eb_fn_{sym}:(.*?)^\s*rts\b", asm, re.M | re.S)
        if not m:
            raise RuntimeError(f"Could not find __eb_fn_{sym} in layout probe")
        body = m.group(1)
        lo = hi = 0
        last_a = 0
        for line in body.splitlines():
            ls = line.strip()
            ma = re.match(r"lda\s+#\$([0-9a-fA-F]+)|lda\s+#(\d+)", ls)
            if ma:
                last_a = int(ma.group(1), 16) if ma.group(1) else int(ma.group(2))
            if re.search(rf"sta\s+{sym}__result\+0\b", ls):
                lo = last_a
            elif re.search(rf"sta\s+{sym}__result\+1\b", ls):
                hi = last_a
        off = lo | (hi << 8)
        out_lines.append(f"{sym} = {base} + {off}\n")

    (out_dir / "x16_layout.inc").write_text("".join(out_lines))


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("assets", type=Path, help="Path to im_clean.prg, 64KB RAM dump, or impossible_mission.zip")
    ap.add_argument("-o", "--out", type=Path, default=ROOT / "build/impossible_mission-x16")
    args = ap.parse_args()

    out_dir = args.out.resolve()
    out_dir.mkdir(parents=True, exist_ok=True)

    source_path = IM_DIR / "impossible_mission_c64.c"
    source_text = source_path.read_text()

    print("1. Extracting C64 graphics into Commander X16 HiRAM banks...")
    mem = load_c64_ram(args.assets)
    build_asset_banks(mem, out_dir)

    print("2. Querying cc8b for packed struct field offsets...")
    generate_layout_inc(source_text, out_dir)

    print("3. Compiling impossible_mission_c64.c with cc8b (6502 --whole-program --outline)...")
    core_s = out_dir / "im_core.s"
    stats = run([
        str(CC8B), "--stats", "--target", "6502", "--whole-program", "--outline",
        "--entry", "im_boot", "--entry", "im_frame",
        str(source_path), str(core_s),
    ])
    print(stats.strip())
    # Place BSS, RODATA, & banked CODE overlays across Golden RAM, Bank 1, Bank 5, and Bank 6.
    s_txt = core_s.read_text()
    # Place im_term_color_bak (500 B) in GOLDEN_BSS ($0400..$05F3), keeping $0600+ free
    # for shared x16_sid_psg.s work RAM ($0600..$0609). im_bitrev stays in MAIN BSS.
    for sym in ("im_term_color_bak",):
        s_txt = re.sub(
            rf"^((?:__eb_obj_)?{sym}:\n\s+\.res\s+\d+)$",
            r'.segment "GOLDEN_BSS"\n\1\n.segment "BSS"',
            s_txt,
            flags=re.M,
        )
    for sym in (
        "im_furniture", "im_password",
        "im_room_furn", "im_room_grid", "im_room_order", "im_robots",
    ):
        s_txt = re.sub(
            rf"^((?:__eb_obj_)?{sym}:\n\s+\.res\s+\d+)$",
            r'.segment "HIRAM_BSS"\n\1\n.segment "BSS"',
            s_txt,
            flags=re.M,
        )
    for sym in ("im_cards", "im_pieces"):
        s_txt = re.sub(
            rf"^((?:__eb_obj_)?{sym}:\n\s+\.res\s+\d+)$",
            r'.segment "BANK5_BSS"\n\1\n.segment "BSS"',
            s_txt,
            flags=re.M,
        )
    # Keep tiny im_bit_mask (8B) in MAIN DATA so every bank can call im_spr_get_x/set_x safely.
    s_txt = re.sub(
        r"^(?P<hdr>__eb_obj_im_bit_mask:\n(?:\s+\.(?:byte|word).*\n)+)",
        r'.segment "DATA"\n\g<hdr>.segment "RODATA"\n',
        s_txt,
        flags=re.M,
    )
    # Move pure Bank-5 RODATA tables (im_cutout_* RLE + im_card_stamps 128B + intro border + pulse LUT)
    for sym in ("im_cutout_rows", "im_cutout_runs", "im_cutout_off", "im_card_stamps", "im_intro_shaft_border"):
        s_txt = re.sub(
            rf"^(?P<hdr>__eb_obj_{sym}:\n(?:\s+\.(?:byte|word).*\n)+)",
            r'.segment "BANK5_RODATA"\n\g<hdr>.segment "RODATA"\n',
            s_txt,
            flags=re.M,
        )
    s_txt = re.sub(
        r"^(?P<hdr>__eb_obj___im_minimap_cursor_tick_[A-Za-z0-9_]+:\n(?:\s+\.(?:byte|word).*\n)+)",
        r'.segment "BANK5_RODATA"\n\g<hdr>.segment "RODATA"\n',
        s_txt,
        flags=re.M,
    )
    # Move Bank-6 RODATA tables (pocket slot coords, ending strings, orb VM, terminal CRT, simon/shaft)
    for sym in (
        "im_slot_x", "im_slot_y", "im_piece_slot_col_off", "im_slot_color_off", "im_orb_vm",
        "im_term_screen_rle", "im_term_color_rle", "im_term_spr_xy",
        "im_term_spr_img", "im_term_row_idx", "im_term_text",
        "im_term_cursor_rows", "im_term_cursor_off", "im_term_msgs",
        "im_term_msg_ok", "im_term_msg_req",
        "im_simon_note_col", "im_simon_scale",
        "im_corridor_ceil_tiles", "im_corridor_door_tiles", "im_corridor_floor_tiles",
        "im_shaft_border_tile", "im_side_border", "im_side_full", "im_side_inner",
    ):
        s_txt = re.sub(
            rf"^(?P<hdr>__eb_obj_{sym}:\n(?:\s+\.(?:byte|word).*\n)+)",
            r'.segment "BANK6_RODATA"\n\g<hdr>.segment "RODATA"\n',
            s_txt,
            flags=re.M,
        )
    s_txt = re.sub(
        r"^(?P<hdr>(?:__eb_str_\d+|__eb_obj___c_string_\d+):\n(?:\s+\.(?:byte|word).*\n)+)",
        r'.segment "BANK6_RODATA"\n\g<hdr>.segment "RODATA"\n',
        s_txt,
        flags=re.M,
    )
    # Banked CODE overlays (Bank 5 = puzzle cards/combiner/flips, Bank 6 = pocket/ending/orb/terminal).
    # Bank-preserving trampolines save/restore $00 (RAM_BANK) on the hardware stack using $29 for A.
    bank5_tramp = {
        "im_generate_cards", "im_compose_puzzle_piece", "im_generate_puzzles",
        "im_simon_fill_board", "im_simon_light_cell", "im_search_box_io",
        "im_init_bitrev", "im_check_puzzle_solved", "im_pocket_combine_slots",
        "im_flip_piece_h", "im_flip_piece_v", "im_mul144", "im_minimap_cursor_tick",
        "im_draw_minimap", "im_draw_intro_backdrop",
    }
    bank5_all = bank5_tramp | {
        "im_apply_card_border", "im_apply_cutout_mask", "im_flip_buf_h", "im_flip_buf_v",
        "im_claim_pair", "im_pieces_overlap", "im_remove_found_piece",
    }
    bank6_tramp = {
        "im_pocket_step", "im_paint_piece_slot", "im_ending_step",
        "im_orb_ai_tick", "im_terminal_step", "im_terminal_close",
        "im_simon_step",
        "im_draw_shaft_side", "im_scroll_shaft_down_color",
    }
    bank6_all = bank6_tramp | {
        "im_pocket_open", "im_pocket_refresh_tray", "im_pocket_sync_frame",
        "im_pocket_draw_clock", "im_pocket_save_undo", "im_ending_draw_score",
        "im_end_puts",
        "im_terminal_open", "im_term_rle_decode",
        "im_term_draw_menu", "im_term_draw_cursor", "im_term_draw_banner",
        "im_term_draw_row24",
        "im_simon_open", "im_simon_close", "im_simon_start_note",
        "im_paint_shaft_row17", "im_write_shaft_run",
    }
    bank1_tramp = {"im_pocket_close", "im_terminal_exec"}
    lines = s_txt.splitlines(keepends=True)
    out_lines = []
    i = 0
    while i < len(lines):
        m = re.match(r"^__eb_fn_([A-Za-z0-9_]+):$", lines[i].strip())
        fn = m.group(1) if m else None
        if fn and (fn in bank5_all or fn in bank6_all or fn in bank1_tramp):
            j = i + 1
            while j < len(lines):
                st = lines[j].strip()
                if st.startswith(".segment ") or re.match(r"^__eb_fn_[A-Za-z0-9_]+:$", st) or re.match(r"^; [A-Za-z_][A-Za-z0-9_]*: \d+ frame bytes", st):
                    break
                j += 1
            body = "".join(lines[i:j])
            if fn in bank1_tramp:
                out_lines.append(f"__eb_fn_{fn}:\n")
                out_lines.append("    sta $29\n    lda $00\n    pha\n    lda #1\n    sta $00\n    lda $29\n")
                out_lines.append(f"    jsr __bank1_{fn}\n")
                out_lines.append("    sta $29\n    pla\n    sta $00\n    lda $29\n    rts\n")
                out_lines.append(body.replace(f"__eb_fn_{fn}:", f"__bank1_{fn}:", 1))
            else:
                bno = 5 if fn in bank5_all else 6
                seg = "BANK5_CODE" if bno == 5 else "BANK6_CODE"
                moved_rts = re.findall(r"^(__cc8b_finish_rts_\d+):$", body, flags=re.M)
                for rts_lbl in moved_rts:
                    body = re.sub(rf"(?<![A-Za-z0-9_]){rts_lbl}(?![A-Za-z0-9_])", f"__b{bno}_{rts_lbl}", body)
                need_local_rts = False
                for rts_lbl in set(re.findall(r"(?<![A-Za-z0-9_])__cc8b_finish_rts_\d+(?![A-Za-z0-9_])", body)):
                    body = re.sub(rf"(?<![A-Za-z0-9_]){rts_lbl}(?![A-Za-z0-9_])", f"__b{bno}_rts_{fn}", body)
                    need_local_rts = True
                if need_local_rts:
                    body = f"__b{bno}_rts_{fn}:\n    rts\n" + body
                if fn in bank5_tramp or fn in bank6_tramp:
                    out_lines.append(f"__eb_fn_{fn}:\n")
                    out_lines.append(f"    sta $29\n    lda $00\n    pha\n    lda #{bno}\n    sta $00\n    lda $29\n")
                    out_lines.append(f"    jsr __bank{bno}_{fn}\n")
                    out_lines.append("    sta $29\n    pla\n    sta $00\n    lda $29\n    rts\n")
                    body = body.replace(f"__eb_fn_{fn}:", f"__bank{bno}_{fn}:", 1)
                out_lines.append(f'.segment "{seg}"\n')
                out_lines.append(body)
                out_lines.append('.segment "CODE"\n')
                for rts_lbl in moved_rts:
                    out_lines.append(f"{rts_lbl}:\n    rts\n")
            i = j
        else:
            out_lines.append(lines[i])
            i += 1
    final_s = "".join(out_lines)
    # Verify zero unintended cross-bank HiRAM references across CODE/BANK5_CODE/BANK6_CODE.
    seg_of: dict[str, str] = {}
    cur_seg = "CODE"
    for ln in final_s.splitlines():
        st = ln.strip()
        ms = re.match(r'^\.segment\s+"([^"]+)"', st)
        if ms:
            cur_seg = ms.group(1)
            continue
        ml = re.match(r"^([A-Za-z_][A-Za-z0-9_]*):$", st)
        if ml:
            seg_of[ml.group(1)] = cur_seg
    hiram_bank = {
        "RODATA": 1, "HIRAM_BSS": 1,
        "BANK5_RODATA": 5, "BANK5_CODE": 5, "BANK5_BSS": 5,
        "BANK6_RODATA": 6, "BANK6_CODE": 6,
    }
    cur_seg = "CODE"
    cur_fn = ""
    xbank_errs: list[str] = []
    for ln in final_s.splitlines():
        st = ln.strip()
        ms = re.match(r'^\.segment\s+"([^"]+)"', st)
        if ms:
            cur_seg = ms.group(1)
            continue
        ml = re.match(r"^(__[A-Za-z0-9_]+):$", st)
        if ml:
            cur_fn = ml.group(1)
            continue
        if cur_seg not in ("CODE", "BANK5_CODE", "BANK6_CODE"):
            continue
        if cur_fn.startswith(("__eb_outline_", "__eb_suffix_")):
            continue
        my_bank = hiram_bank.get(cur_seg, 1)
        for ref in re.findall(r"\b(__eb_(?:obj|fn|str)_[A-Za-z0-9_]+)\b", st):
            rseg = seg_of.get(ref)
            if rseg in hiram_bank and hiram_bank[rseg] != my_bank:
                xbank_errs.append(f"{cur_seg}(B{my_bank}) {cur_fn} -> {ref} in {rseg}(B{hiram_bank[rseg]})")
    if xbank_errs:
        raise RuntimeError("Cross-bank HiRAM reference error(s):\n  " + "\n  ".join(sorted(set(xbank_errs))))
    core_s.write_text(final_s)

    print("4. Assembling with ca65...")
    objs = []
    for name, src in [
        ("im_core.o", core_s),
        ("startup.o", HERE / "startup.s"),
        ("video.o", HERE / "video.s"),
        ("audio.o", HERE / "audio.s"),
        ("ess_speech.o", HERE / "ess_speech.s"),
    ]:
        obj = out_dir / name
        run(["ca65", "--cpu", "65c02", "-I", str(out_dir), "-I", str(HERE), str(src), "-o", str(obj)])
        objs.append(str(obj))

    print("5. Linking IMPOSSIB.PRG + IMRODATA.BIN + IMBANK5.BIN + IMBANK6.BIN with ld65...")
    prg_path = out_dir / "IMPOSSIB.PRG"
    map_path = out_dir / "impossib.map"
    run(["ld65", "-C", str(HERE / "x16.cfg"), "-m", str(map_path), "-o", str(prg_path)] + objs, cwd=out_dir)

    # Prepend $A000 PRG header to HiRAM bank binaries so KERNAL LOAD places them at $A000
    rodata_raw = (out_dir / "IMRODATA.BIN").read_bytes()
    write_prg(out_dir / "IMRODATA.BIN", 0xA000, rodata_raw)
    bank5_raw = (out_dir / "IMBANK5.BIN").read_bytes()
    write_prg(out_dir / "IMBANK5.BIN", 0xA000, bank5_raw)
    bank6_raw = (out_dir / "IMBANK6.BIN").read_bytes()
    write_prg(out_dir / "IMBANK6.BIN", 0xA000, bank6_raw)

    print(
        f"Built {prg_path} ({prg_path.stat().st_size} bytes) + IMRODATA.BIN ({len(rodata_raw)} B) "
        f"+ IMBANK5.BIN ({len(bank5_raw)} B) + IMBANK6.BIN ({len(bank6_raw)} B)"
    )
    # Print segment summary from map file
    mtxt = map_path.read_text()
    seg = re.search(r"Segment list:.*?\n\n", mtxt, re.S)
    if seg:
        print(seg.group(0).strip())


if __name__ == "__main__":
    main()
