"""Transport control smoke — skips until a Slint AUT binary is available."""

from __future__ import annotations

import pytest

from tests.transport.controls import TRANSPORT_IDS, TransportControls

pytestmark = pytest.mark.requires_aut


def test_transport_controls_present(window: object) -> None:
    root = window.root_element
    transport = TransportControls(root)
    for key, element_id in TRANSPORT_IDS.items():
        found = root.query_descendants().match_id(element_id).find_first()
        assert found is not None, f"missing transport control {key} ({element_id})"
    # Exercise default accessible actions (safe no-ops on an empty queue).
    transport.play_pause()
    transport.stop()
