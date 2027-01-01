# Muse ↔ Antigravity Routine — 7ZLAF Studio Portable

Status: adopted as a working rule on 29 Dec 2026 at Benjamin's request.
Scheduling of the Muse-side routine is **not yet enabled** — cadence and
autonomy level are Benjamin's decision (see §9). Until then this document
is the binding handoff contract between Antigravity chats working on this
repository and Muse (PandaBot), and the spec for the routine once scheduled.

Canonical copy: `docs/muse-antigravity-routine.md` in
`F:\7ZLAF-Studio-Portable` on PandaDesk-V3. A Muse-side copy is kept with
the 7ZLAF goal documents. If the two ever differ, the repo copy wins and
Muse must flag the drift to Benjamin.

## 1. Roles

- **Benjamin** — owner. Final approval on everything in §7.
- **Muse / PandaBot** (Muse Spark today; Muse Wonder on a paid Muse plan)
  — planner and reviewer sitting *above* Antigravity. Writes briefs,
  reviews handoffs and diffs against the brief, the issue and the repo
  rules, builds/tests in its own workspace where possible, verifies CI,
  release assets, checksums and screenshots, drafts correction briefs and
  GitHub comments, and reports verdicts to Benjamin.
- **Antigravity** (all chats working on this repo, on PandaDesk-V3) —
  executor. Implements briefs in `F:\7ZLAF-Studio-Portable`, runs the
  Windows/Android toolchains that live on that machine, captures
  screenshots and evidence, and hands work back through the handoff
  contract in §5 — never only through chat prose.

Wonder is not installed inside Antigravity and a Muse subscription does
not transfer tokens or an API key into Antigravity. This routine is the
integration: Antigravity produces evidence Muse can pull; Muse reviews
and feeds back briefs.

## 2. Rules every Antigravity chat follows

Binding rule files (all cumulative; most specific wins on conflict, and
any conflict must be reported, not silently resolved):

1. Repo `AGENTS.md` — always active in this workspace.
2. Repo `.agents/rules/muse-handoff.md` — `trigger: always_on`, the short
   binding version of this contract for every chat in this workspace.
3. Global modular rule
   `%USERPROFILE%\.gemini\config\rules\7zlaf-muse-handoff.md` —
   `trigger: model_decision`, scoped to 7ZLAF Studio Portable work, so the
   contract follows Benjamin across Antigravity chats and surfaces without
   polluting unrelated projects.
4. Repo `docs/AI_RULES.md` — existing project rules (packaging, audio,
   encoder labels, verification/disclosure). This routine does not
   override them.

At the start of any job on this repo, an Antigravity chat must read
`AGENTS.md`, `docs/AI_RULES.md`, `.agents/rules/muse-handoff.md` and this
document before editing anything. If a rule file is missing or unreadable,
say so in the handoff instead of assuming its contents.

## 3. Intake (Muse side)

When scheduled, Muse polls observable outputs — there is no direct feed
from Antigravity's internal chat into Muse:

- GitHub: new commits, branches, PRs, issues, CI runs, draft releases.
- The hourly-synced Google Drive folder "7ZLAF Studio Portable"
  (tracked files from GitHub master; already running).
- PandaDesk-V3: handoff files under `docs/handoffs/`, screenshots and
  other evidence files, and the Antigravity UI state when computer
  control is approved and the machine is online.
- The 7ZLAF Studio Space's daily GitHub refresh (already running) and
  the Microsoft false-positive verdict watch (already running) stay as
  they are; the routine reuses them, it does not duplicate them.

Muse keeps a **watermark**: last reviewed commit SHA, last handoff file
and timestamp, last CI run and issue state reviewed. A poll that finds
nothing past the watermark ends quietly — no report, no deep review.
Only a material change (new commit, new/updated handoff, CI state change,
new issue/comment, quota handoff per §6, Antigravity idle/blocked after
active work) wakes a full review.

Proposed cadence (Benjamin to choose, §9): every 15–30 minutes during
active work sessions, slower or off outside them. Polling is not
continuous observation: changes can be missed between checks, runs can
start late, and a 2-minute all-day cadence is explicitly rejected — it
burns scheduled-run and token budget on "nothing changed" checks.

## 4. Review (Muse side)

For each material change, Muse reviews against: the original brief, the
linked issue, `AGENTS.md`, `docs/AI_RULES.md`, and this contract.

Checklist:

- [ ] Handoff file present, current, and matches the actual diff/commit.
- [ ] Exact commit SHA, branch, and app version stated and verified —
      screenshots must show the version they claim to show.
- [ ] Files changed list matches the diff; no unrelated or drive-by edits.
- [ ] Tests/builds actually run are named with results; skips and
      failures reported honestly, never rounded up to "passing".
- [ ] Muse-side verification where possible: pull the code into the Muse
      workspace, build/test what the Linux VM can (including the Slint
      GUI), and say plainly what could not be verified there (Windows
      MSI lifecycle, Android device, touchscreen, DAC/optical hardware).
- [ ] CI state for the exact commit; release assets, sizes and SHA256
      digests checked against the draft before anything is called ready.
