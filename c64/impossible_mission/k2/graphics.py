"""Extract C64 Impossible Mission graphics, hardware tilesets, Epyx/Elvin art, and ESS speech for K2."""
import re
import struct
import subprocess
import tempfile
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
GAME = HERE.parent
SHARED = GAME.parent / "shared"

# Wildbits K2 2 MiB SRAM layout:
#
# Window 0 (CPU $00..$07 == Video $00..$07, 512 KiB):
#   $000200..$00BFFF  Bank 0 (DBR=0): BOOT + DATA + RODATA + BSS (~23 KiB used, ~25 KiB free)
#   $010200..$01FFFF  Bank 1 (PBR=1): 65816 CODE (~49 KiB)
#   $020000..$032BFF  Banks 2-3: TinyVicky Bitmap 0 (Layer 0: black 20px top/bot matte + attract footer)
#   $033000..$0338BF  Bank 3: TinyVicky Tile Map 0 (Layer 1: 40x28 x 2B = 2,240 B, scroll_y = 4px)
#   $034000..$0363FF  Bank 3: 16 TinyVicky Hardware 24x24 Sprites (16 x 576 B, Depth 1)
#   $036800..$0369FF  Bank 3: Scratch C64 sprites ($F9..$FB electrocution, $36/$37 minimap/drag)
#   $038000..$03BFFF  16 KiB  VIC Bank 1 (sprites + charsets, chargen-patched)
#   $03C000..$03C02F    48 B  Minimap border tiles ($B563..$B592)
#   $03C100..$03C4E7  1000 B  1984 US Epyx title screen map
#   $03C500..$03C8E7  1000 B  1984 US Epyx title color map
#   $03C900..$03CCE7  1000 B  1984 Elvin Atombender victory screen map
#   $03CD00..$03D0E7  1000 B  1984 Elvin Atombender victory color map
#   $03D100..$03D13F    64 B  ESS speech phrase directory (8 x 8B: addr24, len24, pad16)
#   $03D200..$03D9FF   2 KiB  SID-to-SN76489 divider LUT (1024 x u16)
#   $040000..$07FFFF 256 KiB  Pre-rendered 7,875 Hz (31.5 kHz / 4) 8-bit ESS speech PCM (phrases 0..7)
#
# Window 1 (CPU $20..$25 == Video $08..$0D, 384 KiB): Pre-expanded TinyVicky 8x8 Hardware Tile Sets
#   Each 64 KiB bank holds 4 x 16 KiB sets (256 tiles x 64 B):
#     +$0000 Hi-Res Low (fg=0..3, pen 5), +$4000 Hi-Res High (fg=4..7, pen 6)
#     +$8000 MC Low     (fg=0..3, pen 5), +$C000 MC High     (fg=4..7, pen 6)
#   Upper banks use BG pens (1, 2, 3); Lower banks use BG pens (11, 12, 13).
#   $200000 (Video $080000): ELEV_CHR (Upper)
#   $210000 (Video $090000): ROOM_CHR_UPPER (Upper, tiles $00..$11 live-patched for Simon/search)
#   $220000 (Video $0A0000): ROOM_CHR_LOWER (Lower, attract hallway)
#   $230000 (Video $0B0000): POCKET_CHR_LOWER (Lower, tiles $8A..$F5 live-patched for minimap/puzzles)
#   $240000 (Video $0C0000): TITLE_CHR (Upper, 1984 US Epyx title)
#   $250000 (Video $0D0000): ELVIN_CHR (Upper, 1984 Elvin victory)
ADDR_VIC_BANK1 = 0x038000
ADDR_MINIMAP_BORDER = 0x03C000
ADDR_TITLE_SCR = 0x03C100
ADDR_TITLE_COL = 0x03C500
ADDR_ELVIN_SCR = 0x03C900
ADDR_ELVIN_COL = 0x03CD00
ADDR_ESS_DIR = 0x03D100
ADDR_SID_PSG_LUT = 0x03D200
ADDR_ESS_PCM_BASE = 0x040000
ESS_PCM_LIMIT = 0x080000

