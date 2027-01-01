# Handoff — Background `/plan` + `/swarm` Launch for `PandaCo-LZMA` (`libbamboozmr`) Replacement of `liblzma` in v7/v8

- **Date:** 2026-12-31 (`~00:24Z`)
- **Task state:** **Launched (background planning conversation running; awaiting its `implementation_plan.md` artifact for Benjamin's approval)**
- **Repo / branch / commit:** `F:\7ZLAF-Studio-Portable`, `master` at `cb9efe34397a885f8f2605578c74fad50ba673f7` (`0.0.7.0-b2`) — **zero tracked files modified**
- **Sibling repo inspected read-only:** `F:\PandaCo-LZMA` (`windows-hardening` at `1dfc56e`, `v0.0.4-alpha`, `https://github.com/acehercules1196/PandaCo-LZMA.git`)
- **App version shown in evidence:** Desktop `0.0.7.0-b2` (Android `0.0.0.8-a`); PandaCo-LZMA `0.0.4-alpha`
- **Handover status:** Left **uncommitted** per `.agents/rules/muse-handoff.md`.

---

## 1. Quota Snapshot (C1 Four-Limit Format)

- **Captured:** `2026-12-31T00:19:15Z` (immediately before calling `ConversationService/CreateConversation`)
- **How read:** `swarm{action:"models", all:true}` (note: returns only the **currently binding window** per model pool, not both windows simultaneously).

| Pool | Window | Remaining % | Reset Time (UTC) | Source / Evidence |
|---|---|---|---|---|
| **Gemini** (`gemini-4-*`, `gemini-helium-*`, `gemini-pro-orchestrator*`) | 5-hour | **`unknown`** | `unknown` | Not exposed by `swarm{action:"models", all:true}` (returned only the `2027-01-04T20:55:52Z` weekly window). |
| **Gemini** | Weekly | **`17%`** | `2027-01-04T20:55:52Z` | Exposed directly by `swarm{action:"models", all:true}`. |
| **Other / third-party** (`claude-opus-5-5-*`, `claude-sonnet-5-5-*`) | 5-hour | **`100%`** | `2026-12-31T05:19:15Z` | Exposed directly by `swarm{action:"models", all:true}`. |
| **Other / third-party** | Weekly | **`unknown`** | `unknown` | Not exposed by `swarm{action:"models", all:true}` (returned only the `2026-12-31T05:19:15Z` 5-hour window). |

### Per-Window Effective Calculations (`Gemini % + 0.25 × Other %`)
- **5-hour effective:** `unknown + 0.25 × 100%` → exact sum cannot be computed (floor `≥ 25.0%` from Other 5h alone).
- **Weekly effective:** `17% + 0.25 × unknown` → exact sum cannot be computed (floor `≥ 17.0%` from Gemini weekly alone).
- **Binding effective remaining:** `min(5-hour effective, Weekly effective)` → **floor `≥ 17.0`** (above the `15` handoff threshold; `unknown` windows are explicitly **not** treated as plenty).

> **Note:** Gemini weekly moved from `19%` (at `00:17Z` planning start) to `17%` (at `00:19Z` launch). The new conversation's `/swarm` brief intentionally pushes 2 of 3 research workers onto the Claude/Other pool (`100%` 5h) to protect Gemini weekly quota.

---

## 2. Launched Background Planning Conversation

- **Link:** [Plan: PandaCo-LZMA (libbamboozmr) Replacement for liblzma in v7/v8](conversation://fdfa5b0f-7189-4156-a2b0-3306d8e92660)
- **Conversation ID:** `fdfa5b0f-7189-4156-a2b0-3306d8e92660`
- **Project ID:** `84ec5c14-ce1a-491a-b609-269d6f9de570` (`F:\7ZLAF-Studio-Portable`)
- **Title:** `Plan: PandaCo-LZMA (libbamboozmr) Replacement for liblzma in v7/v8`
- **Coordinator Model Requested:** `gemini-4-carbon-medium` (Gemini Carbon (Medium), matching Benjamin's active setting)
- **Tags:** `pandaco-lzma`, `libbamboozmr`, `v7-v8-plan`, `swarm`
- **Verified `runState` (after 3 s `GetConversation` check):** **`RUN_STATE_RUNNING`** (`updateTime: 2026-12-31T00:23:44.250216600Z`)

---

## 3. `/swarm` Planning Brief & Model-Pool Allocation

This parent chat launched **no** `/swarm` workers of its own. The launched background conversation was instructed to run a **strictly read-only 3-worker research `/swarm`** (`workspace: "inherit"`, no monitor daemon, `kill` all 3 workers cleanly after collecting reports), producing an `implementation_plan.md` artifact (`UserFacing: true`, `RequestFeedback: true`) and an uncommitted handoff at `docs/handoffs/2026-12-31-pandaco-lzma-v7-v8-plan.md`, then **STOP** for Benjamin's approval:

| Worker Role | Model | Pool | Scope (Read-Only) |
|---|---|---|---|
| Coordinator | `gemini-4-carbon-medium` | Gemini | Synthesise plan, write `implementation_plan.md` & handoff, stop for approval |
| `pandaco-api-lane` | `claude-opus-5-5-medium` | Other (Claude) | Audit `F:\PandaCo-LZMA` (`pandaco.h`, `src/`, `vendor/lzma-sdk-26.07/C/` + `Asm/`), specify `bamboozmr` CMake target, raw LZMA2 + byte Delta API, `cancel_flag`, bomb caps, T1/T3, and legacy `XzDec.c` shim placement |
| `v7-v8-format-lane` | `claude-sonnet-5-5-high` | Other (Claude) | Audit all `xz_compress_bounded` / `xz_decompress` / v7 call sites in `7ZLAF-Studio-Portable`; design v8 (`7ZLAF\x08` / `ZCK\x08`) wire cutover vs transitional v7 flag & 100% v1–v7 decode compatibility without `liblzma` |
| `build-android-ci-lane` | `gemini-4-carbon-medium` | Gemini | Audit root CMake, offline Flatpak (`org.freedesktop.Sdk//25.08`), Windows MSI, Android NDK (`7zlaf_v7_jni`, 16 KB page align, `minSdk 26`, `org.tukaani:xz`), CI, fuzzers, and licensing |

### Related Status Check Completed in Same Turn
- **`CodeQL Advanced` (`52817696421`) on `cb9efe3` (`v0.0.7.0-b2`):** completed **`4/4 SUCCESS`** (`python`, `c-cpp`, `actions`, `java-kotlin`). Updated in [2026-12-30-v0.0.7.0-b2-push-and-draft.md](file:///F:/7ZLAF-Studio-Portable/docs/handoffs/2026-12-30-v0.0.7.0-b2-push-and-draft.md).

---

## 4. Licence Inventory (Benjamin's 30 Dec Permissive Policy)

- **MIT** is the target standard; permissive licences (**BSD**, **Unlicense**, **0BSD**, **Public Domain**, **Apache-2.0**) are approved for format-compatibility work.
- All `0.0.7.0-b2` third-party components plus the planned **`PandaCo-LZMA` (`libbamboozmr`)** replacement are recorded below:

| Component | Version / Pin | Licence | Status / Role |
|---|---|---|---|
| **7ZLAF Studio & Player first-party code** | `0.0.7.0-b2` / `0.0.0.8-a` | **MIT** | Core codec, CLI, UI glue, Android app, AIFF/AIFC reader |
| **`PandaCo-LZMA` (`libbamboozmr`)** *(planned replacement)* | `0.0.4-alpha` (`1dfc56e`) | **MIT** | First-party PandaCo wrapper/CLI/library (`Copyright (c) 2026 Benjamin Nicholas Miller (PandaCo)`) |
| **Igor Pavlov LZMA SDK** *(base of `PandaCo-LZMA`)* | `26.07` (`lzma2607.7z`, SHA-256 `bdea43c68b8b9aabe38b7c7f4ceac5a837ff3bfffa0fa69cdf71f17e3334b609`) | **Public Domain** | Under `F:\PandaCo-LZMA\vendor\lzma-sdk-26.07\`; not relicensed by PandaCo MIT |
| **Tukaani `liblzma`** *(current; target for v7/v8 replacement)* | `v5.8.5` | **0BSD** | Current static LZMA2/XZ backend; 0BSD ideas tracked in `PandaCo-LZMA\docs\PROVENANCE.md` |
| **`lfreist/hwinfo`** | `2.0.0` | **MIT** | Local hardware detection & V6 worker budgeting |
| **PCI ID Database** | bundled | **BSD-3-Clause** | Hardware IDs (elected under dual `BSD-3-Clause OR GPL-2.0-or-later`) |
| **`nothings/stb` `stb_vorbis.c`** *(approved for b2)* | `v1.25` (`21866938dc8288aec83f31bb02e655a0d3847cd7`) | **MIT / Unlicense** | Ogg Vorbis probing & decoding |
| **`xiph/opus` `libopus`** *(approved for b2)* | `v1.5.2` (`5ec2f3c915d0529b94a3a302969c673531654824`) | **BSD-3-Clause** | Ogg Opus decoding |
| **Slint (C++ API)** | `1.x` | **Royalty-Free Desktop 2.0** | Default desktop UI (`AboutSlint` attribution required; app stays MIT) |
| **Orchid Line Interface Icons (SVG Repo)** | bundled | **MIT** | Desktop vector UI icons |
| **Qt 6** *(optional `-DZLAF_STUDIO_UI=qt` only)* | `6.x` | **LGPL-3.0** (dynamic) | Not shipped in default Slint builds |
| **XZ for Java (`org.tukaani:xz`)** | `1.12` | **0BSD / Public Domain** | Android companion LZMA2 decoding (retained vs unified JNI is an open question in the plan) |
| **AndroidX, Jetpack Compose, Media3, Kotlin** | per `libs.versions.toml` | **Apache-2.0** | Android companion app |
| **JUnit 4** *(test-only)* | `4.13.2` | **EPL-1.0** | Local unit tests only; never packaged in APK |

---

## 5. Tests / Skips / Approval-Gate Status

- **Tests/builds run in this launch turn:** None — read-only planning launch only.
- **No tracked source, build, packaging, or git state was modified** in either `F:\7ZLAF-Studio-Portable` or `F:\PandaCo-LZMA`.
- **Nothing posted, closed, pushed, tagged, or published on GitHub.**
- **Note on new conversation outcome:** The background planning chat (`fdfa5b0f-7189-4156-a2b0-3306d8e92660`) has only just started (`RUN_STATE_RUNNING`); its `implementation_plan.md` artifact and `docs/handoffs/2026-12-31-pandaco-lzma-v7-v8-plan.md` will appear once it completes.
- **Note on Gemini weekly quota:** At `17%` remaining (just above the `15` floor), watch the new chat's own C1 quota check — if Gemini weekly dips to `≤ 15%`, it is instructed to stop and hand off cleanly.
