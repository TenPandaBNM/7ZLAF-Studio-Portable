#include "zlaf/zlaf_core.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSlider>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr const char *kAeroLightQss = R"(
QMainWindow, QWidget { color: #1d3445; font-family: 'Segoe UI', 'Noto Sans', sans-serif; font-size: 13px; }
QMainWindow { background: #8eb6ce; }
QFrame#header, QFrame#transport { background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #f7fdff, stop:0.48 #d0e9f5, stop:0.5 #a3cbe0, stop:1 #d6ecf6); border: 1px solid #729db4; }
QWidget#sidebar { background: #dceefa; border-right: 1px solid #9bbdce; }
QStackedWidget { background: #f3faff; }
QLabel#brand { font-size: 18px; font-weight: bold; color: #173c55; }
)";

class SpectrumCanvas final : public QWidget {
public:
    explicit SpectrumCanvas(QWidget *parent = nullptr) : QWidget(parent) {
        setMinimumSize(280, 126);
        levels_.fill(0);
    }

    void setLevels(const std::array<int32_t, ZLAF_SPECTRUM_BANDS>& lv) {
        if (levels_ != lv) {
            levels_ = lv;
            update();
        }
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.fillRect(rect(), QColor("#07121e"));
        const int pad = 12, gap = 4;
        const double bw = std::max(2.0, (width() - 2.0 * pad - gap * 14.0) / 15.0);
        const int usable = std::max(1, height() - 2 * pad);
        for (int i = 0; i < ZLAF_SPECTRUM_BANDS; ++i) {
            const double x = pad + i * (bw + gap);
            const int bh = (usable * std::clamp(levels_[static_cast<size_t>(i)], 0, 100)) / 100;
            for (int y = height() - pad - 3; y > height() - pad - bh; y -= 4) {
                p.fillRect(QRectF(x, y, bw, 3.0), QColor("#91bde0"));
            }
        }
    }

private:
    std::array<int32_t, ZLAF_SPECTRUM_BANDS> levels_{};
};

class ZlafQtStudioWindow final : public QMainWindow {
public:
    ZlafQtStudioWindow() {
        setWindowTitle(QStringLiteral("7ZLAF Studio — Native C++23 Wayland / Qt 6 Suite (%1)").arg(zlaf_version_string()));
        resize(1200, 800);
        setStyleSheet(QString::fromUtf8(kAeroLightQss));

        auto *central = new QWidget(this);
        auto *outer = new QVBoxLayout(central);
        outer->setContentsMargins(4, 4, 4, 4);
        outer->setSpacing(0);
        setCentralWidget(central);

        // Header
        auto *header = new QFrame(central);
        header->setObjectName("header");
        auto *hrow = new QHBoxLayout(header);
        auto *brand = new QLabel(QStringLiteral("7ZLAF Studio"), header);
        brand->setObjectName("brand");
        hrow->addWidget(brand);
        hrow->addWidget(new QLabel(QStringLiteral("Native C++23 Wayland Audio, V6 Codec & CD/C2 Suite"), header), 1);

        auto *hwBtn = new QPushButton(QStringLiteral("Hardware"), header);
        connect(hwBtn, &QPushButton::clicked, this, [this]() {
            char rep[4096]{};
            zlaf_collect_system_info(rep, sizeof(rep));
            QMessageBox::information(this, QStringLiteral("System & Hardware Inventory"), QString::fromUtf8(rep));
        });
        hrow->addWidget(hwBtn);
        outer->addWidget(header);

        // Body: Sidebar + 6-Page Stack
        auto *body = new QHBoxLayout();
        auto *sidebar = new QWidget(central);
        sidebar->setObjectName("sidebar");
        sidebar->setFixedWidth(190);
        auto *sbox = new QVBoxLayout(sidebar);
        sbox->setContentsMargins(4, 4, 4, 4);

        nav_ = new QListWidget(sidebar);
        nav_->addItems({
            QStringLiteral("♫  Music player"),
            QStringLiteral("≡  Play queue"),
            QStringLiteral("◎  CD ripper"),
            QStringLiteral("♪  Single track"),
            QStringLiteral("⊞  Batch & Benchmark"),
            QStringLiteral("✎  Metadata")
        });
        sbox->addWidget(nav_);
        body->addWidget(sidebar);

        pages_ = new QStackedWidget(central);
        pages_->addWidget(buildPlayerPage());
        pages_->addWidget(buildQueuePage());
        pages_->addWidget(buildCdPage());
        pages_->addWidget(buildSinglePage());
        pages_->addWidget(buildBenchmarkPage());
        pages_->addWidget(buildMetadataPage());
        body->addWidget(pages_, 1);
        outer->addLayout(body, 1);

        connect(nav_, &QListWidget::currentRowChanged, pages_, &QStackedWidget::setCurrentIndex);
        nav_->setCurrentRow(0);

        // Transport
        auto *tr = new QFrame(central);
        tr->setObjectName("transport");
        auto *trow = new QHBoxLayout(tr);
        playBtn_ = new QPushButton(QStringLiteral("▶ Play"), tr);
        auto *stopBtn = new QPushButton(QStringLiteral("⏹ Stop"), tr);
        exclCheck_ = new QCheckBox(QStringLiteral("Direct ALSA hw: / Exclusive Bit-Perfect"), tr);
        devCombo_ = new QComboBox(tr);
        refreshDevices(false);

        connect(playBtn_, &QPushButton::clicked, this, &ZlafQtStudioWindow::togglePlay);
        connect(stopBtn, &QPushButton::clicked, this, &ZlafQtStudioWindow::stopPlayback);
        trow->addWidget(playBtn_);
        trow->addWidget(stopBtn);
        trow->addWidget(exclCheck_);
        trow->addWidget(devCombo_, 1);
        outer->addWidget(tr);

        statusBar()->showMessage(QStringLiteral("Ready — Native Wayland / C++23 lib7zlaf engine active."));

        auto *uiTick = new QTimer(this);
        connect(uiTick, &QTimer::timeout, this, &ZlafQtStudioWindow::onTick);
        uiTick->start(33);

        auto *hotplugTick = new QTimer(this);
        connect(hotplugTick, &QTimer::timeout, this, [this]() { refreshDevices(true); });
        hotplugTick->start(3000);
    }

    ~ZlafQtStudioWindow() override {
        stopPlayback();
    }

    int pageCount() const { return pages_ ? pages_->count() : 0; }
    void selectPage(int idx) { if (nav_) nav_->setCurrentRow(idx); }

private:
    QWidget *buildPlayerPage() {
        auto *w = new QWidget();
        auto *v = new QVBoxLayout(w);
        trackTitle_ = new QLabel(QStringLiteral("No track loaded"), w);
        trackTitle_->setStyleSheet(QStringLiteral("font-size: 20px; font-weight: 600;"));
        routeLbl_ = new QLabel(QStringLiteral("Output: Shared Audio Server (not bit-perfect)"), w);
        spectrum_ = new SpectrumCanvas(w);
        auto *openBtn = new QPushButton(QStringLiteral("Open Audio File..."), w);
        connect(openBtn, &QPushButton::clicked, this, [this]() {
            const QString f = QFileDialog::getOpenFileName(this, QStringLiteral("Open Audio Track"));
            if (!f.isEmpty()) loadAndPlayFile(f.toUtf8().constData());
        });
        v->addWidget(trackTitle_);
        v->addWidget(routeLbl_);
        v->addWidget(spectrum_, 1);
        v->addWidget(openBtn);
        return w;
    }

    QWidget *buildQueuePage() {
        auto *w = new QWidget();
        auto *v = new QVBoxLayout(w);
        queueList_ = new QListWidget(w);
        connect(queueList_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *it) {
            loadAndPlayFile(it->data(Qt::UserRole).toString().toUtf8().constData());
        });
        v->addWidget(new QLabel(QStringLiteral("Play Queue (double-click to play; CD tracks load stopped):"), w));
        v->addWidget(queueList_, 1);
        return w;
    }

    QWidget *buildCdPage() {
        auto *w = new QWidget();
        auto *v = new QVBoxLayout(w);
        auto *drv = new QComboBox(w);
        char drives[8][64]{};
        size_t cnt = 0;
        zlaf_cd_list_drives(drives, 8, &cnt);
        for (size_t i = 0; i < std::min<size_t>(8, cnt); ++i) drv->addItem(QString::fromUtf8(drives[i]));
        auto *tocLog = new QPlainTextEdit(w);
        tocLog->setReadOnly(true);
        auto *readBtn = new QPushButton(QStringLiteral("Read Audio CD TOC & Probe C2"), w);
        connect(readBtn, &QPushButton::clicked, this, [=]() {
            zlaf_cd_toc_t toc{};
            char err[256]{};
            const QByteArray d = drv->currentText().toUtf8();
            if (zlaf_cd_read_toc(d.constData(), &toc, err, sizeof(err)) != ZLAF_OK) {
                tocLog->setPlainText(QString::fromUtf8(err));
                return;
            }
            zlaf_cd_c2_probe_t c2{};
            zlaf_cd_probe_c2(d.constData(), toc.tracks[0].start_lba, &c2);
            tocLog->setPlainText(QStringLiteral("MusicBrainz DiscID: %1\nCTDB TOC: %2\nC2 Support: %3 (%4)")
                .arg(QString::fromUtf8(toc.musicbrainz_disc_id), QString::fromUtf8(toc.ctdb_toc),
                     c2.supported ? QStringLiteral("YES") : QStringLiteral("NO"), QString::fromUtf8(c2.detail)));
        });
        v->addWidget(drv);
        v->addWidget(readBtn);
        v->addWidget(tocLog, 1);
        return w;
    }

    QWidget *buildSinglePage() {
        auto *w = new QWidget();
        auto *v = new QVBoxLayout(w);
        auto *modeCombo = new QComboBox(w);
        modeCombo->addItem(QString::fromUtf8(ZLAF_LABEL_V6_STANDARD), QString::fromUtf8(ZLAF_BACKEND_V6_STANDARD));
        modeCombo->addItem(QString::fromUtf8(ZLAF_LABEL_V6_POTATO), QString::fromUtf8(ZLAF_BACKEND_V6_POTATO));
        modeCombo->addItem(QString::fromUtf8(ZLAF_LABEL_V6_HIGH), QString::fromUtf8(ZLAF_BACKEND_V6_HIGH));
        modeCombo->addItem(QString::fromUtf8(ZLAF_LABEL_V6_EXPERIMENTAL), QString::fromUtf8(ZLAF_BACKEND_V6_EXPERIMENTAL));
        modeCombo->addItem(QString::fromUtf8(ZLAF_LABEL_CLASSIC), QString::fromUtf8(ZLAF_BACKEND_CLASSIC));
        auto *convLog = new QPlainTextEdit(w);
        convLog->setReadOnly(true);
        auto *convBtn = new QPushButton(QStringLiteral("Select WAV & Convert to Verified .7ZLAF V6..."), w);
        connect(convBtn, &QPushButton::clicked, this, [=]() {
            const QString inF = QFileDialog::getOpenFileName(this, QStringLiteral("Select Source Audio"));
            if (inF.isEmpty()) return;
            const QString outF = inF + QStringLiteral(".7ZLAF");
            zlaf_encode_options_t opts{};
            const QByteArray bid = modeCombo->currentData().toString().toUtf8();
            opts.backend = bid.constData();
            opts.classic_profile = "Fast";
            zlaf_encode_stats_t st{};
            char err[256]{};
            const int rc = zlaf_convert_any_audio_to_v5_file(inF.toUtf8().constData(), outF.toUtf8().constData(), 1, &opts, &st, err, sizeof(err));
            if (rc == ZLAF_OK) {
                convLog->setPlainText(QStringLiteral("Verified Lossless .7ZLAF Created!\nMode: %1 (%2 workers)\nSavings: %3%\nSHA-256: %4")
                    .arg(QString::fromUtf8(st.backend_label)).arg(st.budget.effective_workers)
                    .arg(st.savings_pct, 0, 'f', 2).arg(QString::fromUtf8(st.pcm_sha256)));
            } else {
                convLog->setPlainText(QString::fromUtf8(err[0] ? err : zlaf_status_message(rc)));
            }
        });
        v->addWidget(modeCombo);
        v->addWidget(convBtn);
        v->addWidget(convLog, 1);
        return w;
    }

    QWidget *buildBenchmarkPage() {
        auto *w = new QWidget();
        auto *v = new QVBoxLayout(w);
        auto *log = new QPlainTextEdit(w);
        log->setReadOnly(true);
        auto *runBtn = new QPushButton(QStringLiteral("Run Local 1-10 Deterministic V6 Benchmark"), w);
        connect(runBtn, &QPushButton::clicked, this, [=]() {
            zlaf_benchmark_result_t res{};
            if (zlaf_run_encoder_benchmark(nullptr, ZLAF_BACKEND_V6_STANDARD, "Fast", 30.0, nullptr, nullptr, nullptr, &res) == ZLAF_OK) {
                log->setPlainText(QString::fromUtf8(res.raw_log));
            }
        });
        v->addWidget(runBtn);
        v->addWidget(log, 1);
        return w;
    }

    QWidget *buildMetadataPage() {
        auto *w = new QWidget();
        auto *v = new QVBoxLayout(w);
        auto *titleEd = new QLineEdit(w);
        titleEd->setPlaceholderText(QStringLiteral("Title"));
        auto *artistEd = new QLineEdit(w);
        artistEd->setPlaceholderText(QStringLiteral("Artist"));
        auto *pathEd = new QLineEdit(w);
        pathEd->setReadOnly(true);
        auto *openBtn = new QPushButton(QStringLiteral("Open Media File for Tagging..."), w);
        connect(openBtn, &QPushButton::clicked, this, [=]() {
            const QString f = QFileDialog::getOpenFileName(this, QStringLiteral("Open Media File"));
            if (f.isEmpty()) return;
            pathEd->setText(f);
            zlaf_media_tags_t t{};
            if (zlaf_read_media_tags(f.toUtf8().constData(), &t) == ZLAF_OK) {
                titleEd->setText(QString::fromUtf8(t.title));
                artistEd->setText(QString::fromUtf8(t.artist));
                zlaf_free_media_tags(&t);
            }
        });
        auto *saveBtn = new QPushButton(QStringLiteral("Save Tags (Zero Re-Encode on .7ZLAF v5)"), w);
        connect(saveBtn, &QPushButton::clicked, this, [=]() {
            if (pathEd->text().isEmpty()) return;
            zlaf_media_tags_t t{};
            std::snprintf(t.title, sizeof(t.title), "%s", titleEd->text().toUtf8().constData());
            std::snprintf(t.artist, sizeof(t.artist), "%s", artistEd->text().toUtf8().constData());
            zlaf_write_media_tags(pathEd->text().toUtf8().constData(), &t, 1, 0, 0);
            statusBar()->showMessage(QStringLiteral("Saved tags via first-party C++23 tagger."));
        });
        v->addWidget(openBtn);
        v->addWidget(pathEd);
        v->addWidget(titleEd);
        v->addWidget(artistEd);
        v->addWidget(saveBtn);
        v->addStretch();
        return w;
    }

    void refreshDevices(bool promptNew) {
        zlaf_audio_device_info_t *devs = nullptr;
        size_t cnt = 0;
        if (zlaf_list_audio_output_devices(&devs, &cnt) != ZLAF_OK) return;

        std::vector<std::string> freshIds;
        const QString prevData = devCombo_->currentData().toString();

        if (!initialScanDone_) {
            devCombo_->clear();
            devCombo_->addItem(QStringLiteral("System Default (Shared)"), QStringLiteral(""));
            for (size_t i = 0; i < cnt; ++i) {
                freshIds.emplace_back(devs[i].hw_id);
                devCombo_->addItem(QString::fromUtf8(devs[i].name), QString::fromUtf8(devs[i].hw_id));
            }
            knownIds_ = freshIds;
            initialScanDone_ = true;
            zlaf_free_audio_devices(devs);
            return;
        }

        for (size_t i = 0; i < cnt; ++i) {
            const std::string id(devs[i].hw_id);
            freshIds.push_back(id);
            if (promptNew && std::find(knownIds_.begin(), knownIds_.end(), id) == knownIds_.end()) {
                const auto ans = QMessageBox::question(
                    this,
                    QStringLiteral("New audio output detected"),
                    QStringLiteral("New audio output detected:\n%1\n\nSwitch playback output to this device?")
                        .arg(QString::fromUtf8(devs[i].name)),
                    QMessageBox::Yes | QMessageBox::No,
                    QMessageBox::No
                );
                if (ans == QMessageBox::Yes) {
                    devCombo_->addItem(QString::fromUtf8(devs[i].name), QString::fromUtf8(devs[i].hw_id));
                    devCombo_->setCurrentIndex(devCombo_->count() - 1);
                }
            }
        }
        knownIds_ = std::move(freshIds);
        zlaf_free_audio_devices(devs);
        const int restore = devCombo_->findData(prevData);
        if (restore >= 0) devCombo_->setCurrentIndex(restore);
    }

    void loadAndPlayFile(const char *u8Path) {
        stopPlayback();
        zlaf_decoded_audio_t dec{};
        char err[256]{};
        if (zlaf_decode_any_audio_file(u8Path, 0, nullptr, &dec, err, sizeof(err)) != ZLAF_OK) {
            QMessageBox::warning(this, QStringLiteral("Decode Failed"), QString::fromUtf8(err));
            return;
        }

        zlaf_audio_stream_config_t cfg{};
        const QByteArray hwId = devCombo_->currentData().toString().toUtf8();
        cfg.device_hw_id = hwId.isEmpty() ? nullptr : hwId.constData();
        cfg.sample_rate = dec.info.sample_rate;
        cfg.channels = dec.info.channels;
        cfg.sample_width = dec.info.sample_width;
        cfg.exclusive_bitperfect = exclCheck_->isChecked() ? 1 : 0;

        zlaf_audio_stream_t *st = nullptr;
        zlaf_audio_stream_state_t state{};
        if (zlaf_audio_stream_open(&cfg, &st, &state, err, sizeof(err)) != ZLAF_OK || !st) {
            zlaf_free_decoded_audio(&dec);
            QMessageBox::warning(this, QStringLiteral("Audio Output Error (No Silent Fallback)"), QString::fromUtf8(err));
            return;
        }

        {
            std::lock_guard<std::mutex> lk(mtx_);
            stream_ = st;
            pcm_.assign(dec.pcm_data, dec.pcm_data + dec.pcm_len);
            ch_ = dec.info.channels;
            sw_ = dec.info.sample_width;
            sr_ = dec.info.sample_rate;
        }
        zlaf_free_decoded_audio(&dec);

        trackTitle_->setText(QString::fromUtf8(u8Path));
        routeLbl_->setText(QStringLiteral("%1 → %2").arg(QString::fromUtf8(state.backend_label), QString::fromUtf8(state.active_device_name)));
        cursorBytes_.store(0, std::memory_order_release);
        stopFeeder_.store(false, std::memory_order_release);
        playing_.store(true, std::memory_order_release);
        playBtn_->setText(QStringLiteral("Ⅱ Pause"));

        feeder_ = std::jthread([this]() {
            while (!stopFeeder_.load(std::memory_order_acquire)) {
                const size_t cur = cursorBytes_.load(std::memory_order_acquire);
                if (cur >= pcm_.size()) break;
                size_t wr = 0;
                {
                    std::lock_guard<std::mutex> lk(mtx_);
                    if (stream_) {
                        const size_t chunk = std::min<size_t>(16384, pcm_.size() - cur);
                        zlaf_audio_stream_write_pcm(stream_, pcm_.data() + cur, chunk, &wr);
                    }
                }
                if (wr > 0) cursorBytes_.fetch_add(wr, std::memory_order_acq_rel);
                else std::this_thread::sleep_for(std::chrono::milliseconds(8));
            }
        });
    }

    void togglePlay() {
        if (!playing_.load()) return;
        paused_ = !paused_;
        std::lock_guard<std::mutex> lk(mtx_);
        if (stream_) zlaf_audio_stream_set_paused(stream_, paused_ ? 1 : 0);
        playBtn_->setText(paused_ ? QStringLiteral("▶ Play") : QStringLiteral("Ⅱ Pause"));
    }

    void stopPlayback() {
        stopFeeder_.store(true, std::memory_order_release);
        if (feeder_.joinable()) feeder_.join();
        std::lock_guard<std::mutex> lk(mtx_);
        if (stream_) {
            zlaf_audio_stream_close(stream_);
            stream_ = nullptr;
        }
        playing_.store(false, std::memory_order_release);
        paused_ = false;
        if (playBtn_) playBtn_->setText(QStringLiteral("▶ Play"));
    }

    void onTick() {
        if (!playing_.load() || paused_) return;
        const size_t cur = cursorBytes_.load(std::memory_order_acquire);
        const size_t win = std::min<size_t>(4096 * ch_ * sw_, (cur < pcm_.size()) ? (pcm_.size() - cur) : 0);
        if (win > 128) {
            std::array<int32_t, ZLAF_SPECTRUM_BANDS> lv{};
            zlaf_compute_spectrum_pcm_levels(pcm_.data() + cur, win, ch_, sw_, sr_, -72.0, lv.data());
            spectrum_->setLevels(lv);
        }
    }

    QListWidget *nav_{nullptr};
    QStackedWidget *pages_{nullptr};
    QLabel *trackTitle_{nullptr};
    QLabel *routeLbl_{nullptr};
    SpectrumCanvas *spectrum_{nullptr};
    QListWidget *queueList_{nullptr};
    QPushButton *playBtn_{nullptr};
    QCheckBox *exclCheck_{nullptr};
    QComboBox *devCombo_{nullptr};

    bool initialScanDone_{false};
    std::vector<std::string> knownIds_;

    std::mutex mtx_;
    zlaf_audio_stream_t *stream_{nullptr};
    std::vector<uint8_t> pcm_;
    uint16_t ch_{2}, sw_{2};
    uint32_t sr_{44100};
    std::atomic<size_t> cursorBytes_{0};
    std::atomic<bool> stopFeeder_{false};
    std::atomic<bool> playing_{false};
    bool paused_{false};
    std::jthread feeder_;
};

} // namespace

int main(int argc, char **argv) {
    bool selfTest = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--self-test") == 0) {
            selfTest = true;
        }
    }

#if defined(__linux__) && !defined(__ANDROID__)
    // Mandatory per AI RULES: Target native Wayland for Qt; never silently fall back to X11 / XWayland!
    if (selfTest && qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY")) {
        qputenv("QT_QPA_PLATFORM", "offscreen");
    } else {
        if (qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY")) {
            std::fprintf(stderr, "A native Wayland session (WAYLAND_DISPLAY) is required for the GUI.\n");
            return 1;
        }
        qputenv("QT_QPA_PLATFORM", "wayland");
    }
#else
    if (selfTest) {
        qputenv("QT_QPA_PLATFORM", "offscreen");
    }
#endif

    QApplication app(argc, argv);
    ZlafQtStudioWindow win;
    if (selfTest) {
        for (int i = 0; i < win.pageCount(); ++i) {
            win.selectPage(i);
            app.processEvents();
        }
        return 0;
    }
    win.show();
    return app.exec();
}
