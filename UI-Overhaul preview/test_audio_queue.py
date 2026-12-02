import tempfile
import unittest
from pathlib import Path

from audio_queue import AudioQueue


class AudioQueueTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name)
        self.queue = AudioQueue()

    def file(self, name):
        path = self.root / name
        path.touch()
        return path

    def test_folder_adds_supported_files_in_natural_order_without_duplicates(self):
        files = [self.file(name) for name in ("Track 10.FLAC", "Track 2.wav", "Track 1.7zlaf", "notes.txt")]
        self.assertEqual(self.queue.add_folder(self.root), 3)
        self.assertEqual([path.name for path in self.queue.paths], ["Track 1.7zlaf", "Track 2.wav", "Track 10.FLAC"])
        self.assertEqual(self.queue.add_files([files[0], files[1]]), 0)
        self.assertEqual(len(self.queue.paths), 3)

    def test_invalid_files_fail_without_partially_adding(self):
        valid = self.file("valid.wav")
        unsupported = self.file("notes.txt")
        with self.assertRaises(ValueError):
            self.queue.add_files([valid, unsupported])
        self.assertEqual(self.queue.paths, ())
        with self.assertRaises(FileNotFoundError):
            self.queue.add_files([valid, self.root / "missing.mp3"])
        self.assertEqual(self.queue.paths, ())
        with self.assertRaises(NotADirectoryError):
            self.queue.add_folder(self.root / "missing")

    def test_remove_and_clear_allow_readding_tracks(self):
        first = self.file("first.flac")
        second = self.file("second.mp3")
        self.queue.add_files([first, second])
        with self.assertRaises(IndexError):
            self.queue.remove([0, 2])
        self.assertEqual(self.queue.paths, (first, second))
        self.queue.remove([0])
        self.assertEqual(self.queue.paths, (second,))
        self.assertEqual(self.queue.add_files([first]), 1)
        self.queue.clear()
        self.assertEqual(self.queue.paths, ())
        self.assertEqual(self.queue.add_files([second]), 1)


    def test_cd_track_items_mix_with_files_prevent_duplicates_and_remove_by_device(self):
        first = self.file("local.wav")
        self.queue.add_files([first])
        toc = {"device": "E:", "leadout_lba": 1000, "tracks": []}
        tracks = [
            {"track": 1, "start_lba": 0, "sectors": 150, "duration": 2.0, "is_audio": True, "title": "CD One"},
            {"track": 2, "start_lba": 150, "sectors": 150, "duration": 2.0, "is_audio": False, "title": "Data Track"},
        ]
        added, items = self.queue.add_cd_tracks(toc, tracks, metadata={"artist": "Artist", "album": "Album"}, artwork=b"art")
        self.assertEqual(added, 1)
        self.assertEqual(len(items), 1)
        self.assertTrue(self.queue.has_cd_tracks())
        self.assertEqual(items[0].artist, "Artist")
        added_dup, items_dup = self.queue.add_cd_tracks(toc, tracks)
        self.assertEqual(added_dup, 0)
        self.assertEqual(len(items_dup), 1)
        self.assertEqual(len(self.queue.paths), 2)
        self.assertEqual(self.queue.remove_cd_tracks("e:\\"), 1)
        self.assertFalse(self.queue.has_cd_tracks())
        self.assertEqual(self.queue.paths, (first,))

if __name__ == "__main__":
    unittest.main()
