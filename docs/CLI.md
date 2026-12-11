# 7zlaf-cli usage notes

`7zlaf-cli` is the native command-line encoder, decoder, tagger, and verifier shipped beside **7ZLAF Studio** (Windows MSI / Linux packages).

## Quick help

```text
7zlaf-cli --help                 # Grouped command overview + exit codes
7zlaf-cli encode --help          # Per-command usage and examples
7zlaf-cli -q encode in.wav out.7zlaf   # Quiet progress on stderr
```

## Exit codes

| Code | Meaning |
|------|---------|
| `0` | Success |
| `1` | Usage error or unknown command |
| `2` | I/O or operation failure |
| `3` | `verify` round-trip not bit-exact |

## stdout vs stderr

- **stdout** — Primary command output (paths, stats, `verify --json` lines, `budget` tables).
- **stderr** — Progress callbacks and optional verbose diagnostics. Use **`-q` / `--quiet`** in scripts so stderr stays clean.

## Paths, spaces, and quoting

### Windows (PowerShell)

- Prefer **single-quoted** paths when they contain spaces: `'C:\My Music\track.wav'`.
- Or escape with backticks: `` C:\My` Music\track.wav ``.
- For `encode` / `decode` / `convert` / `tags-write`, quote **each** path argument separately.

```powershell
7zlaf-cli encode 'C:\Rips\Artist - Album\01.wav' 'C:\Out\01.7zlaf' -f
```

### Windows (cmd.exe)

- Double-quote paths: `"C:\My Music\track.wav"`.

### Linux / macOS (bash)

- Quote or escape spaces: `7zlaf-cli encode "./my wav/track.wav" out.7zlaf`.

### UTF-8

Paths are passed to the engine as UTF-8. On Windows, use Unicode paths in PowerShell 7+ or WSL; avoid legacy code-page-only characters in scripts.

## Shell completion

Generate and install completion from the binary (keeps flags in sync with the release you run):

### bash

```bash
# One-time for current shell:
eval "$(7zlaf-cli completion bash)"

# Persistent (~/.bashrc):
mkdir -p ~/.local/share/bash-completion/completions
7zlaf-cli completion bash > ~/.local/share/bash-completion/completions/7zlaf-cli
```

### PowerShell

Save the script and dot-source it from your profile:

```powershell
7zlaf-cli completion powershell | Out-File -Encoding utf8 "$HOME\Documents\7zlaf-cli-completion.ps1"
# In $PROFILE:
. "$HOME\Documents\7zlaf-cli-completion.ps1"
```

On Windows, the MSI can add `7zlaf-cli.exe` to the user `PATH` when **Install CLI** is enabled; completion still uses the same `7zlaf-cli completion` subcommand.