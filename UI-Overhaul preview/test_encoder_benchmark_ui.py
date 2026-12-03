import os
import unittest
from types import SimpleNamespace
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent
from PySide6.QtWidgets import QApplication

from audio_queue import AudioQueue
from encoder_benchmark_ui import EncoderBenchmarkPanel
from media_controller import MediaController


APP = QApplication.instance() or QApplication([])


class EncoderBenchmarkPanelTests(unittest.TestCase):
    def setUp(self):
        self.media = MediaController(AudioQueue())
        self.panel = EncoderBenchmarkPanel(self.media, lambda: "v6_potato", lambda: "Insane", lambda: "HWI")
        self.errors = []
        self.media.error.connect(self.errors.append)

    def tearDown(self):
        self.media.jobs.clear()
        self.media.shutdown()
        self.panel.deleteLater()
        self.media.deleteLater()
        APP.sendPostedEvents(None, QEvent.Type.DeferredDelete)

    def test_run_uses_shared_task_slot_and_captures_selected_settings(self):
        result = SimpleNamespace(passed=True, lossless_verified=True, score=7.5, raw_log="verified raw log", txt_report_path="log.txt", json_report_path="score.json")
        with patch("encoder_benchmark_ui.QFileDialog.getExistingDirectory", return_value="reports"), \
             patch("encoder_benchmark_ui.classic_core", return_value="core"), \
             patch("encoder_benchmark_ui.run_encoder_benchmark", return_value=result) as benchmark, \
             patch.object(self.media, "run_job", return_value=True) as job:
            self.panel.run()
            self.assertEqual(job.call_args.args[0], "Task")
            operation, complete = job.call_args.args[1:]
            cancel = SimpleNamespace(check=lambda: None)
            self.assertIs(operation(cancel, lambda text: None), result)
            self.assertEqual(benchmark.call_args.kwargs["backend"], "v6_potato")
            self.assertEqual(benchmark.call_args.kwargs["profile"], "Insane")
            self.assertTrue(benchmark.call_args.kwargs["respect_ui_profile_gating"])
            self.assertEqual(benchmark.call_args.kwargs["report_dir"], "reports")
            complete(result)
        self.assertIn("7.50 / 10.00", self.panel.score.text())
        self.assertEqual(self.panel.log.toPlainText(), "verified raw log")

    def test_failed_or_unverified_result_never_displays_numeric_score(self):
        result = SimpleNamespace(passed=True, lossless_verified=False, score=10.0, raw_log="bad PCM", error="verification mismatch")
        self.panel.complete(result)
        self.assertIn("No score awarded", self.panel.score.text())
        self.assertNotIn("10.00", self.panel.score.text())
        self.assertIn("verification mismatch", self.errors[0])

    def test_worker_failure_clears_running_message_without_awarding_score(self):
        self.panel._running = True
        self.media.error.emit("Report folder is not writable")
        self.assertIn("FAILED", self.panel.score.text())
        self.assertIn("Report folder is not writable", self.panel.log.toPlainText())

    def test_busy_or_cancelled_folder_does_not_start_benchmark(self):
        with patch.object(self.media, "run_job") as job, \
             patch("encoder_benchmark_ui.QFileDialog.getExistingDirectory", return_value="") as chooser:
            self.panel.run()
            job.assert_not_called()
            self.media.jobs["Task"] = object()
            self.panel.run()
            job.assert_not_called()
            self.assertEqual(chooser.call_count, 1)
            self.panel.update_controls()
            self.assertFalse(self.panel.run_button.isEnabled())


if __name__ == "__main__":
    unittest.main()
