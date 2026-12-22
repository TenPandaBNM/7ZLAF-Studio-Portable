"""Shared fixtures for Slint UI smoke tests.

When the Slint Studio binary is not built yet, AUT-backed fixtures skip so
packaging/auth smoke can still prove ``uv sync`` + ``slint_testing`` import.
"""

from __future__ import annotations

import json
import os
import sys
from collections.abc import Iterator
from pathlib import Path

import pytest

REPO_ROOT = Path(__file__).resolve().parents[2]
UI_TESTS_DIR = Path(__file__).resolve().parents[1]
SCREENSHOT_DIR = UI_TESTS_DIR / "screenshots"

# Preferred override for local/CI once Phase 0 Slint scaffold lands.
_ENV_BIN = "ZLAF_STUDIO_UI_TEST_BIN"


def _candidate_binaries() -> list[Path]:
    override = os.environ.get(_ENV_BIN, "").strip()
    names = (
        ("7ZLAF-Studio.exe", "7ZLAF-Studio")
        if sys.platform == "win32"
        else ("7ZLAF-Studio",)
    )
    roots = [
        REPO_ROOT / "build-slint",
        REPO_ROOT / "build-slint" / "Debug",
        REPO_ROOT / "build-slint" / "Release",
        REPO_ROOT / "build",
        REPO_ROOT / "build" / "Debug",
        REPO_ROOT / "build" / "Release",
        REPO_ROOT / "out" / "build",
    ]
    found: list[Path] = []
    if override:
        found.append(Path(override))
    for root in roots:
        for name in names:
            found.append(root / name)
    return found


def resolve_studio_binary() -> Path | None:
    for candidate in _candidate_binaries():
        if candidate.is_file():
            return candidate
    return None


@pytest.fixture(scope="session")
def studio_binary() -> Path:
    """Path to a Slint-built Studio with system-testing enabled, or skip."""
    binary = resolve_studio_binary()
    if binary is None:
        pytest.skip(
            f"Slint Studio binary not found (set {_ENV_BIN} or build "
            "`--ui slint` with SLINT_FEATURE_SYSTEM_TESTING=ON)."
        )
    return binary


@pytest.fixture
def app(studio_binary: Path, tmp_path: Path) -> Iterator[object]:
    """Launch a fresh Studio instance for each AUT-backed test."""
    import slint_testing

    settings_file = tmp_path / "ui_test_settings.json"
    settings_file.write_text(json.dumps({"setup/initial_setup_completed": True}), encoding="utf-8")
    env = {**os.environ, "ZLAF_SCREENSHOT_SETTINGS": str(settings_file)}
    with slint_testing.Application([str(studio_binary)], env=env) as application:
        yield application


@pytest.fixture
def window(app: object, request: pytest.FixtureRequest) -> Iterator[object]:
    """First window of the AUT; grab a PNG on failure when possible."""
    first = getattr(app, "first_window", None)
    if first is None:
        pytest.fail("Application launched but first_window was None")
    yield first

    report = getattr(request.node, "report_call", None)
    if report is not None and report.failed:
        SCREENSHOT_DIR.mkdir(exist_ok=True)
        path = SCREENSHOT_DIR / f"{request.node.name}.png"
        try:
            path.write_bytes(first.grab_window_as_png())
        except Exception as error:  # pragma: no cover - best-effort debug aid
            print(f"Could not grab a screenshot: {error}")


@pytest.hookimpl(wrapper=True)
def pytest_runtest_makereport(item: pytest.Item, call: pytest.CallInfo):
    report = yield
    setattr(item, f"report_{report.when}", report)
    return report
