# Handoff brief — Antigravity swarm: PandaCo LZMA Windows hardening

Prepared by PandaBot, 30 Dec 2026, for Benjamin's approval before dispatch.
Executor: Antigravity on PandaDesk-V3 (Windows). Planner/reviewer: PandaBot.
Repo: https://github.com/acehercules1196/PandaCo-LZMA — clone fresh, work on
a branch, **nothing pushed, published or released without Benjamin's word**.

## Why

The pandaco CLI is verified on Linux and compiles clean under MSVC, but its
real-world Windows use has gaps a Linux VM cannot test. Ace's live runs
(30 Dec 2026) exposed two; a third is suspected. A swarm fits: the work
splits into independent lanes that can run in parallel.

## Lane 1 — Wildcard expansion (the headline bug)

PowerShell and cmd.exe pass patterns like `*.txt` to programs literally;
unlike a Linux shell they do not expand them. `src/pandaco.c` has no glob
handling, so `pandaco *.txt` fails to open the literal name.

- On `_WIN32`, expand each file argument containing `*` or `?` via
  FindFirstFile/FindNextFile, preserving the argument's directory prefix.
- No matches: pass the argument through unchanged so the error names it.
- Sort matches by name for deterministic output; skip directories.
- Do not change POSIX behaviour (the shell already expanded there).

## Lane 2 — Banner streak fix + verification

PandaBot's local commit 25ba8bf makes `pandaco_print_logo` reset SGR
attributes before every newline, fixing the sideways colour streaks Ace
saw (background-colour-erase in Windows Terminal/conhost). Benjamin chose
not to push it first, so apply the change from the copy of
`src/logo_ascii.h` supplied alongside this brief (it is the only change
in that file), then:

- Build, run `pandaco` bare in Windows Terminal AND in
  PowerShell 7 AND in legacy PowerShell 5.1 conhost; screenshot each.
- Pass condition: no horizontal streaks, colours correct, codepage
  restored on exit (run `chcp` before/after in 5.1).

## Lane 3 — Cmdlet reality pass

Use the CLI the way a person would, not the test script:

- From PATH (copy pandaco.exe into a PATH dir; invoke as plain `pandaco`).
- Paths with spaces; files in another directory; `-d` on a file without
  the .lzma suffix; `--json` output into a pipe; `-` stdin/stdout in
  PowerShell (note: PowerShell pipelines are object/text based — report
  what actually happens with binary stdin rather than forcing it).
- No-clobber refusal on an existing output: is the message clear enough
  at the point of failure? Report verbatim; do not change the behaviour.

## Lane 4 — Build hygiene

- MSVC Release build from a clean clone using only the documented steps
  (fetch-sdk.ps1 path included — it is untested on Windows; fix or report
  every rough edge verbatim).
- Confirm strict C11 holds under MSVC (`/std:c11`), zero warnings.

## Evidence and guardrails (per the Muse–Antigravity routine)

- One evidence file per lane under `docs/handoffs/evidence/` in the local
  clone: commands run, verbatim output, screenshots for Lane 2.
- No commits to main, no pushes, no releases, no issue comments — the
  swarm reports; PandaBot reviews; Benjamin decides.
- Quota rule stands: if effective remaining (Gemini % + 0.25 × other %)
  hits 15 or below, stop and hand back to Muse.
