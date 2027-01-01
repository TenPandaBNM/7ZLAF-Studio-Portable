# Handoff: Persist Standing `/swarm` Cross-Pool Model-Spreading & Roster Reporting Rule

- Date/time (Europe/London): 2026-12-30 18:35 GMT
- Antigravity chat / model actually used: Conversation `62da0733-bd9d-4b4a-aeb5-a02b8ff3d375` — Planning phase: Gemini Carbon (Medium); Execution phase: Antigravity Plan/Execute execution model
- Swarm roster & models (required when /swarm was used — list every member, including coordinator, workstreams, and verifier/monitor, with exact model): N/A — standalone chat (no `/swarm` run in this conversation; active `b2` swarm in separate chat left untouched per instruction)
- Brief / issue: Standing instruction from Benjamin via PandaBot (30 Dec 2026) — spread future `/swarm` members across both the Gemini and Other-models pools (respecting the ~4× faster per-task drain on the Other pool) instead of putting every member on Gemini Helium, and record every swarm member + exact model in each handover; do not restart or re-staff the currently running `b2` swarm.
- Branch and exact commit SHA (or "uncommitted"): `master` @ `f2a4543e4e3b7e822e89c8c2a705b8f18faacda9` (**uncommitted** working-tree doc/rule edits)
- App version shown in evidence: N/A (doc/rule-only change; no app builds, tests, or UI runs)

## Quota snapshot (see §6)
- Gemini models — 5-hour limit: `unknown` remaining, resets `unknown`
- Gemini models — weekly limit: `unknown` remaining, resets `unknown`
- Other/third-party models — 5-hour limit: `unknown` remaining, resets `unknown`
- Other/third-party models — weekly limit: `unknown` remaining, resets `unknown`
- 5-hour effective remaining: `unknown` (Gemini 5h % + 0.25 × Other 5h %)
- Weekly effective remaining: `unknown` (Gemini weekly % + 0.25 × Other weekly %)
- Binding effective remaining: `unknown` (which window binds: `unknown`)
  *(All four raw windows recorded as `unknown` — never invented, and never treated as plenty.)*
- Read at: `2026-12-30T18:35:39Z`, via: `unknown` + evidence: `swarm{action:"models"}` is disallowed outside an active `/swarm` session by tool contract (and would conflict with the instruction not to touch or inspect the running `b2` swarm); Antigravity's four usage bars live in the Electron desktop UI (**Settings > Models & Usage**), which this standalone doc/rule chat cannot read directly. No coding work was started.

## What was done
- Read `AGENTS.md`, `docs/AI_RULES.md`, `.agents/rules/muse-handoff.md`, `docs/muse-antigravity-routine.md`, `C:\Users\TenPa\.gemini\config\rules\7zlaf-muse-handoff.md`, and recent handoff records at job start.
- Verified none of the three target repo rule/spec files changed since `18:23:47` (no concurrent edit conflict with the active `b2` swarm).
- Persisted Benjamin's standing `/swarm` cross-pool model-spreading and per-member roster reporting instruction across all three repo rule/spec files:
  1. `F:\7ZLAF-Studio-Portable\AGENTS.md`: added `### Standing /swarm Model-Pool Spreading` under `## Muse ↔ Antigravity Handoff Routine`.
  2. `F:\7ZLAF-Studio-Portable\.agents\rules\muse-handoff.md`: added `## Swarm model-pool spread (standing rule for /swarm)` and required `/swarm` handoffs to list every swarm member and its exact model under `## Before finishing any job`.
  3. `F:\7ZLAF-Studio-Portable\docs\muse-antigravity-routine.md`: added a `/swarm` roster & cross-pool balance checklist item in **§4 Review (Muse side)**, added the `- Swarm roster & models` template field in **§5 Handoff contract**, and added `### Swarm model-pool spreading (standing instruction, 30 Dec 2026)` in **§6 Low-quota handoff to Muse**.
- Left the currently running `b2` swarm untouched (no `swarm` tool calls, no edits to C++/Slint/CMake/Android/build/test files, no Git index changes).
- Left `C:\Users\TenPa\.gemini\config\rules\7zlaf-muse-handoff.md` untouched (it already instructs every 7ZLAF chat to read the three repo files above first).
- Left all modified/created files uncommitted per §5/§7.

## Files changed (exact paths)
Modified (uncommitted):
- `F:\7ZLAF-Studio-Portable\AGENTS.md`
- `F:\7ZLAF-Studio-Portable\.agents\rules\muse-handoff.md`
- `F:\7ZLAF-Studio-Portable\docs\muse-antigravity-routine.md`

Created (uncommitted):
- `F:\7ZLAF-Studio-Portable\docs\handoffs\2026-12-30-swarm-model-spread-rule.md`

## Tests and builds run (command, result)
- `git diff AGENTS.md; Select-String -Path AGENTS.md, .agents\rules\muse-handoff.md, docs\muse-antigravity-routine.md, docs\handoffs\2026-12-30-swarm-model-spread-rule.md -Pattern "Swarm|spread|0\.25|Other"` — run right after writing this handoff to verify rule text presence across all four files (see chat response for result).
- No builds, tests, or `swarm` commands run (doc/rule-only update; active `b2` swarm untouched).

## Skipped / failed / not verified (honest list)
- Reading live quota percentages across all four windows: unavailable in this standalone non-swarm chat without calling `swarm` (prohibited outside `/swarm` and against the instruction not to interfere with the running `b2` swarm) or inspecting the Electron UI.
- Editing global pointer rule `C:\Users\TenPa\.gemini\config\rules\7zlaf-muse-handoff.md`: intentionally skipped per plan (already delegates to the three updated repo files and stays outside workspace edits).
- Builds, CTest, Slint UI tests, and Android checks: skipped (no code changed; active `b2` swarm owns the active working tree changes).
- `git status -sb` earlier emitted `warning: could not open directory 'ui-tests/.pytest_cache/': Permission denied` (pre-existing sandbox/ACL warning unrelated to this task).

## Screenshots / evidence (exact paths, version visible)
None (doc/rule-only change).

## Blockers and open questions
- None for this rule update. Note that the active `b2` swarm's staged and working-tree changes remain untouched in `F:\7ZLAF-Studio-Portable`.

## Exact next steps
1. Let the currently running `b2` swarm finish without restarting or re-staffing it.
2. For the next `/swarm` session (and all future `/swarm` sessions), assign members across both the Gemini pool and the Other-models pool (Claude Opus/Sonnet), balancing against the ~4× faster per-task drain on the Other pool (`effective remaining = Gemini % + 0.25 × Other %` per window).
3. In every future `/swarm` handoff, fill in `- Swarm roster & models` listing every member (coordinator, workstreams, verifier/monitor) and the exact model it ran on.

## What Muse / Benjamin should pick up
- Review the uncommitted edits in `AGENTS.md`, `.agents/rules/muse-handoff.md`, and `docs/muse-antigravity-routine.md`.
- Decide whether/when to commit the rule/routine files alongside the other uncommitted routine adoption files (keeping `docs/handoffs/*.md` uncommitted unless explicitly approved).

## Approval gate status (what is waiting on Benjamin)
Stopped at hard approval gate (§7). Nothing has been committed, staged, pushed, posted, closed, or published. Waiting on Benjamin for any commit/push decision.
