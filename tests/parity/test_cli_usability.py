"""`7zlaf-cli` usability contract (issue #44).

Per-command help, strict flag/value validation, unknown-command handling,
one-line version, --quiet/--verbose, shell completion and the DOS-style
help layout (Usage / description / OPTIONS / EXIT CODES) with plain,
colour-free output when piped.
"""

from __future__ import annotations

import json
import math
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest
import wave

REPO_ROOT = Path(__file__).resolve().parent.parent.parent
_DEFAULT_CLI = REPO_ROOT / "build" / ("7zlaf-cli.exe" if os.name == "nt" else "7zlaf-cli")
CLI = Path(os.environ.get("ZLAF_CLI_BIN", str(_DEFAULT_CLI)))

COMMANDS = [
    "budget", "info", "encode", "decode", "pack", "unpack", "rg-tag", "edit",
    "tags-read", "tags-write",
    "devices", "spectrum", "play", "cd-drives", "cd-toc", "cd-rip",
    "hwinfo", "convert", "benchmark", "verify", "shell", "completion", "version",
    "licenses", "--headless-playback-test",
]


def run_cli(*args: str) -> subprocess.CompletedProcess:
    return subprocess.run([str(CLI), *args], capture_output=True, text=True)


def _write_wav(path: Path, frames: int = 22050) -> None:
    with wave.open(str(path), "wb") as wf:
        wf.setnchannels(2)
        wf.setsampwidth(2)
        wf.setframerate(44100)
        wf.writeframes(b"".join(
            struct.pack("<hh", int(12000 * math.sin(2 * math.pi * 440 * n / 44100)),
                        int(12000 * math.sin(2 * math.pi * 554 * n / 44100)))
            for n in range(frames)))


