import io
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import PIL.Image
from media_services import Cancellation, classic_core, convert_folder, lookup_conversion_metadata, read_v5_metadata
from test_media_services import write_wav


class ConversionArtworkTests(unittest.TestCase):
    def test_album_cover_and_common_metadata_reach_every_lossless_batch_output(self):
        core = classic_core()
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source, output = root / "Source", root / "Output"
            source.mkdir()
            original = {}
            for name in ("First", "Second"):
                original[name] = write_wav(source / f"{name}.wav", 1024)
            image = PIL.Image.new("RGB", (8, 8), "green")
            buffer = io.BytesIO()
            image.save(buffer, format="PNG")
            art = buffer.getvalue()
            tags = {"artist": "Artist", "album": "Album", "year": "2026"}
            summary, outputs = convert_folder(source, output, "Fast", False, Cancellation(), lambda _: None,
                                              tags=tags, return_outputs=True, encoder_backend="low_end", artwork_bytes=art)
            self.assertIn("Converted 2", summary)
            for filename in outputs:
                encoded = Path(filename)
                self.assertEqual(core.decode_7zlaf(str(encoded))[1], original[encoded.stem])
                metadata, artwork = read_v5_metadata(encoded, Cancellation(), lambda _: None)
                for key, value in tags.items():
                    self.assertEqual(metadata[key], value)
                self.assertEqual(artwork, art)

    def test_ambiguous_lookup_and_cancellation_do_not_apply_a_guess(self):
        core = classic_core()
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "Source.wav"
            write_wav(source)
            hits = [{"title": "Track", "artist": "Artist", "album": album, "year": "2026"} for album in ("Original", "Compilation")]
            with patch.object(core, "extract_any_metadata_and_art", return_value=({"title": "Track", "artist": "Artist"}, b"", None)), \
                 patch.object(core, "search_itunes_online", return_value=hits):
                with self.assertRaisesRegex(RuntimeError, "ambiguous albums"):
                    lookup_conversion_metadata(source, False, {}, False, Cancellation(), lambda _: None)
            cancel = Cancellation()
            cancel.cancel()
            with patch.object(core, "extract_any_metadata_and_art") as extract:
                from media_services import OperationCancelled
                with self.assertRaises(OperationCancelled):
                    lookup_conversion_metadata(source, False, {}, True, cancel, lambda _: None)
                extract.assert_not_called()


if __name__ == "__main__":
    unittest.main()
