"""Page helpers for sidebar navigation (Stage, Player, CD Ripper, Tags, Settings).

Element ids below are placeholders aligned with the planned Slint shell; update
them when ``apps/studio/slint`` lands stable ``match_id`` names.
"""

from __future__ import annotations

from dataclasses import dataclass

# Planned accessible / debug ids (Phase 0 shell). Adjust when the UI scaffold lands.
PAGE_IDS = {
    "stage": "StudioWindow::page-stage",
    "player": "StudioWindow::page-player",
    "cd_ripper": "StudioWindow::page-cd-ripper",
    "tags": "StudioWindow::page-tags",
    "settings": "StudioWindow::page-settings",
}

SIDEBAR_IDS = {
    "stage": "StudioWindow::nav-stage",
    "player": "StudioWindow::nav-player",
    "cd_ripper": "StudioWindow::nav-cd-ripper",
    "tags": "StudioWindow::nav-tags",
    "settings": "StudioWindow::nav-settings",
}


@dataclass(frozen=True)
class StudioPages:
    """Thin wrapper so tests can grow without rewriting fixtures."""

    root: object

    def _find(self, element_id: str) -> object:
        query = self.root.query_descendants().match_id(element_id)
        return query.find_first()

    def open(self, page: str) -> object:
        nav_id = SIDEBAR_IDS[page]
        page_id = PAGE_IDS[page]
        nav = self._find(nav_id)
        nav.invoke_accessible_default_action()
        return self._find(page_id)