- [ ] Quota snapshot present and plausible (§6); low-quota handoff
      honoured if triggered.
- [ ] For `/swarm` jobs, every swarm member (coordinator, workstreams,
      verifier/monitor) and its exact model are listed, and workstreams
      were spread across both model pools responsibly without
      overloading the Other pool (§6).
- [ ] Approval gates (§7) intact: nothing posted/closed/pushed/published
      beyond what Benjamin approved.

Verdict is one of **pass**, **needs fixes**, or **blocked**, always with
evidence. Muse never reports Antigravity's claims as verified facts
without checking the underlying output.

## 5. Handoff contract (Antigravity side)

Before finishing **any** job on this repo — done, blocked, out of quota,
or stopping for Benjamin — Antigravity writes or updates a handoff file:

- Path: `docs/handoffs/YYYY-MM-DD-<short-task-slug>.md`
  (one file per job; update the same file as the job progresses).
- `docs/handoffs/` is chosen over a hidden folder so Benjamin and Muse
  can both find evidence without tooling. Handoff files are working
  evidence: leave them uncommitted unless Benjamin approves committing
  them, and never include them in release assets.
- Screenshots and other binary evidence go beside the handoff or in
  `docs/screenshots/` as the brief directs, referenced by exact path.

Template:

```markdown
# Handoff: <task title>

- Date/time (Europe/London):
- Antigravity chat / model actually used:
- Swarm roster & models (required when /swarm was used — list every member, including coordinator, workstreams, and verifier/monitor, with exact model):
- Brief / issue:
- Branch and exact commit SHA (or "uncommitted"):
- App version shown in evidence:

## Quota snapshot (see §6)
- Gemini models — 5-hour limit: <x5>% remaining, resets <time if shown>
- Gemini models — weekly limit: <xw>% remaining, resets <time if shown>
- Other/third-party models — 5-hour limit: <y5>% remaining, resets <time if shown>
- Other/third-party models — weekly limit: <yw>% remaining, resets <time if shown>
- 5-hour effective remaining: <x5 + 0.25×y5> (Gemini 5h % + 0.25 × Other 5h %)
- Weekly effective remaining: <xw + 0.25×yw> (Gemini weekly % + 0.25 × Other weekly %)
- Binding effective remaining: <min(5-hour effective, weekly effective)> (which window binds)
  *(Always record all four raw percentages above plus both window calculations — never omit weekly limits or report only the weighted number. If a tool only exposes one window per pool, record the unexposed window as `unknown` with evidence and never invent a percentage.)*
- Read at: <timestamp>, via: <usage UI / screenshot / swarm models / unknown + evidence>

## What was done
## Files changed (exact paths)
## Tests and builds run (command, result)
## Skipped / failed / not verified (honest list)
## Screenshots / evidence (exact paths, version visible)
## Blockers and open questions
## Exact next steps
## What Muse / Benjamin should pick up
## Approval gate status (what is waiting on Benjamin)
```

A job is not "done" until its handoff exists. Chat summaries are not a
substitute.

## 6. Low-quota handoff to Muse

Antigravity has **four** usage limits that must all be tracked and reported:

| Pool | 5-hour limit | Weekly limit |
|---|---|---|
| **(a) Gemini models pool** | `% remaining` + reset time | `% remaining` + reset time |
| **(b) Other/third-party models pool** (Claude/OpenAI) | `% remaining` + reset time | `% remaining` + reset time |

Antigravity must check and report remaining usage across **all four**
limits (and both reset times per pool):

- at job start,
- at each milestone of a long job, and
- before starting any large new coding task.

**Weighted formula (Benjamin's default; the other/third-party pool is
weighed at a quarter of the main Gemini pool, because at the same
displayed percentage it lasts about a quarter as long), computed per window:**

> **5-hour effective = Gemini 5h % + 0.25 × Other 5h %**
> **Weekly effective = Gemini weekly % + 0.25 × Other weekly %**
> **Binding effective remaining = min(5-hour effective, Weekly effective)**

A healthy 5-hour pool must **never** mask a nearly-spent weekly pool.

**Trigger:** if the **binding** effective remaining is **15 or less**,
Antigravity must:

Worked examples:

- Gemini 10 + Other 20 → 10 + 5 = **15 → handoff**.
- Gemini 20 + Other 0 → **20 → keep going**.
- Gemini 0 + Other 100 → 0 + 25 = **25 → keep going** on other models
  for suitable work.
- Gemini 0 + Other 40 → 0 + 10 = **10 → handoff**.
- Gemini 5 + Other 10 → 5 + 2.5 = **7.5 → handoff**.
- 5-hour effective 98.0 + Weekly effective 14.0 → **binding 14.0 → handoff**.

Every quota snapshot records all four raw percentages and reset times
**plus** both window calculations and which window is binding — never just
the weighted number, and never just the 5-hour pair.

1. Stop starting new coding work and preserve the remaining quota.
2. Write/update the handoff file (§5) with the full four-limit quota
   snapshot (each pool's 5-hour and weekly % remaining, reset times if
   shown, timestamp, and how it was read), plus current task state, files
   changed, tests/skips, exact next steps, blockers, and what Muse should
   pick up.
