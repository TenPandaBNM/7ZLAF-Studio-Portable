"""Transport control helpers (Previous / Play-Pause / Next).

Ids are placeholders for the Slint Player / Mini Player chrome.
"""

from __future__ import annotations

from dataclasses import dataclass

TRANSPORT_IDS = {
    "previous": "StudioWindow::transport-previous",
    "play_pause": "StudioWindow::transport-play-pause",
    "next": "StudioWindow::transport-next",
}


@dataclass(frozen=True)
class TransportControls:
    root: object

    def _find(self, element_id: str) -> object:
        return self.root.query_descendants().match_id(element_id).find_first()

    def previous(self) -> None:
        self._find(TRANSPORT_IDS["previous"]).invoke_accessible_default_action()

    def play_pause(self) -> None:
        self._find(TRANSPORT_IDS["play_pause"]).invoke_accessible_default_action()

    def next(self) -> None:
        self._find(TRANSPORT_IDS["next"]).invoke_accessible_default_action()