@unittest.skipUnless(CLI.is_file(), "build 7zlaf-cli first (python scripts/build.py)")
class CliUsabilityTests(unittest.TestCase):
    def test_every_command_has_help(self):
        for cmd in COMMANDS:
            for form in ([cmd, "--help"], [cmd, "-h"], ["help", cmd]):
                proc = run_cli(*form)
                self.assertEqual(proc.returncode, 0, (form, proc.stderr))
                self.assertIn("Usage: 7zlaf-cli", proc.stdout, form)
                self.assertIn("EXAMPLES:", proc.stdout, form)
                self.assertIn("EXIT CODES:", proc.stdout, form)
                self.assertNotIn("\x1b[", proc.stdout, form)  # piped: no colour

    def test_top_level_help_layout(self):
        proc = run_cli("--help")
        self.assertEqual(proc.returncode, 0)
        for needle in ("Usage: 7zlaf-cli", "COMMANDS:", "OPTIONS:",
                       "--quiet", "--verbose", "EXIT CODES: 0 success, 1"):
            self.assertIn(needle, proc.stdout)

    def test_no_args_and_unknown_command_go_to_stderr(self):
        proc = run_cli()
        self.assertEqual(proc.returncode, 1)
        self.assertEqual(proc.stdout, "")
        self.assertIn("Usage:", proc.stderr)

        proc = run_cli("encde")
        self.assertEqual(proc.returncode, 1)
        self.assertEqual(proc.stdout, "")
        self.assertIn("Error: unknown command 'encde'", proc.stderr)
        self.assertIn("did you mean 'encode'", proc.stderr)

    def test_unknown_flags_and_bad_values_are_usage_errors(self):
        cases = [
            (["encode", "a.wav", "b.7zlaf", "--bogus-flag"], "--bogus-flag"),
            (["encode", "a.wav", "b.7zlaf", "--quite"], "--quiet"),
            (["encode", "a.wav", "b.7zlaf", "--profile", "Ludicrous"], "Fast, Aggressive, Insane"),
            (["encode", "a.wav", "b.7zlaf", "--backend", "warp"], "v6_standard"),
            (["encode", "a.wav", "b.7zlaf", "--profile"], "requires a value"),
            (["decode", "a.7zlaf", "b.wav", "--threads", "banana"], "--threads"),
            (["play", "a.7zlaf", "--seconds", "-3"], "--seconds"),
            (["cd-rip", "/dev/sr0", "one", "out.wav"], "track number"),
            (["cd-rip", "/dev/sr0", "1", "out.wav", "--fast", "--paranoid"], "mutually exclusive"),
            (["info", "a.7zlaf", "extra"], "unexpected 'extra'"),
            (["info"], "requires 1 argument"),
            (["completion", "tcsh"], "bash, zsh, fish, powershell"),
            (["--headless-playback-test", "a.7zlaf", "--sink", "void"], "null, default"),
            (["pack", "in_dir"], "requires 2 argument"),
            (["pack", "in_dir", "out.7zlaf", "--bogus"], "--bogus"),
            (["unpack", "album.7zlaf"], "requires 2 argument"),
            (["rg-tag", "album.7zlaf", "--unknown"], "--unknown"),
            (["edit", "album.7zlaf"], "at least one"),
            (["edit", "album.7zlaf", "--disc", "banana"], "--disc"),
            (["edit", "album.7zlaf", "--disc", "3/2"], "--disc"),
            (["edit", "album.7zlaf", "--track-title", "missing_eq"], "--track-title"),
            (["edit", "album.7zlaf", "--cover", "c.png", "--remove-all-art"], "cannot combine"),
            (["decode", "a.7zlaf", "b.wav", "--cue", "--split"], "mutually exclusive"),
            (["encode", "a.cue", "b.7zlaf", "--keep-htoa"], "--single-file"),
        ]
        for args, needle in cases:
            proc = run_cli(*args)
            self.assertEqual(proc.returncode, 1, (args, proc.stdout, proc.stderr))
            self.assertTrue(proc.stderr.startswith("Error: "), (args, proc.stderr))
            self.assertIn(needle, proc.stderr, args)

    def test_shell_requires_a_terminal(self):
        # Piped (as here) the shell must refuse cleanly, never block.
        proc = run_cli("shell")
        self.assertEqual(proc.returncode, 1)
        self.assertEqual(proc.stdout, "")
        self.assertIn("Error: 'shell' needs an interactive terminal", proc.stderr)

        # Global flags alone must not open the shell in scripts either.
        for flag in ("--quiet", "-v"):
            proc = run_cli(flag)
            self.assertEqual(proc.returncode, 1, flag)
            self.assertIn("Usage:", proc.stderr, flag)

        proc = run_cli("shell", "--help")
        self.assertEqual(proc.returncode, 0)
        self.assertIn("KEYS:", proc.stdout)
        self.assertIn("interactive terminal", proc.stdout)

    def test_version_is_one_line(self):
        for form in (["version"], ["--version"]):
            proc = run_cli(*form)
            self.assertEqual(proc.returncode, 0)
            self.assertEqual(len(proc.stdout.strip().splitlines()), 1, proc.stdout)
            self.assertNotIn("Licence", proc.stdout)
        proc = run_cli("licenses")
        self.assertEqual(proc.returncode, 0)
        self.assertIn("Licences and third-party notices", proc.stdout)

    def test_completion_scripts(self):
        markers = {
            "bash": "complete -F _7zlaf_cli 7zlaf-cli",
            "zsh": "#compdef 7zlaf-cli",
            "fish": "complete -c 7zlaf-cli",
            "powershell": "Register-ArgumentCompleter -CommandName 7zlaf-cli",
        }
        for shell, marker in markers.items():
            proc = run_cli("completion", shell)
            self.assertEqual(proc.returncode, 0, shell)
            self.assertIn(marker, proc.stdout, shell)
            for expected_cmd in ("encode", "shell", "pack", "unpack", "rg-tag", "edit"):
                self.assertIn(expected_cmd, proc.stdout, (shell, expected_cmd))

    def test_quiet_verbose_and_round_trip(self):
        with tempfile.TemporaryDirectory() as tmp:
            wav = Path(tmp) / "tone.wav"
            enc = Path(tmp) / "tone.7zlaf"
            dec = Path(tmp) / "tone-decoded.wav"
            _write_wav(wav)

            proc = run_cli("--quiet", "encode", str(wav), str(enc),
                           "--title", "Test Tone")
            self.assertEqual(proc.returncode, 0, proc.stderr)
            self.assertEqual(proc.stdout, "")
            self.assertEqual(proc.stderr, "")

            # Overwrite protection still applies, as an I/O failure (exit 2).
            proc = run_cli("encode", str(wav), str(enc))
            self.assertEqual(proc.returncode, 2)
            self.assertIn("Error: ", proc.stderr)
            self.assertIn("already exists", proc.stderr)

            proc = run_cli("info", str(enc))
            self.assertEqual(proc.returncode, 0, proc.stderr)
            self.assertIn("Container:  .7ZLAF v", proc.stdout)
            self.assertIn("Encoder:", proc.stdout)
            self.assertIn("Artwork:    none", proc.stdout)

            proc = run_cli("tags-read", str(enc))
            self.assertEqual(proc.returncode, 0, proc.stderr)
            self.assertIn("Title:   Test Tone", proc.stdout)
            self.assertIn("Artwork: none", proc.stdout)
            self.assertNotIn("(, )", proc.stdout)

            proc = run_cli("-v", "decode", str(enc), str(dec))
            self.assertEqual(proc.returncode, 0, proc.stderr)
            self.assertIn("verbose: decode", proc.stderr)

            with wave.open(str(wav)) as a, wave.open(str(dec)) as b:
                self.assertEqual(a.readframes(a.getnframes()),
                                 b.readframes(b.getnframes()))

            proc = run_cli("verify", str(wav), "--json")
            self.assertEqual(proc.returncode, 0, proc.stderr)
            self.assertTrue(json.loads(proc.stdout)["bit_exact"])

            proc = run_cli("--headless-playback-test", str(enc), "--sink", "null")
            self.assertEqual(proc.returncode, 0, proc.stderr)
            self.assertEqual(json.loads(proc.stdout)["status"], "ok")

            proc = run_cli("info", str(Path(tmp) / "missing.7zlaf"))
            self.assertEqual(proc.returncode, 2)
            self.assertTrue(proc.stderr.startswith("Error: "), proc.stderr)


if __name__ == "__main__":
    unittest.main()
