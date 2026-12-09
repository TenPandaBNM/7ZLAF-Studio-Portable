import time
import unittest

import numpy as np

from audio_spectrum import spectrum_db, spectrum_levels
from media_services import classic_core


class SpectrumTests(unittest.TestCase):
    @staticmethod
    def tone(rate, amplitude=0.5, frequency=1000):
        frames = 4096
        frequency = round(frequency * frames / rate) * rate / frames
        return amplitude * np.sin(2 * np.pi * frequency * np.arange(frames) / rate)

    def test_frequency_bands_and_dbfs_are_independent_of_sample_rate(self):
        for rate in (22050, 44100, 48000, 96000, 192000):
            with self.subTest(rate=rate):
                values = spectrum_db(self.tone(rate), rate)
                edges = np.geomspace(20, min(20000, rate / 2), 16)
                expected = np.searchsorted(edges, 1000) - 1
                self.assertEqual(int(values.argmax()), expected)
                self.assertAlmostEqual(float(values.max()), 20 * np.log10(0.5), delta=0.02)

    def test_antiphase_stereo_and_one_active_channel_do_not_disappear(self):
        tone = self.tone(48000)
        mono = spectrum_db(tone, 48000)
        for stereo in (np.column_stack((tone, -tone)), np.column_stack((tone, np.zeros_like(tone)))):
            np.testing.assert_allclose(spectrum_db(stereo, 48000), mono)

    def test_levels_follow_input_amplitude_and_silence_reaches_zero(self):
        loud = spectrum_db(self.tone(48000), 48000).max()
        quiet = spectrum_db(self.tone(48000, amplitude=0.25), 48000).max()
        self.assertAlmostEqual(float(loud - quiet), 6.0206, delta=0.001)
        for samples in (None, np.zeros(4096), np.zeros((4096, 8)), np.zeros(4)):
            self.assertEqual(spectrum_levels(samples, 48000), [0] * 15)
        self.assertEqual(spectrum_levels(np.ones((4096, 2)), 192000), [0] * 15)

    def test_analysis_comfortably_fits_30hz_budget(self):
        samples = np.column_stack((self.tone(96000), self.tone(96000, frequency=8000)))
        spectrum_levels(samples, 96000)
        started = time.perf_counter()
        for _ in range(120):
            spectrum_levels(samples, 96000)
        self.assertLess((time.perf_counter() - started) / 120, 0.015)


class EngineSpectrumTests(unittest.TestCase):
    def test_rendered_channels_are_preserved_without_changing_shared_or_raw_audio(self):
        core = classic_core()
        tone = (SpectrumTests.tone(48000) * 32767).astype('<i2')
        original = np.column_stack((tone, -tone))
        original = np.tile(original, (2, 1))
        for raw in (False, True):
            with self.subTest(raw=raw):
                engine = core.AudioEngine()
                engine.close_stream()
                engine.load({'sample_rate': 48000, 'channels': 2, 'sample_width': 2}, original.tobytes(), autoplay=True)
                engine.eq_enabled = False
                engine.volume = 1
                engine.preroll_left = engine.fade_len = 0
                if raw:
                    engine.stream_ch, engine.stream_dtype = 2, 'int16'
                    self.assertEqual(engine._render_raw_bitperfect_block(4096), original[:4096].tobytes())
                else:
                    rendered = engine._render_block(4096)
                    np.testing.assert_array_equal(rendered, original[:4096].astype(np.float32) / 32768)
                samples, rate = engine.get_spectrum_window()
                self.assertEqual(samples.shape, (4096, 2))
                self.assertEqual(rate, 48000)
                np.testing.assert_array_equal(samples, original[:4096].astype(np.float32) / 32768)
                mono, _ = engine.get_vis_window()
                np.testing.assert_array_equal(mono, np.zeros(4096))
                self.assertGreater(max(spectrum_levels(samples, rate)), 90)
                engine.seek(0)
                np.testing.assert_array_equal(engine.get_spectrum_window()[0], np.zeros((4096, 2)))
                engine.stop()
                self.assertIsNone(engine.get_spectrum_window()[0])


if __name__ == '__main__':
    unittest.main()
