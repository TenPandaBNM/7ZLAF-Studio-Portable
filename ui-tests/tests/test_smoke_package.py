"""Auth / packaging smoke: proves slint-testing installs and imports."""

from __future__ import annotations


def test_slint_testing_imports() -> None:
    import slint_testing

    assert hasattr(slint_testing, "Application")
