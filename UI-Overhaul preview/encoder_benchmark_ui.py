"""Local benchmark controls sharing the conversion/CD worker slot."""

from pathlib import Path

from PySide6.QtWidgets import (
    QFileDialog, QHBoxLayout, QLabel, QPushButton, QTextBrowser, QVBoxLayout, QWidget,
)

from encoder_benchmark import BENCHMARK_DISCLOSURE, run_encoder_benchmark
from media_services import classic_core


class EncoderBenchmarkPanel(QWidget):
    def __init__(self, media, backend, profile, hwinfo, parent=None):
        super().__init__(parent)
        self.media, self.backend, self.profile, self.hwinfo = media, backend, profile, hwinfo
        self.source = None
        self.setObjectName("encoderBenchmarkPanel")
        layout = QVBoxLayout(self)
        layout.setContentsMargins(0, 0, 0, 0)
        self.source_label = QLabel("Benchmark input: built-in 14-second reference signal")
        self.source_label.setWordWrap(True)
        layout.addWidget(self.source_label)
        row = QHBoxLayout()
        choose = QPushButton("Choose benchmark audio...")
        choose.clicked.connect(self.choose_source)
        row.addWidget(choose)
        reference = QPushButton("Use reference signal")
        reference.clicked.connect(lambda: self.set_source(None))
        row.addWidget(reference)
        layout.addLayout(row)
        row = QHBoxLayout()
        self.run_button = QPushButton("Run encoder benchmark (1-10 score)...")
        self.run_button.setObjectName("runEncoderBenchmark")
        self.run_button.clicked.connect(self.run)
        row.addWidget(self.run_button)
        self.cancel_button = QPushButton("Cancel benchmark")
        self.cancel_button.clicked.connect(self.cancel)
        row.addWidget(self.cancel_button)
        layout.addLayout(row)
        self.score = QLabel("Not run. Reports are saved locally to a folder you choose.")
        self.score.setWordWrap(True)
        layout.addWidget(self.score)
        self.log = QTextBrowser()
        self.log.setObjectName("encoderBenchmarkLog")
        self.log.setAccessibleName("Raw encoder benchmark log")
        self.log.setMinimumHeight(140)
        self.log.setOpenExternalLinks(False)
        layout.addWidget(self.log)
        disclosure = QLabel(BENCHMARK_DISCLOSURE)
        disclosure.setWordWrap(True)
        layout.addWidget(disclosure)
        self._running = False
        self.media.changed.connect(self.update_controls)
        self.media.error.connect(self.failed)
        self.update_controls()

    def failed(self, message):
        if self._running:
            self.score.setText("FAILED - No score awarded. See Activity for details.")
            self.log.append(str(message))

    def set_source(self, path):
        self.source = Path(path) if path else None
        self.source_label.setText(
            f"Benchmark input: {self.source} (up to 30 seconds; original unchanged)"
            if self.source else "Benchmark input: built-in 14-second reference signal"
        )

    def choose_source(self):
        path, _ = QFileDialog.getOpenFileName(self, "Choose benchmark audio")
        if path:
            self.set_source(path)

    def update_controls(self):
        busy = "Task" in self.media.jobs or "DiscMonitor" in self.media.jobs or self.media.closing
        if self._running and "Task" not in self.media.jobs:
            self._running = False
        self.run_button.setEnabled(not busy)
        self.cancel_button.setEnabled(self._running and "Task" in self.media.jobs)

    def cancel(self):
        if self._running and "Task" in self.media.jobs:
            self.media.jobs["Task"].cancel()
            self.score.setText("Cancellation requested; waiting for encoder cleanup.")

    def run(self):
        if "Task" in self.media.jobs or "DiscMonitor" in self.media.jobs or self.media.closing:
            self.media.status.emit("Wait for the current conversion or disc operation before benchmarking.")
            return
        folder = QFileDialog.getExistingDirectory(self, "Save local benchmark log and score reports")
        if not folder:
            return
        backend, profile, hwinfo, source = self.backend(), self.profile(), self.hwinfo(), self.source
        self.score.setText("Benchmark running. Encoding speed and compression will be verified before scoring.")
        self.log.clear()
        self._running = True

        def operation(cancel, progress):
            return run_encoder_benchmark(
                classic_core(), source, backend=backend, profile=profile,
                respect_ui_profile_gating=True, hwinfo_report=hwinfo,
                report_dir=folder, progress_cb=progress, cancel_check=cancel.check,
            )

        if not self.media.run_job("Task", operation, self.complete):
            self._running = False
            self.score.setText("Benchmark did not start. See Activity for the reason.")
        self.update_controls()

    def complete(self, result):
        self.log.setPlainText(result.raw_log)
        if result.passed and result.lossless_verified and result.score is not None:
            self.score.setText(f"Score: {result.score:.2f} / 10.00\nRaw log: {result.txt_report_path}\nJSON: {result.json_report_path}")
            self.media.status.emit(f"Encoder benchmark complete: {result.score:.2f} / 10.00; reports saved locally.")
        else:
            self.score.setText("FAILED - No score awarded. See the raw log and Activity for details.")
            self.media.job_failed(f"Encoder benchmark failed: {result.error or 'Lossless verification failed'}")
