# 7ZLAF Studio — Slint UI tests

Python smoke tests for the Slint desktop UI, driven by
[`slint-testing`](https://testing.slint.dev/) via [uv](https://docs.astral.sh/uv/).

## Local setup (never commit tokens)

1. Create a UI Testing token in your [Slint account](https://account.slint.dev/).
2. Authenticate uv once per machine (token stays in uv’s credential store, not in this repo):

```bash
uv auth login https://testing.slint.dev/simple/
```

Paste the token when prompted. Do **not** put the token in `pyproject.toml`,
environment files committed to git, or chat logs.

Non-interactive alternative (same index credentials uv expects for
`slint-private`; keep the password only in your shell / secret manager):

```bash
export UV_INDEX_SLINT_PRIVATE_USERNAME=__token__
export UV_INDEX_SLINT_PRIVATE_PASSWORD="$SLINT_TESTING_TOKEN"
```

On Windows PowerShell: `$env:UV_INDEX_SLINT_PRIVATE_USERNAME='__token__'`;
`$env:UV_INDEX_SLINT_PRIVATE_PASSWORD=$env:SLINT_TESTING_TOKEN`.

3. Install and run from this directory:

```bash
cd ui-tests
uv sync
uv run pytest -v
```

Point tests at a Slint Studio binary built with system testing
(`SLINT_FEATURE_SYSTEM_TESTING=ON`, `SLINT_EMIT_DEBUG_INFO=1`) via:

```bash
# Windows example (build-slint is the usual Phase 0+ out-of-tree dir)
set ZLAF_STUDIO_UI_TEST_BIN=..\build-slint\7ZLAF-Studio.exe
uv run pytest -v

# Linux / macOS example
export ZLAF_STUDIO_UI_TEST_BIN=../build-slint/7ZLAF-Studio
uv run pytest -v
```

Without a binary, packaging/auth smoke still runs; page and transport cases
are marked skipped until the Slint AUT is available.

**If a token was ever pasted into chat or a public place, rotate/revoke it
immediately** on the Slint account and create a new one for local use.

## Continuous Integration (OIDC, no stored secret)

GitHub Actions uses [`slint-ui/ui-testing-auth@v1`](https://github.com/slint-ui/ui-testing-auth)
with `id-token: write` to exchange a short-lived credential for the
`slint-private` index. That action exports the same
`UV_INDEX_SLINT_PRIVATE_USERNAME` / `UV_INDEX_SLINT_PRIVATE_PASSWORD` pair uv
reads (no repository secret required). Register this repository on the Slint
UI testing page under **CI repositories** as:

`TenPandaBNM/7ZLAF-Studio-Portable`

Until that registration exists, the `slint-ui-tests` job’s auth step will fail.
Fork PRs do not receive GitHub OIDC tokens the same way; expect auth failures
there unless Slint has enabled fork handling for this repo.

The workflow job lives in `.github/workflows/ci-build-self-test.yml`
(`slint-ui-tests`).
