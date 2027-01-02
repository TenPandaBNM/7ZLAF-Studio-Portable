from pathlib import Path
import json
import sys
import unittest

SCRIPTS_DIR = Path(__file__).resolve().parent.parent.parent / "scripts"
if str(SCRIPTS_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPTS_DIR))

from sync_changelog import (
    CHANGELOG_JSON,
    commit_dates_equivalent,
    extract_history,
    load_changelog_history,
    normalize_commit_date,
    render_page,
)


class ChangelogGenerationTests(unittest.TestCase):
    def test_normalize_commit_date_maps_utc_offset_to_z(self):
        self.assertEqual(normalize_commit_date("2026-12-01T01:22:49+00:00"), "2026-12-01T01:22:49Z")
        self.assertEqual(normalize_commit_date("2026-12-01T01:22:49-00:00"), "2026-12-01T01:22:49Z")
        self.assertEqual(normalize_commit_date("2026-12-01T01:22:49Z"), "2026-12-01T01:22:49Z")
        self.assertEqual(normalize_commit_date("2026-12-01T02:22:49+01:00"), "2026-12-01T02:22:49+01:00")

    def test_commit_dates_equivalent_treats_z_and_plus_zero_as_same(self):
        self.assertTrue(commit_dates_equivalent("2026-12-01T01:22:49Z", "2026-12-01T01:22:49+00:00"))
        self.assertTrue(commit_dates_equivalent("2026-12-01T01:22:49+00:00", "2026-12-01T01:22:49Z"))
        self.assertTrue(commit_dates_equivalent("2026-12-01T02:22:49+01:00", "2026-12-01T01:22:49Z"))
        self.assertFalse(commit_dates_equivalent("2026-12-01T01:22:49Z", "2026-12-01T01:22:50Z"))

    def test_extracts_json_history_without_executing_application(self):
        entry = {"version": "v1", "date": "", "title": "First", "benchmark": "Original", "changes": ["One change"]}
        source = json.dumps([entry])
        history = extract_history(source)
        self.assertEqual(history[0]["version"], "v1")
        self.assertEqual(history[0]["changes"], ("One change",))
        self.assertEqual(history[0]["highlights"], ("One change",))

    def test_rejects_missing_empty_or_invalid_notes(self):
        for source in (
            "pass",
            "[]",
            '[{"version": "v1"}]',
            '{"windows": [], "linux": []}',
            "CHANGELOG_DATA = ()",
        ):
            with self.subTest(source=source), self.assertRaises((ValueError, TypeError, json.JSONDecodeError)):
                extract_history(source)

    def test_bundled_changelog_history_json_loads(self):
        self.assertTrue(CHANGELOG_JSON.is_file(), f"missing {CHANGELOG_JSON}")
        windows, linux = load_changelog_history()
        self.assertGreaterEqual(len(windows), 1)
        self.assertGreaterEqual(len(linux), 1)
        self.assertEqual(windows[0]["version"], "v5.37")
        for entry in windows:
            self.assertIn("date", entry)
            self.assertTrue(entry["changes"])
            self.assertEqual(entry["changes"], entry["highlights"])

    def test_page_preserves_all_notes_and_escapes_rich_text(self):
        history = ({"version": "v1", "title": "Title <tag>", "benchmark": "Size & speed", "changes": ("First", "<script>not executable</script>")},)
        page = render_page("abc123", "2026-12-01", [("Windows", history), ("Linux", history)], ())
        self.assertEqual(page.count("<h3>"), 2)
        self.assertEqual(page.count("<li>"), 4)
        self.assertIn("Master build source: abc123", page)
        self.assertIn("Size &amp; speed", page)
        self.assertIn("&lt;script&gt;", page)
        self.assertNotIn("<script>", page)

    def test_preview_history_is_included_and_escaped(self):
        page = render_page("abc123", "2026-12-01", [], (("beta <2>", ("A & B",)),))
        self.assertIn("Release candidate and Experimental Qt preview test builds", page)
        self.assertIn("<h3>beta &lt;2&gt;</h3>", page)
        self.assertIn("<li>A &amp; B</li>", page)
        self.assertLess(page.index("beta &lt;2&gt;"), page.index("Master build source"))

    def test_default_preview_history_includes_beta6_and_preserves_prior_builds(self):
        page = render_page("abc123", "2026-12-01", [])
        self.assertIn("beta 2 media hotfix 1 (0077a76)", page)
        self.assertIn("beta 1 (b2fb48c)", page)
        self.assertIn("beta 3 (3924233)", page)
        self.assertIn("0.0.6.0 beta 4", page)
        self.assertIn("0.0.6.0 beta 5", page)
        self.assertIn("0.0.6.0 beta 6", page)
        self.assertIn("0.0.6.0 beta 7", page)
        self.assertIn("0.0.6.0-rc1", page)
        self.assertIn("<h3>0.0.7.0-b4</h3>", page)
        self.assertIn("<h3>0.0.7.0-b3</h3>", page)
        self.assertIn("<h3>0.0.7.0-b2</h3>", page)
        self.assertIn("<h3>0.0.7.0-b1</h3>", page)
        self.assertIn("<h3>0.0.6.2-b5</h3>", page)
        self.assertIn("<h3>0.0.6.2-b4</h3>", page)
        self.assertIn("<h3>0.0.6.2-b3</h3>", page)
        self.assertIn("<h3>0.0.6.2-b2</h3>", page)
        self.assertIn("<h3>0.0.6.2-b1</h3>", page)
        self.assertIn("<h3>0.0.6.1</h3>", page)
        self.assertNotIn("0.0.6.1-beta" "9", page)
        self.assertIn("0.0.6.1-beta8", page)
        self.assertIn("0.0.6.1-beta7", page)
        self.assertIn("0.0.6.1-beta6", page)
        self.assertIn("0.0.6.1-beta4", page)
        self.assertIn("0.0.6.1-beta3", page)
        self.assertIn("0.0.6.1-beta2-cpp", page)
        self.assertIn("0.0.6.1-beta1-cpp", page)
        self.assertLess(page.index("<h3>0.0.7.0-b4</h3>"), page.index("<h3>0.0.7.0-b3</h3>"))
        self.assertLess(page.index("<h3>0.0.7.0-b3</h3>"), page.index("<h3>0.0.7.0-b2</h3>"))
        self.assertLess(page.index("<h3>0.0.7.0-b2</h3>"), page.index("<h3>0.0.7.0-b1</h3>"))
        self.assertLess(page.index("<h3>0.0.7.0-b1</h3>"), page.index("<h3>0.0.6.2-b5</h3>"))
        self.assertLess(page.index("<h3>0.0.6.2-b5</h3>"), page.index("<h3>0.0.6.2-b4</h3>"))
        self.assertLess(page.index("<h3>0.0.6.2-b4</h3>"), page.index("<h3>0.0.6.2-b3</h3>"))
        self.assertLess(page.index("<h3>0.0.6.2-b3</h3>"), page.index("<h3>0.0.6.2-b2</h3>"))
        self.assertLess(page.index("<h3>0.0.6.2-b2</h3>"), page.index("<h3>0.0.6.2-b1</h3>"))
        self.assertLess(page.index("<h3>0.0.6.2-b1</h3>"), page.index("<h3>0.0.6.1</h3>"))
        self.assertLess(page.index("<h3>0.0.6.1</h3>"), page.index("<h3>0.0.6.1-beta8</h3>"))
        self.assertLess(page.index("0.0.6.1-beta8"), page.index("0.0.6.1-beta7"))
        self.assertLess(page.index("0.0.6.1-beta7"), page.index("0.0.6.1-beta6"))
        self.assertLess(page.index("0.0.6.1-beta6"), page.index("0.0.6.1-beta5"))
        self.assertLess(page.index("0.0.6.1-beta5"), page.index("0.0.6.1-beta4"))
        self.assertLess(page.index("0.0.6.1-beta4"), page.index("0.0.6.1-beta3"))
        self.assertLess(page.index("0.0.6.1-beta3"), page.index("0.0.6.1-beta2-cpp"))
        self.assertLess(page.index("0.0.6.1-beta2-cpp"), page.index("0.0.6.1-beta1-cpp"))
        self.assertLess(page.index("0.0.6.1-beta1-cpp"), page.index("0.0.6.0-rc1"))
        self.assertLess(page.index("0.0.6.0-rc1"), page.index("0.0.6.0 beta 7"))
        self.assertLess(page.index("0.0.6.0 beta 7"), page.index("0.0.6.0 beta 6"))
        self.assertLess(page.index("0.0.6.0 beta 6"), page.index("0.0.6.0 beta 5"))
        self.assertLess(page.index("0.0.6.0 beta 5"), page.index("0.0.6.0 beta 4"))
        self.assertLess(page.index("0.0.6.0 beta 4"), page.index("beta 3 (3924233)"))


if __name__ == "__main__":
    unittest.main()
