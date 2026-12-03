from pathlib import Path
import unittest

from sync_changelog import extract_history, git, render_page


class ChangelogGenerationTests(unittest.TestCase):
    def test_extracts_data_without_executing_application(self):
        entry = {"version": "v1", "title": "First", "benchmark": "Original", "changes": ("One change",)}
        source = f'raise RuntimeError("Do not execute")\nclass Player:\n    CHANGELOG_DATA = ({entry!r},)\n'
        self.assertEqual(extract_history(source), (entry,))

    def test_rejects_missing_empty_or_invalid_notes(self):
        for source in ("pass", "CHANGELOG_DATA = ()", 'CHANGELOG_DATA = ({"version": "v1"},)', 'CHANGELOG_DATA = load_notes()'):
            with self.subTest(source=source), self.assertRaises((ValueError, TypeError)):
                extract_history(source)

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
        self.assertIn("Experimental Qt preview test builds", page)
        self.assertIn("<h3>beta &lt;2&gt;</h3>", page)
        self.assertIn("<li>A &amp; B</li>", page)
        self.assertLess(page.index("beta &lt;2&gt;"), page.index("Master build source"))

    def test_default_preview_history_includes_rc1_and_preserves_prior_builds(self):
        page = render_page("abc123", "2026-12-01", [])
        self.assertIn("Earlier UI review builds (9f2185a - 6679eed)", page)
        self.assertIn("0.0.6.0 beta 1 (b2fb48c)", page)
        self.assertIn("0.0.6.0 beta 2 (0064c18)", page)
        self.assertIn("beta 2 media hotfix 1 (0077a76)", page)
        self.assertIn("beta 3 (3924233)", page)
        self.assertIn("0.0.6.0 beta 4", page)
        self.assertIn("0.0.6.0 beta 5", page)
        self.assertIn("0.0.6.0 beta 6", page)
        self.assertIn("0.0.6.0 beta 7", page)
        self.assertIn("0.0.6.0-rc1", page)
        self.assertIn("Retires the legacy Tk/X11 classic player interface", page)
        self.assertIn("packages only the Qt interface over Tk-free Windows and Linux media/codec backends", page)
        self.assertNotIn("bundled classic player distinct", page)
        self.assertNotIn("describe the production player, not features connected in the experimental Qt preview", page)
        self.assertLess(page.index("0.0.6.0-rc1"), page.index("0.0.6.0 beta 7"))
        self.assertLess(page.index("0.0.6.0 beta 7"), page.index("0.0.6.0 beta 6"))
        self.assertLess(page.index("0.0.6.0 beta 6"), page.index("0.0.6.0 beta 5"))
        self.assertLess(page.index("0.0.6.0 beta 5"), page.index("0.0.6.0 beta 4"))
        self.assertLess(page.index("0.0.6.0 beta 4"), page.index("beta 3 (3924233)"))
        self.assertLess(page.index("beta 3 (3924233)"), page.index("beta 2 media hotfix 1 (0077a76)"))
        self.assertLess(page.index("beta 2 media hotfix 1 (0077a76)"), page.index("0.0.6.0 beta 2 (0064c18)"))
        self.assertLess(page.index("0.0.6.0 beta 2 (0064c18)"), page.index("0.0.6.0 beta 1 (b2fb48c)"))
        self.assertLess(page.index("0.0.6.0 beta 1 (b2fb48c)"), page.index("Earlier UI review builds (9f2185a - 6679eed)"))

    def test_bundled_full_changelog_matches_merged_master_and_qt_only_rc1(self):
        commit = git("rev-parse", "--verify", "origin/master^{commit}").strip()
        date = git("show", "-s", "--format=%cI", commit).strip()
        windows = extract_history(git("show", f"{commit}:windows/src/7zlaf_player.py"))
        linux = extract_history(git("show", f"{commit}:linux/7ZLAF_Studio_Portable/7zlaf_player.py"))
        histories = [("Windows and Linux release history", windows)] if windows == linux else [
            ("Windows release history", windows),
            ("Linux release history", linux),
        ]
        expected = render_page(commit, date, histories)
        bundled = Path(__file__).with_name("full-changelog.html").read_text(encoding="utf-8")
        self.assertEqual(bundled, expected)
        self.assertIn(f"Master build source: {commit}", bundled)
        self.assertIn("v5.37", bundled)
        self.assertIn("v1.0", bundled)
        self.assertNotIn("bundled classic player distinct", bundled)


if __name__ == "__main__":
    unittest.main()
