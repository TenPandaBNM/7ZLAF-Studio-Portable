"""Live Slint UI E2E tests for Round 4 V6 Library tree, New playlist chrome,
Album-mode scrubber toggles, and Full screen transport continuity.
"""

from __future__ import annotations

import json
import os
from pathlib import Path
from typing import Iterable

import pytest

pytestmark = pytest.mark.requires_aut

_LIBRARY_TREE_ITEMS = ("Music", "Album", "Artist", "Genre", "Playlist")


def _find_buttons(root: object, label: str) -> list[object]:
    import slint_testing

    return list(
        root.query_descendants()
        .match_accessible_role(slint_testing.AccessibleRole.Button)
        .match_accessible_label(label)
        .find_all()
    )


def _find_button_by_labels(root: object, labels: Iterable[str]) -> object | None:
    for label in labels:
        matches = _find_buttons(root, label)
        if matches:
            return matches[0]
    return None


def _find_elements_containing(root: object, needle: str) -> list[str]:
    """Return descriptions of any live accessibility elements containing ``needle``."""
    import slint_testing

    low = needle.lower()
    hits: list[str] = []
    for elem in root.query_descendants().find_all():
        for attr in (
            "accessible_label",
            "accessible_description",
            "accessible_value",
            "accessible_placeholder_text",
        ):
            try:
                val = getattr(elem, attr, None)
            except slint_testing.RequestError:
                continue
            if isinstance(val, str) and low in val.lower():
                role = getattr(elem, "accessible_role", None)
                elem_id = getattr(elem, "id", "")
                hits.append(f"{attr}={val!r} role={role} id={elem_id!r}")
                break
    return hits


def _find_scrubber_toggle_buttons(root: object) -> tuple[object, object] | None:
    """Locate the ``Track`` and ``Album`` toggle pill buttons inside the scrubber.

    Disambiguates the scrubber's ``Album`` button from the sidebar ``TreeSubNav``
    ``Album`` button by searching inside ``AlbumTrackScrubber`` first and then
    falling back to horizontal row alignment with the ``Track`` button.
    """
    import slint_testing

    scrubber = root.query_descendants().match_type_name("AlbumTrackScrubber").find_first()
    if scrubber is not None:
        track_btns = _find_buttons(scrubber, "Track")
        album_btns = _find_buttons(scrubber, "Album")
        if track_btns and album_btns:
            return (track_btns[0], album_btns[0])

    # Fallback: match Track/Album buttons on the same horizontal row, avoiding sidebar TreeSubNav.
    track_candidates = _find_buttons(root, "Track")
    album_candidates = _find_buttons(root, "Album")
    if not track_candidates or not album_candidates:
        return None

    for track_btn in track_candidates:
        try:
            tpos = track_btn.absolute_position
        except slint_testing.RequestError:
            continue
        for album_btn in album_candidates:
            try:
                apos = album_btn.absolute_position
            except slint_testing.RequestError:
                continue
            if abs(apos.y - tpos.y) <= 12.0 and apos.x > tpos.x:
                return (track_btn, album_btn)

    return None


def _invoke_button(button: object, description: str) -> None:
    """Invoke a button via accessibility default action, with pointer click fallback."""
    import slint_testing

    try:
        button.invoke_accessible_default_action()
    except slint_testing.RequestError as exc:
        pytest.fail(f"Button {description!r} did not accept default accessible action: {exc}")


