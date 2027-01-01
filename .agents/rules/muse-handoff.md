---
trigger: always_on
---

# Muse handoff rule — 7ZLAF Studio Portable

Binding for every Antigravity chat working in this workspace. Full spec:
`docs/muse-antigravity-routine.md`. This rule does not override
`AGENTS.md` or `docs/AI_RULES.md`; report any conflict instead of
silently resolving it.

## At job start

- Read `AGENTS.md`, `docs/AI_RULES.md`,
  `.agents/rules/muse-handoff.md` and
  `docs/muse-antigravity-routine.md` before editing anything. If a file
  is missing or unreadable, say so in your handoff.
- Check and note **all four** usage limits remaining (and both reset
  times per pool): (a) Gemini models **5-hour** and **weekly** limits,
  and (b) other/third-party models (Claude/OpenAI) **5-hour** and
  **weekly** limits.

## Quota gate (hard)

- Re-check all four limits at milestones and before any large new coding
  task.
- Weighted formula (other/third-party pool weighed at a quarter of
  the main Gemini pool, because at the same displayed percentage it
  lasts about a quarter as long), **computed per window**:
  - **5-hour effective = Gemini 5h % + 0.25 × Other 5h %**
  - **Weekly effective = Gemini weekly % + 0.25 × Other weekly %**
  - **Binding effective remaining = min(5-hour effective, Weekly effective)**
  A healthy 5-hour pool must **never** mask a nearly-spent weekly pool.
  If the **binding** effective remaining is **15 or less**: stop starting
  new coding work, preserve remaining quota, write/update the handoff
  (below) with the full four-limit snapshot and what Muse/PandaBot should
  pick up, and stop.
  Examples: Gemini 10 + Other 20 = 15 → handoff. Gemini 20 + Other 0
  = 20 → keep going. Gemini 0 + Other 100 = 25 → keep going on other
  models for suitable work. Gemini 0 + Other 40 = 10 → handoff.
  Gemini 5 + Other 10 = 7.5 → handoff. 5h effective 98.0 + weekly
  effective 14.0 → binding 14.0 → handoff.
- Always record all four raw percentages and reset times plus both window
  calculations and which window is binding — never just the 5-hour pair
  or only the weighted number.
- Resume coding only when the binding effective remaining is back above
  15 after a reset, or Benjamin explicitly overrides (record the override).
- If any window is unreadable (e.g. a tool only reports the binding
  window per pool), identify which window the reset time belongs to and
  record the unexposed window as `unknown` with evidence of what you
  tried. Never invent a percentage; never treat `unknown` as plenty.

## Swarm model-pool spread (standing rule for /swarm)

- When running `/swarm` on future jobs, check available models (`swarm{action:"models", all:true}`) and spread swarm members across **both** the Gemini pool and the Other/third-party pool (Claude Opus/Sonnet) rather than placing every member on Gemini Helium.
- Example balanced assignment: coordinator and one workstream on Gemini; remaining workstreams and the verifier on the Other-models pool (Claude Opus/Sonnet), scaled to actual remaining percentages in both pools.
- Respect the ~4× faster per-task drain on the Other-models pool (`effective remaining = Gemini % + 0.25 × Other %` per window): do not overload the Other pool either; aim for a genuine, balanced quota burn across pools.
- Never restart or re-staff an already-running swarm mid-flight solely to rebalance models unless quota exhaustion/capacity requires switching a waiting/stopped worker or Benjamin explicitly asks.

## Before finishing any job

Done, blocked, out of quota, or stopping for Benjamin — write or update
`docs/handoffs/YYYY-MM-DD-<short-task-slug>.md` using the template in
`docs/muse-antigravity-routine.md` §5, including: quota snapshot (each
pool % remaining, reset times if shown, timestamp, how it was read),
for `/swarm` jobs **every swarm member** (coordinator, workers,
verifier/monitor) and the **exact model** each ran on,
task state, exact files changed, branch and exact commit SHA (or
"uncommitted"), app version shown in evidence, tests/builds run with
results, honest skips/failures/not-verified list, screenshot/evidence
paths, blockers, exact next steps, what Muse/Benjamin should pick up,
and approval-gate status.

Handoff files are working evidence: leave them uncommitted unless
Benjamin approves committing them; never include them in release
assets. A chat summary is not a substitute for the handoff file.

## Approval gate (hard)

Nothing is posted, closed, pushed or published on GitHub without
Benjamin's explicit approval. Approval for one batch does not carry to
the next. When blocked, out of quota, or unsure whether an action is
approved: stop, hand off, and ask.
