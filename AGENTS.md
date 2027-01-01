# Project Agent Guidelines

## GitHub Actions: Latest Supported Stable JDK & Node.js Policy

All workflows under `.github/workflows/` must run on the **latest stable Node.js runtime** and **latest stable JDK release** supported by GitHub-hosted runners, GitHub Actions, CodeQL, and Gradle:

- **Node.js (Actions runtime & `setup-node`)**:
  - Always target **Node.js 24+** (`runs.using: node24`). **Never** reference action major versions pinned to deprecated `node20` (which emit runner deprecation warnings or fail once removed).
  - Minimum Node 24-native action baselines:
    - `actions/checkout@v7`
    - `actions/setup-python@v6`
    - `actions/setup-java@v6`
    - `actions/setup-node@v6` with `node-version: "24"` (or newer stable LTS supported by GitHub-hosted runners) whenever Node.js is provisioned explicitly
    - `actions/upload-artifact@v7` (paired with `actions/download-artifact@v8`; keep default `archive: true` for multi-file/glob uploads)
    - `TheMrMilchmann/setup-msvc-dev@v4` (**never** `ilammy/msvc-dev-cmd@v1`, which is unmaintained and stuck on `node20`)
    - `android-actions/setup-android@v4`, `github/codeql-action/*@v4`, `astral-sh/setup-uv@v7`
- **JDK (`actions/setup-java`)**:
  - Always use the latest active stable JDK supported across GitHub-hosted runners, `actions/setup-java`, GitHub CodeQL (`java-kotlin`), and the Android Gradle wrapper — currently **Eclipse Temurin JDK 25** (`distribution: temurin`, `java-version: "25"`, preinstalled as `JAVA_HOME_25_X64` on `ubuntu-24.04` and supported by CodeQL + Gradle 9.6+).
  - Keep Android app bytecode `compileOptions` and `jvmToolchain(17)` in `android/app/build.gradle.kts` aligned with `minSdk = 26` unless Android `minSdk` or core-library desugaring policy changes.
- **Advancing versions**: When GitHub Actions runners and CodeQL add support for newer stable Node.js or JDK releases, update all `.github/workflows/*.yml` files and this rule to those latest supported stable releases.

## Windows Releases: MSI Only

See [.cursor/rules/windows-release-msi-only.mdc](.cursor/rules/windows-release-msi-only.mdc): Windows GitHub releases ship `*-x64.msi` and `7ZLAF-Studio-Uninstall.ps1` only — never build, upload, or recommend WiX Burn `Setup.exe` / `build_setup.ps1` unless explicitly requested.

## Muse ↔ Antigravity Handoff Routine

See [docs/muse-antigravity-routine.md](docs/muse-antigravity-routine.md) and [.agents/rules/muse-handoff.md](.agents/rules/muse-handoff.md): every Antigravity chat on this repo reads AGENTS.md, docs/AI_RULES.md, the muse-handoff rule and the routine spec at job start; writes a handoff evidence file under docs/handoffs/ before finishing any job; checks all four usage limits (Gemini 5-hour & weekly + other/third-party 5-hour & weekly, with reset times) at start, milestones and before large tasks, computing `Gemini % + 0.25 × Other %` per window and treating `min(5-hour effective, weekly effective)` as the binding figure (when binding ≤ 15, stop new coding and hand off to Muse/PandaBot, recording all four raw percentages plus both window calculations and flagging any unexposed window as `unknown`); and never posts, closes, pushes or publishes on GitHub without Benjamin's explicit approval.

### Standing `/swarm` Model-Pool Spreading

When running `/swarm` on future jobs, spread members across **both** model pools (Gemini models and Other/third-party Claude Opus/Sonnet) instead of putting every member on a single pool (e.g. all on Gemini Helium). For example, assign the coordinator and one workstream to Gemini, and the remaining workstreams and the verifier to the Other-models pool (Claude Opus/Sonnet), adjusted to each pool's remaining quota. Account for the ~4× faster per-task drain on the Other-models pool (`effective remaining = Gemini % + 0.25 × Other %` per window) — do not overload the Other pool either; aim for a genuine quota-balanced spread. Every `/swarm` handoff under `docs/handoffs/` must list **every swarm member** and the **exact model** it ran on. (Do not restart or re-staff an already-running swarm solely to rebalance models.)