3. Stop at the approval gate (§7) like any other handoff.

Muse then picks the coding work up in its own workspace and prepares
patches, files or briefs for Benjamin/PandaDesk, subject to §7.

**Limits, stated plainly:** Muse has no direct Antigravity quota API.
Quota figures come from Antigravity self-reporting in handoff outputs
and/or Muse periodically reading the Antigravity usage UI or a
screenshot on PandaDesk-V3. Note that `swarm{action:"models"}` only
exposes the currently binding window per model rather than both 5-hour
and weekly simultaneously; when only one window is exposed by a tool,
identify which window the reset time belongs to and record the unexposed
window as `unknown` with evidence (never invent a percentage, and never
treat `unknown` as "plenty left" before a large task).

**Resume condition:** Antigravity resumes coding only when the **binding**
effective remaining is back **above 15** after a reset, or Benjamin
explicitly overrides. The override, if given, is recorded in the handoff.

### Swarm model-pool spreading (standing instruction, 30 Dec 2026)

When running `/swarm` on future jobs, spread swarm members across **both**
model pools (Gemini models and Other/third-party Claude Opus/Sonnet)
instead of placing every member on Gemini Helium while the Other pool sits
unused:

- Example balanced split: coordinator and one workstream on Gemini;
  remaining workstreams and the verifier on the Other-models pool
  (Claude Opus/Sonnet), adjusted to each pool's remaining quota.
- Because the Other-models pool drains ~4× faster per task than its
  displayed percentage suggests (`effective remaining = Gemini % + 0.25 ×
  Other %` per window), do not overload the Other pool either; aim for a
  genuine quota-balanced spread across both pools.
- In every §5 handoff file for a `/swarm` job, list **every swarm
  member** (coordinator, workstreams, verifier/monitor) and the **exact
  model** it ran on.
- Do not restart or re-staff an already-running swarm solely to rebalance
  models unless quota exhaustion/capacity requires switching a
  waiting/stopped worker or Benjamin explicitly asks.

## 7. Approval gates

Hard gate, no exceptions in this routine: **nothing is posted, closed,
pushed or published on GitHub without Benjamin's explicit approval.**
Approval for one batch does not carry to the next. The same applies to
sending messages as Benjamin (e.g. to Ace), deleting/trashing files, and
changing shared/account state.

Muse may do without asking, once the routine is scheduled:

- Poll intake sources and update its watermark.
- Read handoffs, diffs, CI, issues and evidence; build/test in the Muse
  workspace; verify assets/checksums/screenshots.
- Draft verdicts, correction briefs, issue comments and release notes.
- Report material changes and verdicts to Benjamin; stay quiet on
  no-change polls.

Muse must ask Benjamin first:

- Sending a correction brief into an Antigravity chat (until/unless
  Benjamin pre-authorises a narrow, named scope for auto-queueing).
- Anything in the hard gate above, plus committing handoff files,
  changing this routine's cadence/autonomy, or widening its scope.

Antigravity must ask Benjamin first for the same hard-gate actions, and
must stop and hand off (§5) when blocked, out of quota (§6), or unsure
whether an action is approved.

## 8. Failure and offline handling

- PandaDesk-V3 offline, asleep, or a computer-control/file approval
  prompt unanswered or timed out: Muse reports exactly that state,
  keeps the watermark where it was, and retries on the next scheduled
  poll. It does not claim work was read, written or sent.
- Antigravity busy with running work: Muse does not hijack or queue into
  a working chat without Benjamin's say-so; new instructions go to a new
  chat or wait.
- Handoff missing or stale after a commit: verdict is at best
  "needs fixes — evidence missing", never pass.
- Quota unreadable: `unknown` + evidence (§6).
- Conflicting rules or brief vs. repo state: stop, report the conflict
  with exact file/line references, wait for Benjamin.
- A failed or interrupted routine run does not retry side effects
  blindly; Muse first checks what actually happened (commit? file?
  message?) before repeating anything.

## 9. Cadence and autonomy — Benjamin's decision

Not yet chosen. Options Muse proposes:

- **Cadence:** every 15 min / every 30 min during active work, or
  manual ("check Antigravity now") only.
- **Autonomy:** (1) watch + report only; (2) watch + review + draft
  correction briefs for Benjamin to approve sending (recommended start);
  (3) additionally auto-queue correction briefs into Antigravity within
  a narrow pre-authorised scope. The §7 hard gate applies at every level.

Token/run guardrails at any cadence: watermark-first polls, deep review
only on material change, no-change polls stay silent, and the routine
stops or slows outside active work instead of polling all day.

## 10. Feedback loop

Pass → Muse prepares the approval ask (post/close/publish drafts,
evidence attached) and stops at §7.
Needs fixes → Muse drafts the exact correction brief, referencing the
handoff, diff and failing evidence; Benjamin approves sending (or it
auto-queues only under a §9 level-3 pre-authorisation).
Blocked / low quota → Muse picks up what it can in its own workspace
(§6) and reports what still needs PandaDesk, hardware, or Benjamin.
