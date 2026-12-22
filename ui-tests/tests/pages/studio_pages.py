"""Page helpers for sidebar navigation and Settings in StudioShell."""

from __future__ import annotations

from dataclasses import dataclass

PAGE_IDS = {
    "player": "StudioShell::page-player",
    "queue": "StudioShell::page-queue",
    "cd_ripper": "StudioShell::page-cd-ripper",
    "single_track": "StudioShell::page-single-track",
    "batch": "StudioShell::page-batch",
    "metadata": "StudioShell::page-metadata",
    "settings": "StudioShell::page-settings",
}

SIDEBAR_IDS = {
    "player": "StudioShell::nav-player",
    "queue": "StudioShell::nav-queue",
    "cd_ripper": "StudioShell::nav-cd-ripper",
    "single_track": "StudioShell::nav-single-track",
    "batch": "StudioShell::nav-batch",
    "metadata": "StudioShell::nav-metadata",
    "settings": "StudioShell::nav-settings",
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
        assert nav is not None, f"missing navigation control for {page} ({nav_id})"
        nav.invoke_accessible_default_action()
        return self._find(page_id)
