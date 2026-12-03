# AI Disclosure — 7ZLAF Studio

7ZLAF Studio was developed with assistance from multiple AI-powered development and research tools. AI systems were used to assist with tasks such as code review, debugging, documentation, architecture discussion, testing ideas, UI concepts, and general development support. Final design, implementation, review, testing, and release decisions remained under human control.

AI assistance does not imply ownership, endorsement, sponsorship, certification, partnership, or affiliation with any AI provider. References to specific AI systems are included solely for transparency regarding development tooling. Model usage may have varied over the project lifetime, and model availability, names, capabilities, and versions may change over time.

---

## Detailed AI Disclosure (Full Documentation)

### Scope and Human Oversight

Across the development of 7ZLAF Studio (including the desktop player, lossless `.7ZLAF` codec tooling, CD ripping/playback workflows, Qt UI overhaul, platform installers, test suites, and documentation), AI tools were used selectively as development, review, and research assistants.

Specifically:
- **Human control:** Project direction, architecture approval, feature requirements, code acceptance, build/packaging decisions, hardware verification, and release publication remained under human maintainer control.
- **Evidence-based transparency:** This disclosure distinguishes strictly between AI systems confirmed by verifiable repository and project records, systems referenced without a verifiable provider/model name, and systems included by manual maintainer declaration.
- **No unverified claims:** This document does not attribute specific unrecorded commits, percentages of code, or unlisted models beyond what repository records show or what the maintainer has explicitly declared.
- **No provider affiliation:** Mentioning any AI tool, agent, or model does not imply ownership, endorsement, partnership, sponsorship, certification, or affiliation with its vendor or provider.
- **Evolving tooling:** Tooling, model families, versions, and capabilities used during development may have varied across phases of the project and may change, be renamed, or be retired by their respective providers over time.

### Confirmed from Project Records

The following AI systems are directly evidenced in git commit metadata, repository documentation, GitHub pull requests, pull request reviews, issues, or workflow definitions:

