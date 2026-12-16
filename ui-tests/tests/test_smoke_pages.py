"""Sidebar page smoke — skips until a Slint AUT binary is available."""

from __future__ import annotations

import pytest

from tests.pages.studio_pages import PAGE_IDS, SIDEBAR_IDS, StudioPages

pytestmark = pytest.mark.requires_aut


@pytest.mark.parametrize("page", sorted(PAGE_IDS))
def test_sidebar_page_reachable(window: object, page: str) -> None:
    root = window.root_element
    pages = StudioPages(root)
    # Ensure nav + page ids are discoverable once the shell exposes them.
    assert SIDEBAR_IDS[page]
    opened = pages.open(page)
    assert opened is not None
