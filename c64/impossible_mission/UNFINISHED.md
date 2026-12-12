# Impossible Mission (C64) — Port Status (Work in Progress)

This is a logic-accurate, portable `cc8b` C99 port of Commodore 64 *Impossible Mission* (Epyx / Dennis Caswell, 1984), with platform-specific video (VIC-II/VERA/SDL), sprite hardware, SID audio, and ESS speech handled outside the core in adapters sharing `ports/c64/shared/` with the Ghostbusters port.

## Completed & Verified (6502 Differential + Native 6502 & Z80)
- `da8b` / `as8b` Commodore `.prg` round-trip support (committed on `cc8b` `main`).
- Core PRNG (`$82D6`), dual IRQ LFSRs (`$84EA`), 256-byte bit-reversal LUT (`$3939`), piece address math (`$82AB`), packed-BCD 6-hour game clock & time penalties (`$8398`/`$83C2`), 60 Hz logical tick (`$82F6`).
- Procedural underground complex generator (`$B2B3`), 9-card punchcard & 36-piece puzzle generator (`$B0C3`/`$B0E9`/`$B176`), furniture item distributor (`$B263`), V/H piece flips (`$7901`/`$7968`).
- Full mission init (`$7236` = `$B07E` robot types + `$B03B` lift reset + password/cards/puzzles/items).
- All 32 room layouts × both entry doors (`$A39C` + `$ABDB` + `$A68B` + `$A714`: platforms, walls, doors, agent entry sprites, robots, security orbs, lifts, furniture stamps, searchable furniture tables, Simon-Says music rooms `$11`/`$1B`), plus elevator shaft scrolling (`$744B..$786C`, `$855A..$85C7`), pocket-computer chrome, and live minimap (`$B68F`/`$B74C`).
- Exact 28-pose agent hitbox (`$8C46..$8CC2`) and Manhattan-distance orb-vs-robot room collision (`$94FA`).
- Shared C64 shims in `ports/c64/shared/`: `c64_vic.h`, `c64_sid.h`, `c64_ess.h`, `mos6502_ref.h`, `x16_sid_psg.s`, plus desktop adapter `host.c`.

## Remaining Work
- Agent physics, running, somersaulting, falling, death, corridor walking, lift riding, and furniture searching (`$8609..$8CC3`, `$95DA..$9C1B`, `$AC81..$AF07`).
- Robot patrolling/turning/plasma-firing AI (`$8ECA..$9289`) and bouncing security orb AI (`$92C1..$9482`).
- Pocket computer interactive UI & puzzle solver (`$3AC6..$3FA9`, `$73E4..$82AA`), room computer terminal (`$9D09..$A247`), and Simon-Says music rooms (`$A73D..$AA3F`).
- Elvin's control room, victory/game-over sequences, and high-score screen (`$71C0`, `$AA40..$ABD9`, `$B77C..$BEFF`).
- Commander X16 (`.prg` verified in `x16emu`) and native Commodore 64 rebuild adapters.