def test_v6_library_tree_and_new_playlist_chrome(window: object) -> None:
    """Verify V6 Library tree sub-items, Organise menu, New playlist, and no 'Create playlist'."""
    import slint_testing

    root = window.root_element

    # Wait for initial shell render and assert zero legacy "Create playlist" labels exist anywhere.
    slint_testing.wait_until(
        lambda: len(_find_buttons(root, "Music")) > 0,
        timeout=10.0,
        message="Library tree 'Music' button to appear",
    )
    stale_hits = _find_elements_containing(root, "Create playlist")
    assert not stale_hits, (
        f"Unexpected 'Create playlist' element(s) found in live accessibility tree: {stale_hits}"
    )

    # All 5 Library tree sub-items must be present with Button role and invokable.
    for item in _LIBRARY_TREE_ITEMS:
        matches = _find_buttons(root, item)
        assert matches, f"Missing Library tree sub-item button: {item!r}"
        btn = matches[0]
        assert btn.accessible_role == slint_testing.AccessibleRole.Button
        _invoke_button(btn, f"Library tree -> {item}")

    # Return cleanly to the default Library Music sub-view.
    music_btn = _find_buttons(root, "Music")[0]
    _invoke_button(music_btn, "Library tree -> Music (reset)")

    # Verify search input is reachable, accepts typed query text, shows empty search state, and Clear search button works.
    search_inputs = [
        elem
        for elem in root.query_descendants().find_all()
        if getattr(elem, "accessible_label", None) == "Search library or queue"
    ]
    assert search_inputs, "Missing 'Search library or queue' TextInput"
    search_input = search_inputs[0]
    search_input.single_click(slint_testing.PointerEventButton.Left)
    for ch in "Messy":
        window.dispatch_event(slint_testing.KeyPressedEvent(ch))
        window.dispatch_event(slint_testing.KeyReleasedEvent(ch))
    clear_btn = slint_testing.wait_until(
        lambda: _find_button_by_labels(root, ("Clear search",)),
        timeout=5.0,
        message="'Clear search' button after entering search text",
    )
    assert clear_btn.accessible_enabled is not False, "'Clear search' button is disabled"
    slint_testing.wait_until(
        lambda: _find_elements_containing(root, 'No tracks match "Messy"'),
        timeout=5.0,
        message="Music search empty state for 'Messy'",
    )
    _invoke_button(clear_btn, "Clear search")

    # Verify Playlist sub-view shows dedicated Playlists controls (never reuses album grid).
    playlist_btn = _find_buttons(root, "Playlist")[0]
    _invoke_button(playlist_btn, "Library tree -> Playlist")
    slint_testing.wait_until(
        lambda: _find_button_by_labels(root, ("Load playlist file", "Load playlist...")),
        timeout=5.0,
        message="Dedicated Playlist view controls",
    )
    _invoke_button(music_btn, "Library tree -> Music (post-playlist)")

    # Organise menu button must be present and toggleable.
    organise_btns = _find_buttons(root, "Organise menu")
    assert organise_btns, "Missing 'Organise menu' button"
    organise_btn = organise_btns[0]
    assert organise_btn.accessible_role == slint_testing.AccessibleRole.Button
    _invoke_button(organise_btn, "Organise menu (open)")
    # Close popover back cleanly.
    organise_btn = slint_testing.wait_until(
        lambda: _find_button_by_labels(root, ("Organise menu",)),
        timeout=5.0,
        message="'Organise menu' button to remain reachable while popover is open",
    )
    _invoke_button(organise_btn, "Organise menu (close)")

    # New playlist button must be present, enabled, and clickable.
    new_playlist_btns = _find_buttons(root, "New playlist")
    assert new_playlist_btns, "Missing 'New playlist' button"
    new_playlist_btn = new_playlist_btns[0]
    assert new_playlist_btn.accessible_role == slint_testing.AccessibleRole.Button
    assert new_playlist_btn.accessible_enabled is not False, "'New playlist' button is disabled"
    new_playlist_btn.single_click(slint_testing.PointerEventButton.Left)

    # Re-verify zero elements contain "Create playlist" after exercising toolbar chrome.
    stale_after = _find_elements_containing(root, "Create playlist")
    assert not stale_after, (
        f"Unexpected 'Create playlist' element(s) after chrome interaction: {stale_after}"
    )


def test_v6_album_mode_playback_and_fullscreen(studio_binary: Path, tmp_path: Path) -> None:
    """Launch a real .7ZLAF v6 6-track album session, toggle Track/Album, and cycle Full screen."""
    import slint_testing

    settings_file = tmp_path / "ui_test_album_mode_settings.json"
    settings_file.write_text(
        json.dumps({"setup/initial_setup_completed": True}),
        encoding="utf-8",
    )

    env = os.environ.copy()
    env["ZLAF_SCREENSHOT_SETTINGS"] = str(settings_file)
    env["ZLAF_SCREENSHOT_PAGE"] = "v6-album-mode"
    env["ZLAF_SCREENSHOT_LIBRARY_MODE"] = "album-mode"
    # Ensure no snapshot output path is set so the application stays open for interactive testing.
    env.pop("ZLAF_SCREENSHOT_OUT", None)

    with slint_testing.Application([str(studio_binary)], env=env) as application:
        window = getattr(application, "first_window", None)
        assert window is not None, "Application launched in v6-album-mode but first_window was None"
        root = window.root_element

        # Wait for the 6-track .7ZLAF v6 album container fixture to populate the scrubber pills.
        track_btn, album_btn = slint_testing.wait_until(
            lambda: _find_scrubber_toggle_buttons(root),
            timeout=15.0,
            message="Track/Album toggle pill buttons in AlbumTrackScrubber",
        )
        assert track_btn.accessible_role == slint_testing.AccessibleRole.Button
        assert album_btn.accessible_role == slint_testing.AccessibleRole.Button

        # Toggle Track mode, then back to Album mode.
        _invoke_button(track_btn, "Scrubber toggle -> Track")
        _, album_btn_after = slint_testing.wait_until(
            lambda: _find_scrubber_toggle_buttons(root),
            timeout=5.0,
            message="Scrubber toggle buttons after switching to Track mode",
        )
        _invoke_button(album_btn_after, "Scrubber toggle -> Album")

        # Enter Full screen.
        full_screen_btn = slint_testing.wait_until(
            lambda: _find_button_by_labels(root, ("Full screen",)),
            timeout=5.0,
            message="'Full screen' button",
        )
        assert full_screen_btn.accessible_role == slint_testing.AccessibleRole.Button
        _invoke_button(full_screen_btn, "Full screen")

        # Verify Full screen overlay opened with "Exit full screen" and V6 transport controls intact.
        exit_fs_btn = slint_testing.wait_until(
            lambda: _find_button_by_labels(root, ("Exit full screen",)),
            timeout=5.0,
            message="'Exit full screen' button after entering Full screen",
        )
        assert exit_fs_btn.accessible_role == slint_testing.AccessibleRole.Button

        play_or_pause = _find_button_by_labels(root, ("Play", "Pause"))
        assert play_or_pause is not None, "Missing V6 Play/Pause transport button in Full screen"
        for label in ("Previous track", "Stop", "Next track"):
            assert _find_button_by_labels(root, (label,)) is not None, (
                f"Missing V6 {label!r} transport button in Full screen"
            )

        # Exit Full screen cleanly (pointer click fallback if accessible-action-default is absent).
        try:
            exit_fs_btn.invoke_accessible_default_action()
        except slint_testing.RequestError:
            exit_fs_btn.single_click(slint_testing.PointerEventButton.Left)

        # Verify normal chrome ("Full screen" button) returned cleanly.
        slint_testing.wait_until(
            lambda: _find_button_by_labels(root, ("Full screen",)),
            timeout=5.0,
            message="'Full screen' button to reappear after exiting Full screen",
        )


