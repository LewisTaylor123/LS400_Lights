# AGENTS.md

## Scope
These instructions apply to the entire `LS400_Lights` project directory.

## Source Of Truth
- Treat `SPECKIT.md` as the implementation source of truth for this project.
- Before making changes, review `SPECKIT.md` to align with current behavior and architecture.

## Required Maintenance
- After any project change, update `SPECKIT.md` in the same turn/session.
- This applies to:
  - Changes made by Codex.
  - Changes requested by the user and implemented by Codex.
  - User-made changes observed during collaboration.
- Do not finish a task response if `SPECKIT.md` is stale relative to code.
- Treat `SPECKIT.md` synchronization as a required deliverable, not optional documentation.

## What Must Be Updated In SPECKIT
When relevant, keep these sections accurate:
- Pin mappings
- Runtime behavior and mode logic
- HTTP routes / payloads
- Wi-Fi/AP settings
- Build/flash flow
- File structure and responsibilities
- Known constraints or caveats

## Documentation Consistency
- Keep `README.md` and `SPECKIT.md` consistent.
- `README.md` should stay operator-focused.
- `SPECKIT.md` should stay detailed and implementation-accurate.
- If behavior, endpoints, timing, configuration, or file responsibilities change, update `SPECKIT.md` in that same change.