ADDR_TSET_ELEV = 0x200000
ADDR_TSET_ROOM_UP = 0x210000
ADDR_TSET_ROOM_LO = 0x220000
ADDR_TSET_POCKET_LO = 0x230000
ADDR_TSET_TITLE = 0x240000
ADDR_TSET_ELVIN = 0x250000


def load_c64_image(path: Path):
    """Load VIC Bank 1 ($4000..$7FFF), minimap border ($B563..$B592), and ESS ROM ($E000..$FBFF)."""
    if path.suffix.lower() == ".zip":
        with zipfile.ZipFile(path) as zf:
            names = [n for n in zf.namelist() if n.lower().endswith((".prg", ".bin"))]
            if not names:
                raise ValueError(f"No .prg or .bin inside {path}")
            raw = zf.read(names[0])
    else:
        raw = path.read_bytes()

    n = len(raw)
    if n == 65536:
        vic = bytearray(raw[0x4000:0x8000])
        border = bytes(raw[0xB563:0xB593])
        ess = bytes(raw[0xE000:0xFC00])
    elif n == 62466 and raw[0] == 0x00 and raw[1] == 0x08:
        base = 2
        vic = bytearray(raw[base + (0x4000 - 0x0800):base + (0x8000 - 0x0800)])
        border = bytes(raw[base + (0xB563 - 0x0800):base + (0xB593 - 0x0800)])
        ess = bytes(raw[base + (0xE000 - 0x0800):base + (0xFC00 - 0x0800)])
    elif n >= 62464:
        vic = bytearray(raw[(0x4000 - 0x0800):(0x8000 - 0x0800)])
        border = bytes(raw[(0xB563 - 0x0800):(0xB593 - 0x0800)])
        ess = bytes(raw[(0xE000 - 0x0800):(0xFC00 - 0x0800)])
    else:
        raise ValueError(f"Unsupported Impossible Mission image size ({n} bytes): {path}")

    patch_chargen_alnum(vic)
    return bytes(vic), border, ess


def _parse_c_bytes(header_text: str, name: str) -> bytes:
    m = re.search(rf"{name}\[[^\]]*\]\s*=\s*\{{(.*?)\}};", header_text, re.S)
    if not m:
        raise ValueError(f"Array {name} not found")
    body = re.sub(r"/\*.*?\*/", "", m.group(1), flags=re.S)
    body = re.sub(r"//[^\n]*", "", body)
    vals = [int(x.rstrip("uU"), 0) for x in re.findall(r"0x[0-9a-fA-F]+u?|\b\d+u?\b", body)]
    return bytes(vals)


def patch_chargen_alnum(vic_bank1: bytearray) -> None:
    """Mirror c64_chargen_patch_im_bank1() from ports/c64/shared/c64_chargen_alnum.h."""
    hdr = (SHARED / "c64_chargen_alnum.h").read_text()
    az = _parse_c_bytes(hdr, "c64_chargen_az")
    d09 = _parse_c_bytes(hdr, "c64_chargen_09")
    vic_bank1[0x0B88:0x0B88 + len(az)] = az
    vic_bank1[0x1B30:0x1B30 + len(az)] = az
    vic_bank1[0x0C58:0x0C58 + len(d09)] = d09
    vic_bank1[0x1C00:0x1C00 + len(d09)] = d09


def rle_decode(src: bytes, target_len: int) -> bytes:
    out = bytearray()
    i = 0
    n = len(src)
    while i < n:
        b = src[i]
        i += 1
        if b == 0:
            break
        if b & 0x80:
            cnt = b & 0x7F
            val = src[i]
            i += 1
            out.extend([val] * cnt)
        else:
            out.extend(src[i:i + b])
            i += b
    if len(out) < target_len:
        out.extend(b"\x00" * (target_len - len(out)))
    return bytes(out[:target_len])


