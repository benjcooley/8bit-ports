# Port checkpoints

Keep progress visible in this checkout. Use the directory for the original
machine and title, such as `arcade/<title>/` or `c64/<title>/`.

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
