"""7zlaf-cli help, exit codes, quiet mode, and completion smoke tests."""

from __future__ import annotations

import os
from pathlib import Path
import subprocess
import unittest

REPO_ROOT = Path(__file__).resolve().parent.parent.parent
CLI = REPO_ROOT / "build" / ("7zlaf-cli.exe" if os.name == "nt" else "7zlaf-cli")


def run_cli(*args: str) -> subprocess.CompletedProcess[str]:
    return subprocess.run([str(CLI), *args], capture_output=True, text=True)


@unittest.skipUnless(CLI.is_file(), "build 7zlaf-cli first (python scripts/build.py)")
class CliUsabilityTests(unittest.TestCase):
    def test_top_level_help_documents_exit_codes_and_streams(self):
        proc = run_cli("--help")
        self.assertEqual(proc.returncode, 0, proc.stderr)
        out = proc.stdout
        self.assertIn("Exit codes", out)
        self.assertIn("stdout", out)
        self.assertIn("encode", out)
        self.assertIn("completion", out)

    def test_per_command_encode_help_has_examples(self):
        proc = run_cli("encode", "--help")
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertIn("Examples:", proc.stdout)
        self.assertIn("encode <in.wav>", proc.stdout)

    def test_unknown_command_exits_one(self):
        proc = run_cli("not-a-command")
        self.assertEqual(proc.returncode, 1)
        self.assertIn("Unknown command", proc.stderr)

    def test_completion_bash_is_non_empty(self):
        proc = run_cli("completion", "bash")
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertIn("_7zlaf_cli_completions", proc.stdout)
        self.assertIn("complete -F", proc.stdout)

    def test_completion_powershell_registers_completer(self):
        proc = run_cli("completion", "powershell")
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertIn("Register-ArgumentCompleter", proc.stdout)

    def test_global_quiet_strips_progress_from_budget_stderr(self):
        loud = run_cli("budget")
        quiet = run_cli("-q", "budget")
        self.assertEqual(loud.returncode, 0)
        self.assertEqual(quiet.returncode, 0)
        # budget normally emits no stderr; quiet must not add noise either
        self.assertEqual(quiet.stderr.strip(), "")


if __name__ == "__main__":
    unittest.main()