def load_epyx_and_elvin():
    hdr = (GAME / "epyx_art.h").read_text()
    title_chr = rle_decode(_parse_c_bytes(hdr, "im_epyx_title_chr_rle"), 2048)
    title_scr = rle_decode(_parse_c_bytes(hdr, "im_epyx_title_scr_rle"), 1000)
    title_col = rle_decode(_parse_c_bytes(hdr, "im_epyx_title_col_rle"), 1000)
    elvin_chr = rle_decode(_parse_c_bytes(hdr, "im_elvin_win_chr_rle"), 2048)
    elvin_scr = rle_decode(_parse_c_bytes(hdr, "im_elvin_win_scr_rle"), 1000)
    elvin_col = rle_decode(_parse_c_bytes(hdr, "im_elvin_win_col_rle"), 1000)
    return title_chr, title_scr, title_col, elvin_chr, elvin_scr, elvin_col


def expand_charset_bank(chr_2k: bytes, bg0: int, bg1: int, bg2: int) -> bytes:
    """Expand a 2 KiB C64 charset into 64 KiB (4 x 16 KiB TinyVicky 8x8 linear tilesets)."""
    hr_lo = bytearray(16384)
    hr_hi = bytearray(16384)
    mc_lo = bytearray(16384)
    mc_hi = bytearray(16384)
    mc_pens_lo = (bg0, bg1, bg2, 5)
    mc_pens_hi = (bg0, bg1, bg2, 6)
    out_i = 0
    for b in chr_2k:
        for bit in range(7, -1, -1):
            on = (b >> bit) & 1
            hr_lo[out_i] = 5 if on else bg0
            hr_hi[out_i] = 6 if on else bg0
            out_i += 1
        out_i -= 8
        for shift in (6, 4, 2, 0):
            pair = (b >> shift) & 3
            plo = mc_pens_lo[pair]
            phi = mc_pens_hi[pair]
            mc_lo[out_i] = plo
            mc_lo[out_i + 1] = plo
            mc_hi[out_i] = phi
            mc_hi[out_i + 1] = phi
            out_i += 2
    return bytes(hr_lo) + bytes(hr_hi) + bytes(mc_lo) + bytes(mc_hi)


def build_sid_to_psg_lut() -> bytes:
    """1024-entry u16 table mapping (sid_step >> 6) -> SN76489 10-bit divider (3.5795 MHz / 32)."""
    out = bytearray()
    for idx in range(1024):
        step = idx * 64 + 32
        div = int(round(1834993.0 / step))
        div = max(1, min(1023, div))
        out.extend(struct.pack("<H", div))
    return bytes(out)