- **GitHub Copilot** — Co-authored and authored numerous commits across the desktop application, Qt UI overhaul, packaging scripts, tests, and Android project (`Copilot <223556219+Copilot@users.noreply.github.com>`).
- **GitHub Copilot Coding Agent (`copilot-swe-agent[bot]`)** — Co-authored repository commits (`1f2f2d8`, `bbaa092`, `fc0ccbe`) and configured as an active GitHub Actions dynamic workflow (`dynamic/copilot-swe-agent/copilot`).
- **GitHub Copilot Code Review (`copilot-pull-request-reviewer[bot]`)** — Performed automated pull request reviews and inline review feedback on PR #7 (`<!-- ccr-overview-v2 -->`), referenced in Issue #11, and configured via `dynamic/agents/copilot-pull-request-reviewer`.
- **GitHub Copilot Autofix (`Copilot Autofix powered by AI`)** — Co-authored targeted bug-fix commits (`55d20b5`, `a430112`) for output directory error handling and Linux Flatpak desktop-file identification.
- **Cursor Agent (Cursor Cloud Agents)** — Directly authored commit `f42ed2e` on branch `cursor/readme-rc1-qt-screenshots-a9d3` (PR #34, updating README screenshots with `<!-- CURSOR_AGENT_PR_BODY_BEGIN -->`) and produced read-only testing/triage reports ("Ori") linked from Issues #3, #5, #11, #12, #27, #28, and #29.
- **Gemini 4 Carbon** — Explicitly specified in `AI RULES` and credited in PR #7 and Issues #20, #21, #23, #24, and #25 for implementation and testing assistance on parallel encoding, V6 encoder modes and scoring benchmark, CD/manual-lookup synchronization, Linux ALSA negotiation, V6 metadata provenance, and Windows optical tray handling.

### Manually Declared AI Systems

The following AI systems are explicitly declared by the project maintainer for transparency, including systems that do not leave automated attribution markers in git history or repository files:

- **Gemini 4 Hydrogen** *(Manual Declaration — no automated repository evidence found)*
- **Gemini 4 Neon** *(Manual Declaration — no automated repository evidence found; note that `NEON` in vendored NumPy files refers only to ARM SIMD CPU instructions)*
- **Gemini 4 Carbon** *(Manual Declaration — also independently confirmed in project records above)*
- **GrokBot** *(Manual Declaration — no automated repository evidence found)*

### Additional Unidentified Automated Testing Reference

- **"Bot 8"** — Mentioned in GitHub Issue #11 and Issue #11 comment `#7375428040` as performing read-only Linux Flatpak testing on `v0.0.6.0-rc1`. Repository records do not identify the underlying AI model or platform behind "Bot 8", so it is noted as **Likely** automated/AI testing tooling without attributing it to a specific provider.

---

## Complete AI System Inventory

| AI Model / Tool Name | Evidence Source | Confidence Level | Relevant File or Log Location |
|---|---|---|---|
| **GitHub Copilot** | Git commit `Co-authored-by` trailers and commit author/committer metadata (`Copilot <223556219+Copilot@users.noreply.github.com>`); annotated git tags | **Confirmed** | `git log --all` (30+ commits from `67ce8d0` through `52467ce`, plus `b95523e`, `089ce50`, `572cb66` on `master` / `android-player-release-0.0.0.1-a`); git tags `v0.0.5.30`, `v0.0.5.31`, `v0.0.5.31b`, `v0.0.5.37-r2`, `ui-upgrade-review-7a900b5` |
| **GitHub Copilot Coding Agent (`copilot-swe-agent[bot]`)** | Git commit `Co-authored-by` trailers (`198982749+Copilot@users.noreply.github.com`); GitHub Actions workflow registry | **Confirmed** | Git commits `1f2f2d8`, `bbaa092`, `fc0ccbe` (PR #6 / `special-doodle`); GitHub Actions workflow `dynamic/copilot-swe-agent/copilot` |
| **GitHub Copilot Code Review (`copilot-pull-request-reviewer[bot]`)** | Automated pull request reviews (`<!-- ccr-overview-v2 -->`) and inline code-review threads; issue reference; GitHub Actions workflow registry | **Confirmed** | GitHub PR #7 reviews (`#6130942983`, `#6132575582`, `#6132995561`) and threads (`#discussion_r4753827837`, `#discussion_r4753827878`, `#discussion_r4755133025`); Issue #11; GitHub Actions workflow `dynamic/agents/copilot-pull-request-reviewer` |
| **GitHub Copilot Autofix (`Copilot Autofix powered by AI`)** | Git commit `Co-authored-by` trailers (`175728472+Copilot@users.noreply.github.com`) | **Confirmed** | Git commits `55d20b5` and `a430112` |
| **Cursor Agent (Cursor Cloud Agents)** | Git commit author/committer (`Cursor Agent <cursoragent@cursor.com>`); branch naming; PR body markers (`<!-- CURSOR_AGENT_PR_BODY_BEGIN -->`); linked agent test reports ("Ori") | **Confirmed** | Git commit `f42ed2e` and merge `acc0f59` (branch `cursor/readme-rc1-qt-screenshots-a9d3`, PR #34); GitHub Issues #27, #28, #29 and comments on Issues #3, #5, #11, #12, #29 |
| **Gemini 4 Carbon** | Repository workflow policy, pull request notes, and issue tracking comments crediting Gemini 4 Carbon / Carbon agents for implementation and testing | **Confirmed** *(also Manual Declaration)* | `AI RULES` (line 7); PR #7 description and comments (`#7353381200`, `#7361720456`); GitHub Issues #20, #21 (comment `#7358583666`), #23 (`#7361055254`, `#7361719619`), #24 (`#7361055748`, `#7361719995`), #25 (`#7362051714`, `#7362635832`) |
| **Unnamed automated testing agent ("Bot 8")** | Issue description and comment referencing read-only Linux Flatpak verification by "Bot 8" (underlying AI model/vendor not recorded) | **Likely** | GitHub Issue #11 description and comment `#7375428040` |
| **Gemini 4 Hydrogen** | Maintainer manual disclosure (no automated evidence located in repository files, commit history, issues, PRs, or logs) | **Manual Declaration** | Manually declared by maintainer (`docs/AI_DISCLOSURE.md`, `README.md`, About dialog) |
| **Gemini 4 Neon** | Maintainer manual disclosure (no automated evidence located in repository files, commit history, issues, PRs, or logs) | **Manual Declaration** | Manually declared by maintainer (`docs/AI_DISCLOSURE.md`, `README.md`, About dialog) |
| **GrokBot** | Maintainer manual disclosure (no automated evidence located in repository files, commit history, issues, PRs, or logs) | **Manual Declaration** | Manually declared by maintainer (`docs/AI_DISCLOSURE.md`, `README.md`, About dialog) |

---

## Surface-Specific Disclosure Versions

### 1. Concise Version (About Dialog)

Used in `UI-Overhaul preview/qt_preview.py` (**Settings > About 7ZLAF Studio**):

> 7ZLAF Studio was developed with assistance from AI development and research tools (including code review, debugging, documentation, testing ideas, and UI concepts); final design, implementation, review, testing, and release decisions remained under human control.
>
> Confirmed from project records: GitHub Copilot (including Copilot Coding Agent, Copilot Code Review, and Copilot Autofix), Cursor Agent, and Gemini 4 Carbon.
>
> Manually declared: Gemini 4 Hydrogen, Gemini 4 Neon, Gemini 4 Carbon (also confirmed in project records), and GrokBot.
>
> Usage may have varied over the project lifetime, and model availability, names, and versions may change. AI assistance does not imply ownership, endorsement, sponsorship, certification, partnership, or affiliation with any AI provider.

### 2. Standard Version (README)

Included in [`README.md`](../README.md):

```markdown
### AI Disclosure

7ZLAF Studio was developed with assistance from multiple AI-powered development and research tools. AI systems were used to assist with tasks such as code review, debugging, documentation, architecture discussion, testing ideas, UI concepts, and general development support. Final design, implementation, review, testing, and release decisions remained under human control.

Confirmed from project records:
- GitHub Copilot (assistant commits and co-authored changes)
- GitHub Copilot Coding Agent (`copilot-swe-agent[bot]`)
- GitHub Copilot Code Review (`copilot-pull-request-reviewer[bot]`)
- GitHub Copilot Autofix (`Copilot Autofix powered by AI`)
- Cursor Agent (Cursor Cloud Agents)
- Gemini 4 Carbon

Manually declared AI systems:
- Gemini 4 Hydrogen
- Gemini 4 Neon
- Gemini 4 Carbon (also confirmed in project records)
- GrokBot

AI assistance does not imply ownership, endorsement, sponsorship, certification, partnership, or affiliation with any AI provider. References to specific AI systems are included solely for transparency regarding development tooling. Model usage may have varied over the project lifetime, and model availability, names, capabilities, and versions may change over time.
```

### 3. Website Documentation

Published as a standalone HTML page at [`docs/ai-disclosure.html`](ai-disclosure.html) for direct use on project documentation websites or GitHub Pages.

### 4. Release Notes Version

Suitable for inclusion in GitHub releases, release candidates, and stable release announcements:

```markdown
### AI Disclosure

7ZLAF Studio was developed with assistance from AI-powered development and research tools used for code review, debugging, documentation, architecture discussion, testing ideas, UI concepts, and general development support. Final design, implementation, review, testing, and release decisions remained under human control.

- **Confirmed from project records:** GitHub Copilot (including Copilot Coding Agent, Copilot Code Review, and Copilot Autofix), Cursor Agent, and Gemini 4 Carbon.
- **Manually declared AI systems:** Gemini 4 Hydrogen, Gemini 4 Neon, Gemini 4 Carbon (also confirmed in project records), and GrokBot.

Model usage may have varied over the project lifetime, and model availability, names, capabilities, and versions may change over time. AI assistance does not imply ownership, endorsement, sponsorship, certification, partnership, or affiliation with any AI provider. See `docs/AI_DISCLOSURE.md` for the full disclosure and evidence inventory.
```