def _find_buttons_by_prefix(root: object, prefix: str) -> list[object]:
    import slint_testing

    low = prefix.lower()
    hits: list[object] = []
    for elem in (
        root.query_descendants()
        .match_accessible_role(slint_testing.AccessibleRole.Button)
        .find_all()
    ):
        try:
            label = getattr(elem, "accessible_label", None)
        except slint_testing.RequestError:
            continue
        if isinstance(label, str) and label.lower().startswith(low):
            hits.append(elem)
    return hits


def test_v6_visualizer_and_all_pages_chrome(window: object) -> None:
    """Verify Right-Rail Visualiser card, all workspace pages, Settings 9th Developer tab, and About."""
    import slint_testing

    from tests.pages.studio_pages import StudioPages

    root = window.root_element
    pages = StudioPages(root)

    # Wait for initial Library page (Page 0) and confirm Right-Rail "Visualiser" card is present.
    slint_testing.wait_until(
        lambda: _find_elements_containing(root, "Visualiser"),
        timeout=10.0,
        message="Right-Rail 'Visualiser' card on Library page",
    )

    # Step through all workspace pages (Queue, CD ripper, Single track, Batch converter, Metadata).
    for page_key in ("queue", "cd_ripper", "single_track", "batch", "metadata"):
        opened = pages.open(page_key)
        assert opened is not None, f"Failed to open workspace page {page_key!r}"

    # Verify enabled V6 GlassButton chrome on Library page (e.g. Organise menu & New playlist).
    assert pages.open("player") is not None
    for label in ("Organise menu", "New playlist"):
        btns = _find_buttons(root, label)
        assert btns, f"Missing V6 GlassButton {label!r}"
        assert btns[0].accessible_enabled is not False, f"V6 GlassButton {label!r} is disabled"

    # Open Settings and quad-tap "Version: ..." within 2.5s to unlock the 9th Developer tab.
    assert pages.open("settings") is not None
    version_btns = slint_testing.wait_until(
        lambda: _find_buttons_by_prefix(root, "Version:"),
        timeout=5.0,
        message="'Version:' button inside Settings",
    )
    version_btn = version_btns[0]
    for _ in range(4):
        version_btn.single_click(slint_testing.PointerEventButton.Left)

    dev_tab = slint_testing.wait_until(
        lambda: _find_button_by_labels(root, ("Developer",)),
        timeout=5.0,
        message="9th Settings 'Developer' tab after quad-tapping Version label",
    )
    assert dev_tab.accessible_enabled is not False, "'Developer' Settings tab is disabled"
    _invoke_button(dev_tab, "Settings -> Developer")

    # Confirm Developer options heading renders cleanly.
    slint_testing.wait_until(
        lambda: _find_elements_containing(root, "Developer options"),
        timeout=5.0,
        message="'Developer options' section on 9th Settings tab",
    )

    # Open About dialog from Settings footer and verify enabled Close button.
    about_btn = slint_testing.wait_until(
        lambda: _find_button_by_labels(root, ("About 7ZLAF Studio",)),
        timeout=5.0,
        message="'About 7ZLAF Studio' button in Settings footer",
    )
    assert about_btn.accessible_enabled is not False, "'About 7ZLAF Studio' button is disabled"
    about_btn.single_click(slint_testing.PointerEventButton.Left)

    slint_testing.wait_until(
        lambda: _find_elements_containing(root, "About 7ZLAF Studio"),
        timeout=5.0,
        message="About 7ZLAF Studio dialog to appear",
    )
    close_btns = _find_buttons(root, "Close")
    assert close_btns, "Missing 'Close' button in About dialog"
    assert close_btns[-1].accessible_enabled is not False, "About dialog 'Close' button is disabled"
    close_btns[-1].single_click(slint_testing.PointerEventButton.Left)

