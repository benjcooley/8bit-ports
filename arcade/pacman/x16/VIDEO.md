# Native VERA presentation

`video.s` presents the ROM-translated game's original video RAM and staged
sprites. It calls no KERNAL routines, keeps CPU RAM bank 1 selected, and uses
neither a CPU framebuffer nor resident graphics ROM data. The game remains
the same single C file.

`x16_video_init` initializes VERA after the loader uploads the generated asset
files. `x16_video_present` updates changed tiles and twelve hardware sprites
(six original slots, each with its original vertical wrap copy). Both entries
expect binary arithmetic mode and may clobber A/X/Y. The build supplies
`x16_layout.inc`, whose `ARCADE_FLIP_SCREEN` is the absolute native state
address. ZP `$56–$65` and work RAM `$0400–$043F` are reserved for video; current
implementation uses ZP through `$5F` and work RAM through `$0408`.

Run `python3 ports/arcade/pacman/x16/convert_assets.py OUTPUT_DIRECTORY` to
produce these KERNAL load files. Their two-byte headers hold the low sixteen
bits of the VRAM load address; the loader selects the appropriate VRAM bank.

| VRAM range | Contents |
| --- | --- |
| `$00000–$07FFF` | `X16TILES.BIN`: normal and opaque 4bpp tile variants |
| `$08000–$13FFF` | `X16SPR.BIN`: sprite palette/transparency variants |
| `$14000–$14FFF` | Layer 0 map: maze and playfield |
| `$15000–$15FFF` | Layer 1 map: opaque top/bottom HUD rows |
| `$16000–$167FF` | Interleaved original tile/color shadow for dirty tracking |
| `$1FA00–$1FBFF` | `X16PAL.BIN`: converted original color lookup palettes |
| `$1FC00–$1FFFF` | Hardware sprite attributes |

The converter also writes `X16ART.BIN` for single-PRG packaging. Its `$A000`
load header precedes 8,192 bytes of the original pixels in row-major 2bpp
format: 4 KiB of tiles, then 4 KiB of sprites. This is a CPU RAM input, so it
is separate from the VRAM files in `video_assets.json`.

`unpack_video.s` supplies `x16_expand_graphics` in the `BOOTSTRAP` segment.
With IRQs disabled, binary arithmetic and RAM bank 3 selected, it reads the
compact art from `$A000–$BFFF` and produces exactly the existing 80 KiB of
VERA tile/sprite variants. It uses only boot scratch ZP `$60–$64`; it preserves
the bank selection, source bytes and loader RAM. The routine and its lookup
tables total 247 bytes and take about 2.13 million cycles (0.267 seconds at
8 MHz). No additional graphics work runs during gameplay. The palette is
loaded separately as before.

The original 224×288 field is enlarged by VERA, with `DC_HSCALE` and
`DC_VSCALE` both set to 77: a uniform `128/77` (about 1.662×) scale. Every
source row and column remains visible, occupying 373×479 physical pixels.
The display window is `(132,0)` through `(508,480)`, with exclusive endpoints;
`HSTART/HSTOP=33/127` and `VSTART/VSTOP=0/240`. VERA's four-pixel horizontal
and two-pixel vertical window granularity leaves the field within 1.5 pixels
of horizontal center and half a pixel of vertical center. The three extra
pixels on the right and one at the bottom are black. Scaling is initialized
once and adds no per-frame CPU work or extra artwork.

The window clips the left sprite boundary. An opaque black guard column in
layer 1 clips sprites at source x224, so the window's rounding margin cannot
reveal pixels beyond the right edge. Layer 1 also covers the top and bottom
sixteen source pixels with opaque background tiles, matching the arcade
sprite clipping boundary. Cocktail mode flips background addressing
and tile pixels; staged sprite coordinates already contain the game's own
transformation. Sprite slot priority, both flip bits, first-two-slot one-pixel
correction, palette transparency and the 256-pixel vertical wrap match the
existing desktop renderer.

The arcade has 32 four-color lookup palettes. Each VERA palette bank holds two
groups, and duplicated art chooses its group. Two further sprite variants
turn source pixel 2 or 3 into hardware-transparent pixels where the original
lookup PROM maps that pixel to black. This matters when sprites overlap.
RGB resistor-ladder values are rounded to VERA's nearest four-bit channel;
the source art and palette remain unchanged in the C file.

An unchanged frame scans 1,024 contiguous tile/color entries against the VRAM
shadow and writes only the 96 sprite bytes. The assembled test measures about
28,000 CPU cycles per present. A changed visible tile adds two shadow writes
and two tilemap writes. Scene transitions and cocktail changes redraw the
whole map and cost more; this adapter does not itself schedule game frames.

The implementation follows the [official VERA reference](https://github.com/X16Community/x16-docs/blob/master/X16%20Reference%20-%2009%20-%20VERA%20Programmer%27s%20Reference.md).

## Verification

`test_video.py` requires ca65/ld65, a C compiler, and `py65==1.2.0` (install in
a virtual environment). Run it with that environment's Python interpreter.
It assembles and executes the actual adapter against a VERA register model,
then compares every output pixel with the unchanged `host.c` renderer at
VERA's color precision. Tests cover all original art pixels and palettes,
dirty updates across source pages, cocktail mode, sprite overlap and flips,
all display edges, wrapping, scale/centering without cropped source pixels,
black rounding margins, memory reservations, asset placement and the
stable-frame CPU budget. Emulator screenshots provide the separate hardware
integration check; the adapter tests do not claim to model VERA scan timing.

`test_unpack_video.py` separately executes the actual bootstrap assembly,
checks all 81,920 uploaded bytes against the existing expanded asset files,
exercises every possible packed input byte in every variant, and verifies
the bank/source/loader-memory contract and startup cycle bound.
