# Port checkpoints

Keep progress visible in this checkout. Use the directory for the original
machine and title, such as `arcade/<title>/` or `c64/<title>/`.

## Quality of every port

Apply this standard to every contributor, including parallel translation
agents. Read the cc8b C and platform port skills in the tools checkout.

- Deliver readable, commented C. Recover each routine's purpose, use
  descriptive variable and function names, and organize related state into
  meaningful records, arrays and named constants. Keep decompiler output,
  generic numbered variables, address-based names and anonymous RAM offsets
  out of the port. Give actual hardware locations symbolic names and explain
  layout dependencies. Keep the address map in reference notes or comments.
- Follow the portable layout and example file prefix in
  `skills/cc8b-c/SKILL.md` in the tools checkout. Separate hot state, bulk
  RAM, constants and short-lived locals. Treat fast storage as optional.
  Test cold boot and warm restart with ordinary RAM.
- Use `<stdint.h>` and only the cc8b headers the core needs. Include
  `<stddef.h>` for an actual dependency such as `offsetof`. Leave host
  libraries and platform SDK headers in adapters or tests.
- Select device operations at build time. Keep keyboard and pad encoding,
  video layout, hardware sprite records and audio registers in the adapter.
  Model original device behavior explicitly wherever game logic observes it.
  Use custom setup for graphics, audio and interrupt configuration. Keep
  full coordinates, palette and sprite flags separate. Compare hits and
  misses with both default and replacement sprite bindings.
- Group hardware conditionals at the binding boundary. For optional sprite,
  scroll and voice outputs, include `<cc8b_hw_output.h>` after binding them.
  Missing outputs omit their arguments. Keep mutations, inputs, collisions
  and required memory effects independent of presentation calls.
- Select the smallest supported hardware pitch with a constant request
  such as `#define TILE_STRIDE EB_HW_TILE_STRIDE(40u)`. Keep source RAM,
  row templates and loop bounds at their original width. Test row padding.
- Preserve ordered sound commands, voice gate edges and repeated cues.
  Keep speech timing in the core and sample playback in the adapter. Check
  the event sequence separately from rendered audio and mixer timing.
- Compute a tile offset once. Use `EB_HW_TILE_OFFSET(x, y, stride)` for
  row-major byte coordinates or a pure helper for a rotated or split map.
  Reuse the saved cell for tile and color access and advance it in loops.
  For repeated tile accesses, reuse `EB_HW_TILE_ADDR(cell)` with
  `EB_HW_TILE_READ_AT` and `EB_HW_TILE_WRITE_AT`. Check generated arithmetic
  and the exact order of device transactions.
- Follow the replay procedure in `skills/cc8b-c/references/verification.md`.
  Record original-instruction checks separately from compiler comparisons.
  Count snapshots as well as ticks and disclose injected state and exclusions.
- Build the shared core with cc8b. For supported source CPUs, compare each
  translated routine with its original assembly on matching inputs. Verify
  state changes, observable writes and timing. Compare code bytes, instruction
  counts and cycles, accounting for shared helpers once and listing data and
  platform adapters separately. Investigate significant gaps.
- Review the C independently of the listing before merging. Document
  unresolved meanings, missing builds and comparison gaps in `UNFINISHED.md`.
  A passing host test or a working screen alone is insufficient for release.

## Recording progress

- Every unfinished port checked into Git must have an **UNFINISHED.md** in
  its title directory. Include the last working behavior, what is missing,
  the next milestone and how to reproduce the checks. Link the file from
  the title README and list the port in the repository's progress table.
- Choose the timing and scope of each regular checkpoint based on the work.
  Run the relevant host and native checks.
  Update the marker with current results and make a scoped commit with the
  source, tests and documentation. A routine with a verified input domain
  or a complete transition with a replay is a useful checkpoint.
- For a new title, add an exception for that directory in `.gitignore`.
  Keep archives, original binaries, generated disassemblies, symbol maps,
  private test data and build outputs local. Inspect the exact staged paths.
  Leave other agents' work alone.
- For this project, publish tested checkpoints to `benjcooley/8bit-ports`
  on `main` when the user has authorized pushes. Check the destination and
  outgoing commits first. Coordinate any concurrent changes and use a
  normal push. Never force-push over another checkpoint.
- When the port is playable on its intended target and has passed its
  acceptance checks, document controls and limitations, update the progress
  table and remove the marker in the same commit.