def render_ess_phrases(ess_rom: bytes) -> tuple[bytes, bytes]:
    """Synthesize all 8 ESS speech phrases at exact 7,875 Hz (31.5 kHz / 4) for K2 delta-sigma PDM."""
    helper_c = r"""
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "c64_ess.h"

int main(int argc, char **argv) {
    uint8_t rom[0x1c00];
    FILE *f;
    c64_ess_t ess;
    int phrase;
    if (argc < 3) return 1;
    f = fopen(argv[1], "rb");
    if (!f || fread(rom, 1, sizeof(rom), f) != sizeof(rom)) return 1;
    fclose(f);
    f = fopen(argv[2], "wb");
    if (!f) return 1;
    for (phrase = 0; phrase < 8; ++phrase) {
        static int8_t raw[65536];
        unsigned n = 0;
        uint32_t out_n = 0;
        int peak = 1;
        c64_ess_start(&ess, C64_ESS_FMT_IM, rom, 0xe000u, (uint16_t)sizeof(rom), 0xe000u, (uint8_t)phrase);
        while (ess.active && n < 65536u) {
            int8_t s = c64_ess_step(&ess);
            int a = (s < 0) ? -s : s;
            if (a > peak) peak = a;
            raw[n++] = s;
        }
        while (n > 16u && raw[n - 1u] == 0) --n;
        /* Resample 10,126 Hz -> exact 7,875 Hz (31,500 Hz K2 scanline clock / 4). */
        out_n = (uint32_t)(((uint64_t)n * 7875u) / 10126u);
        fwrite(&out_n, 4, 1, f);
        for (uint32_t i = 0; i < out_n; ++i) {
            uint64_t pos256 = ((uint64_t)i * 10126u * 256u) / 7875u;
            unsigned idx = (unsigned)(pos256 >> 8);
            int frac = (int)(pos256 & 255u);
            int s0 = (idx < n) ? raw[idx] : 0;
            int s1 = (idx + 1u < n) ? raw[idx + 1u] : s0;
            int interp = s0 + (((s1 - s0) * frac) >> 8);
            /* Normalize peak to ~112 for crisp, clean 1-bit delta-sigma PDM without clipping. */
            int norm = (interp * 112) / peak;
            if (norm > 120) norm = 120;
            if (norm < -120) norm = -120;
            uint8_t u = (uint8_t)(norm + 128);
            fwrite(&u, 1, 1, f);
        }
    }
    fclose(f);
    return 0;
}
"""
    with tempfile.TemporaryDirectory() as td:
        td_path = Path(td)
        rom_p = td_path / "ess.bin"
        out_p = td_path / "phrases.bin"
        src_p = td_path / "gen_ess.c"
        exe_p = td_path / "gen_ess"
        rom_p.write_bytes(ess_rom)
        src_p.write_text(helper_c)
        subprocess.run(["cc", "-std=c99", "-O2", "-I", str(SHARED), str(src_p), "-o", str(exe_p)], check=True)
        subprocess.run([str(exe_p), str(rom_p), str(out_p)], check=True)
        blob = out_p.read_bytes()

    directory = bytearray()
    pcm_all = bytearray()
    pos = 0
    for phrase in range(8):
        (length,) = struct.unpack_from("<I", blob, pos)
        pos += 4
        samples = blob[pos:pos + length]
        pos += length
        addr = ADDR_ESS_PCM_BASE + len(pcm_all)
        if addr + len(samples) > ESS_PCM_LIMIT:
            raise ValueError(f"ESS phrase {phrase} overflows 256 KiB window ($040000..$07FFFF)")
        directory.extend(addr.to_bytes(3, "little"))
        directory.extend(len(samples).to_bytes(3, "little"))
        directory.extend(b"\x00\x00")
        pcm_all.extend(samples)
    return bytes(directory), bytes(pcm_all)


def segments(image_path: Path):
    """Build all K2 Window-0 and Window-1 SRAM PGZ segments."""
    vic, border, ess_rom = load_c64_image(image_path)
    title_chr, title_scr, title_col, elvin_chr, elvin_scr, elvin_col = load_epyx_and_elvin()
    sid_lut = build_sid_to_psg_lut()
    ess_dir, ess_pcm = render_ess_phrases(ess_rom)

    elev_chr = vic[0x0800:0x1000]
    room_chr = vic[0x1000:0x1800]
    pocket_chr = bytearray(vic[0x1800:0x2000])
    # Zero dynamic minimap/puzzle window tiles ($8A..$EF) so VRAM starts matching k2_pocket_prev=0.
    pocket_chr[0x0450:0x0780] = bytes(0x0330)
    pocket_chr[0x0780:0x0780 + len(border)] = border

    return [
        (ADDR_VIC_BANK1, vic),
        (ADDR_MINIMAP_BORDER, border),
        (ADDR_TITLE_SCR, title_scr),
        (ADDR_TITLE_COL, title_col),
        (ADDR_ELVIN_SCR, elvin_scr),
        (ADDR_ELVIN_COL, elvin_col),
        (ADDR_ESS_DIR, ess_dir),
        (ADDR_SID_PSG_LUT, sid_lut),
        (ADDR_ESS_PCM_BASE, ess_pcm),
        (ADDR_TSET_ELEV, expand_charset_bank(elev_chr, 1, 2, 3)),
        (ADDR_TSET_ROOM_UP, expand_charset_bank(room_chr, 1, 2, 3)),
        (ADDR_TSET_ROOM_LO, expand_charset_bank(room_chr, 11, 12, 13)),
        (ADDR_TSET_POCKET_LO, expand_charset_bank(bytes(pocket_chr), 11, 12, 13)),
        (ADDR_TSET_TITLE, expand_charset_bank(title_chr, 1, 2, 3)),
        (ADDR_TSET_ELVIN, expand_charset_bank(elvin_chr, 1, 2, 3)),
    ]
