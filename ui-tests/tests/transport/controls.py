"""Transport control helpers (Previous / Play-Pause / Stop / Next)."""

from __future__ import annotations

from dataclasses import dataclass

TRANSPORT_IDS = {
    "previous": "StudioShell::transport-previous",
    "play_pause": "StudioShell::transport-play-pause",
    "stop": "StudioShell::transport-stop",
    "next": "StudioShell::transport-next",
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

    def stop(self) -> None:
        self._find(TRANSPORT_IDS["stop"]).invoke_accessible_default_action()

    def next(self) -> None:
        self._find(TRANSPORT_IDS["next"]).invoke_accessible_default_action()
