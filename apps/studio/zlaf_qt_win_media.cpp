#include "zlaf_qt_win_media.hpp"

#include <QColor>
#include <QCoreApplication>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QKeyEvent>
#include <QPainter>
#include <QPoint>
#include <QPolygon>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <mutex>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <shobjidl_core.h>
#include <roapi.h>
#include <winstring.h>
#include <wrl/client.h>
#include <wrl/event.h>
#include <wrl/wrappers/corewrappers.h>
#include <windows.foundation.h>
#include <windows.media.h>
#include <windows.storage.streams.h>
#include <systemmediatransportcontrolsinterop.h>
#endif

namespace zlaf::qt {

#ifdef _WIN32
namespace {

constexpr UINT kBtnIdPrevious = 0x7A10;
constexpr UINT kBtnIdPlayPause = 0x7A11;
constexpr UINT kBtnIdNext = 0x7A12;

bool is_transport_appcommand(int cmd) noexcept {
    switch (cmd) {
        case 11: /* APPCOMMAND_MEDIA_NEXTTRACK */
        case 12: /* APPCOMMAND_MEDIA_PREVIOUSTRACK */
        case 13: /* APPCOMMAND_MEDIA_STOP */
        case 14: /* APPCOMMAND_MEDIA_PLAY_PAUSE */
        case 46: /* APPCOMMAND_MEDIA_PLAY */
        case 47: /* APPCOMMAND_MEDIA_PAUSE */
            return true;
        default:
            return false;
    }
}

template <typename T>
struct OutParamTrait;
template <typename C, typename P>
struct OutParamTrait<HRESULT (STDMETHODCALLTYPE C::*)(P **)> {
    using type = P;
};

template <typename T>
struct InParamTrait;
template <typename C, typename P>
struct InParamTrait<HRESULT (STDMETHODCALLTYPE C::*)(P *)> {
    using type = P;
};

template <typename T>
struct EventHandlerTrait;
template <typename C, typename H>
struct EventHandlerTrait<HRESULT (STDMETHODCALLTYPE C::*)(H *, EventRegistrationToken *)> {
    using type = H;
};

using StoreAsyncOp = typename OutParamTrait<decltype(&ABI::Windows::Storage::Streams::IDataWriter::StoreAsync)>::type;
using StoreCompletedHandler = typename InParamTrait<decltype(&StoreAsyncOp::put_Completed)>::type;
using ButtonPressedHandler = typename EventHandlerTrait<decltype(&ABI::Windows::Media::ISystemMediaTransportControls::add_ButtonPressed)>::type;
using PositionChangeHandler = typename EventHandlerTrait<decltype(&ABI::Windows::Media::ISystemMediaTransportControls2::add_PlaybackPositionChangeRequested)>::type;

class ScopedHString {
public:
    explicit ScopedHString(const QString &str) noexcept {
        if (!str.isEmpty()) {
            WindowsCreateString(
                reinterpret_cast<PCWSTR>(str.utf16()),
                static_cast<UINT32>(str.size()),
                &hstr_
            );
        }
    }
    ~ScopedHString() {
        if (hstr_) {
            WindowsDeleteString(hstr_);
        }
    }
    ScopedHString(const ScopedHString &) = delete;
    ScopedHString &operator=(const ScopedHString &) = delete;
    HSTRING get() const noexcept { return hstr_; }

private:
    HSTRING hstr_ = nullptr;
};

void close_winrt_object(IInspectable *obj) noexcept {
    if (!obj) return;
    Microsoft::WRL::ComPtr<ABI::Windows::Foundation::IClosable> closable;
    if (SUCCEEDED(obj->QueryInterface(IID_PPV_ARGS(&closable))) && closable) {
        closable->Close();
    }
}

struct CallbackBridge {
    std::mutex mtx;
    WindowsMediaIntegration *owner = nullptr;

    explicit CallbackBridge(WindowsMediaIntegration *o) : owner(o) {}

    void post(const QString &cmd, qulonglong wp = 0, qlonglong lp = 0) {
        std::lock_guard<std::mutex> lk(mtx);
        if (owner) {
            emit owner->command_queued(cmd, wp, lp);
        }
    }

    void detach() {
        std::lock_guard<std::mutex> lk(mtx);
        owner = nullptr;
    }
};

enum class ThumbShape {
    Previous = 0,
    Play = 1,
    Pause = 2,
    Next = 3
};

HICON create_thumb_hicon(ThumbShape shape) {
    QImage image(20, 20, QImage::Format_ARGB32);
    image.fill(Qt::transparent);
    {
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(QStringLiteral("#DCDCDC")));
        if (shape == ThumbShape::Pause) {
            painter.drawRect(5, 4, 4, 12);
            painter.drawRect(12, 4, 4, 12);
        } else if (shape == ThumbShape::Previous) {
            painter.drawRect(3, 4, 3, 12);
            QPolygon poly;
            poly << QPoint(16, 4) << QPoint(6, 10) << QPoint(16, 16);
            painter.drawPolygon(poly);
        } else {
            QPolygon poly;
            poly << QPoint(4, 4) << QPoint(14, 10) << QPoint(4, 16);
            painter.drawPolygon(poly);
            if (shape == ThumbShape::Next) {
                painter.drawRect(14, 4, 3, 12);
            }
        }
    }
    std::array<BYTE, 80> and_mask{};
    return CreateIcon(nullptr, 20, 20, 1, 32, and_mask.data(), image.constBits());
}

class TaskbarThumbToolbar {
public:
    explicit TaskbarThumbToolbar(HWND hwnd) : hwnd_(hwnd) {}

    ~TaskbarThumbToolbar() {
        close();
    }

    bool init(QString &err_out) {
        const HRESULT co_hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        if (co_hr == S_OK || co_hr == S_FALSE) {
            co_uninit_ = true;
        } else if (co_hr != RPC_E_CHANGED_MODE) {
            err_out = QStringLiteral("CoInitializeEx failed (0x%1)")
                          .arg(static_cast<uint32_t>(co_hr), 8, 16, QLatin1Char('0'));
            return false;
        }

        HRESULT hr = CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&taskbar_));
        if (FAILED(hr) || !taskbar_) {
            close();
            err_out = QStringLiteral("CoCreateInstance(ITaskbarList3) failed (0x%1)")
                          .arg(static_cast<uint32_t>(hr), 8, 16, QLatin1Char('0'));
            return false;
        }
        hr = taskbar_->HrInit();
        if (FAILED(hr)) {
            close();
            err_out = QStringLiteral("ITaskbarList3::HrInit failed (0x%1)")
                          .arg(static_cast<uint32_t>(hr), 8, 16, QLatin1Char('0'));
            return false;
        }

        const std::array<ThumbShape, 4> shapes = {
            ThumbShape::Previous, ThumbShape::Play, ThumbShape::Pause, ThumbShape::Next
        };
        for (size_t i = 0; i < 4; ++i) {
            icons_[i] = create_thumb_hicon(shapes[i]);
            if (!icons_[i]) {
                close();
                err_out = QStringLiteral("CreateIcon failed for taskbar thumbnail transport button.");
                return false;
            }
        }
        return true;
    }

    bool update(bool playing, bool enabled, bool hidden, QString &err_out) {
        if (!taskbar_) return false;
        const StateTuple desired{playing, enabled, hidden};
        if (added_ && has_last_state_ && last_state_ == desired) {
            return true;
        }

        THUMBBUTTON buttons[3]{};
        const std::array<UINT, 3> ids = {kBtnIdPrevious, kBtnIdPlayPause, kBtnIdNext};
        const std::array<HICON, 3> hicons = {icons_[0], playing ? icons_[2] : icons_[1], icons_[3]};
        const std::array<const wchar_t *, 3> tips = {L"Previous", playing ? L"Pause" : L"Play", L"Next"};
        const THUMBBUTTONFLAGS flags = static_cast<THUMBBUTTONFLAGS>(
            (hidden ? THBF_HIDDEN : THBF_ENABLED) | (enabled ? THBF_ENABLED : THBF_DISABLED)
        );

        for (size_t i = 0; i < 3; ++i) {
            buttons[i].dwMask = THB_ICON | THB_TOOLTIP | THB_FLAGS;
            buttons[i].iId = ids[i];
            buttons[i].hIcon = hicons[i];
            wcsncpy_s(buttons[i].szTip, tips[i], _TRUNCATE);
            buttons[i].dwFlags = flags;
        }

        const HRESULT hr = added_
                               ? taskbar_->ThumbBarUpdateButtons(hwnd_, 3, buttons)
                               : taskbar_->ThumbBarAddButtons(hwnd_, 3, buttons);
        if (FAILED(hr)) {
            err_out = QStringLiteral("ITaskbarList3::%1 failed (0x%2)")
                          .arg(added_ ? QStringLiteral("ThumbBarUpdateButtons") : QStringLiteral("ThumbBarAddButtons"))
                          .arg(static_cast<uint32_t>(hr), 8, 16, QLatin1Char('0'));
            return false;
        }
        added_ = true;
        has_last_state_ = true;
        last_state_ = desired;
        return true;
    }

    bool is_added() const noexcept { return added_; }

    void close() noexcept {
        if (taskbar_) {
            if (added_) {
                QString ignored;
                update(false, false, true, ignored);
            }
            taskbar_.Reset();
        }
        for (HICON &ic : icons_) {
            if (ic) {
                DestroyIcon(ic);
                ic = nullptr;
            }
        }
        added_ = false;
        has_last_state_ = false;
        if (co_uninit_) {
            CoUninitialize();
            co_uninit_ = false;
        }
    }

private:
    struct StateTuple {
        bool playing = false;
        bool enabled = false;
        bool hidden = false;
        bool operator==(const StateTuple &o) const noexcept {
            return playing == o.playing && enabled == o.enabled && hidden == o.hidden;
        }
    };

    HWND hwnd_ = nullptr;
    Microsoft::WRL::ComPtr<ITaskbarList3> taskbar_;
    std::array<HICON, 4> icons_{};
    bool added_ = false;
    bool co_uninit_ = false;
    bool has_last_state_ = false;
    StateTuple last_state_{};
};

struct PendingArtworkJob {
    Microsoft::WRL::ComPtr<StoreAsyncOp> operation;
    Microsoft::WRL::ComPtr<ABI::Windows::Storage::Streams::IRandomAccessStream> stream;
    Microsoft::WRL::ComPtr<ABI::Windows::Storage::Streams::IDataWriter> writer;
    QString metadata_key;
};

} // namespace
#endif

struct WindowsMediaIntegration::Impl {
#ifdef _WIN32
    HWND hwnd = nullptr;
    UINT taskbar_message = 0;
    bool ro_uninit = false;
    std::shared_ptr<CallbackBridge> bridge;
    std::unique_ptr<TaskbarThumbToolbar> taskbar;

    Microsoft::WRL::ComPtr<ABI::Windows::Media::ISystemMediaTransportControls> smtc;
    Microsoft::WRL::ComPtr<ABI::Windows::Media::ISystemMediaTransportControls2> smtc2;
    EventRegistrationToken btn_token{};
    bool has_btn_token = false;
    EventRegistrationToken seek_token{};
    bool has_seek_token = false;

    QString metadata_key;
    Microsoft::WRL::ComPtr<ABI::Windows::Storage::Streams::IRandomAccessStream> active_art_stream;
    QMap<int, PendingArtworkJob> art_jobs;
    int art_serial = 0;

    void close_smtc(WindowsMediaIntegration *self) {
        if (bridge) {
            /* Keep bridge alive for taskbar if needed, or callers detach on full close */
        }
        if (smtc2 && has_seek_token) {
            smtc2->remove_PlaybackPositionChangeRequested(seek_token);
            has_seek_token = false;
        }
        smtc2.Reset();
        if (smtc) {
            if (has_btn_token) {
                smtc->remove_ButtonPressed(btn_token);
                has_btn_token = false;
            }
            smtc->put_IsEnabled(false);
            Microsoft::WRL::ComPtr<ABI::Windows::Media::ISystemMediaTransportControlsDisplayUpdater> updater;
            if (SUCCEEDED(smtc->get_DisplayUpdater(&updater)) && updater) {
                updater->ClearAll();
                updater->Update();
            }
            smtc.Reset();
        }
        if (active_art_stream) {
            close_winrt_object(active_art_stream.Get());
            active_art_stream.Reset();
        }
        for (auto it = art_jobs.begin(); it != art_jobs.end(); ++it) {
            if (it->operation) {
                Microsoft::WRL::ComPtr<ABI::Windows::Foundation::IAsyncInfo> async_info;
                if (SUCCEEDED(it->operation.As(&async_info)) && async_info) {
                    async_info->Cancel();
                    async_info->Close();
                }
            }
            if (it->writer) {
                Microsoft::WRL::ComPtr<ABI::Windows::Storage::Streams::IOutputStream> detached;
                it->writer->DetachStream(&detached);
                close_winrt_object(it->writer.Get());
            }
            if (it->stream) {
                close_winrt_object(it->stream.Get());
            }
        }
        art_jobs.clear();
        (void)self;
    }

    bool init_smtc(WindowsMediaIntegration *self, QString &err_out) {
        using Microsoft::WRL::ComPtr;
        using Microsoft::WRL::Wrappers::HStringReference;

        ComPtr<ISystemMediaTransportControlsInterop> interop;
        HStringReference smtc_cls(RuntimeClass_Windows_Media_SystemMediaTransportControls);
        HRESULT hr = RoGetActivationFactory(smtc_cls.Get(), IID_PPV_ARGS(&interop));
        if (hr == CO_E_NOTINITIALIZED) {
            const HRESULT ro_hr = RoInitialize(RO_INIT_SINGLETHREADED);
            if (ro_hr == S_OK || ro_hr == S_FALSE) {
                ro_uninit = true;
            }
            hr = RoGetActivationFactory(smtc_cls.Get(), IID_PPV_ARGS(&interop));
        }
        if (FAILED(hr) || !interop) {
            err_out = QStringLiteral("RoGetActivationFactory(SystemMediaTransportControls) failed (0x%1)")
                          .arg(static_cast<uint32_t>(hr), 8, 16, QLatin1Char('0'));
            return false;
        }

        hr = interop->GetForWindow(hwnd, IID_PPV_ARGS(&smtc));
        if (FAILED(hr) || !smtc) {
            err_out = QStringLiteral("ISystemMediaTransportControlsInterop::GetForWindow failed (0x%1)")
                          .arg(static_cast<uint32_t>(hr), 8, 16, QLatin1Char('0'));
            return false;
        }

        auto bridge_ref = bridge;
        auto btn_cb = Microsoft::WRL::Callback<ButtonPressedHandler>(
            [bridge_ref](auto *, auto *args) noexcept -> HRESULT {
                if (!args || !bridge_ref) return S_OK;
                ABI::Windows::Media::SystemMediaTransportControlsButton btn{};
                if (FAILED(args->get_Button(&btn))) return S_OK;
                switch (btn) {
                    case ABI::Windows::Media::SystemMediaTransportControlsButton_Play:
                        bridge_ref->post(QStringLiteral("play"));
                        break;
                    case ABI::Windows::Media::SystemMediaTransportControlsButton_Pause:
                        bridge_ref->post(QStringLiteral("pause"));
                        break;
                    case ABI::Windows::Media::SystemMediaTransportControlsButton_Stop:
                        bridge_ref->post(QStringLiteral("stop"));
                        break;
                    case ABI::Windows::Media::SystemMediaTransportControlsButton_Next:
                        bridge_ref->post(QStringLiteral("next"));
                        break;
                    case ABI::Windows::Media::SystemMediaTransportControlsButton_Previous:
                        bridge_ref->post(QStringLiteral("previous"));
                        break;
                    default:
                        break;
                }
                return S_OK;
            }
        );
        hr = smtc->add_ButtonPressed(btn_cb.Get(), &btn_token);
        if (FAILED(hr)) {
            close_smtc(self);
            err_out = QStringLiteral("ISystemMediaTransportControls::add_ButtonPressed failed (0x%1)")
                          .arg(static_cast<uint32_t>(hr), 8, 16, QLatin1Char('0'));
            return false;
        }
        has_btn_token = true;

        if (SUCCEEDED(smtc.As(&smtc2)) && smtc2) {
            auto seek_cb = Microsoft::WRL::Callback<PositionChangeHandler>(
                [bridge_ref](auto *, auto *args) noexcept -> HRESULT {
                    if (!args || !bridge_ref) return S_OK;
                    ABI::Windows::Foundation::TimeSpan ts{};
                    if (SUCCEEDED(args->get_RequestedPlaybackPosition(&ts))) {
                        const qlonglong secs = static_cast<qlonglong>(
                            std::max<int64_t>(0, std::llround(static_cast<double>(ts.Duration) / 10000000.0))
                        );
                        bridge_ref->post(QStringLiteral("seek"), 0, secs);
                    }
                    return S_OK;
                }
            );
            if (SUCCEEDED(smtc2->add_PlaybackPositionChangeRequested(seek_cb.Get(), &seek_token))) {
                has_seek_token = true;
            }
        }

        smtc->put_IsPlayEnabled(true);
        smtc->put_IsPauseEnabled(true);
        smtc->put_IsStopEnabled(true);
        return true;
    }

    void update_smtc_metadata(WindowsMediaIntegration *self, MediaController *media, bool present, const QString &new_key) {
        using Microsoft::WRL::ComPtr;
        using Microsoft::WRL::Wrappers::HStringReference;

        if (!smtc) return;
        ComPtr<ABI::Windows::Media::ISystemMediaTransportControlsDisplayUpdater> updater;
        if (FAILED(smtc->get_DisplayUpdater(&updater)) || !updater) {
            return;
        }
        updater->ClearAll();
        if (active_art_stream) {
            close_winrt_object(active_art_stream.Get());
            active_art_stream.Reset();
        }

        if (present && media) {
            const QueueItem &item = media->current_item();
            const TrackMetadataInfo &meta = media->current_meta();

            updater->put_Type(ABI::Windows::Media::MediaPlaybackType_Music);
            ComPtr<ABI::Windows::Media::IMusicDisplayProperties> music;
            if (SUCCEEDED(updater->get_MusicProperties(&music)) && music) {
                QString title = meta.tags.value(QStringLiteral("title")).trimmed();
                if (title.isEmpty()) {
                    title = item.is_cd_track ? item.display_name() : QFileInfo(item.file_path).completeBaseName();
                }
                const QString artist = meta.tags.value(QStringLiteral("artist")).trimmed();
                const QString album = meta.tags.value(QStringLiteral("album")).trimmed();

                ScopedHString h_title(title);
                ScopedHString h_artist(artist);
                music->put_Title(h_title.get());
                music->put_Artist(h_artist.get());

                ComPtr<ABI::Windows::Media::IMusicDisplayProperties2> music2;
                if (SUCCEEDED(music.As(&music2)) && music2) {
                    ScopedHString h_album(album);
                    music2->put_AlbumTitle(h_album.get());
                }
            }

            QByteArray artwork = meta.art_bytes;
            if (artwork.isEmpty()) {
                QFile def_art(QStringLiteral(":/assets/default-album-art.png"));
                if (def_art.open(QIODevice::ReadOnly)) {
                    artwork = def_art.readAll();
                }
            }
            if (!artwork.isEmpty()) {
                ComPtr<IInspectable> stream_insp;
                ComPtr<ABI::Windows::Storage::Streams::IRandomAccessStream> mem_stream;
                HStringReference stream_cls(RuntimeClass_Windows_Storage_Streams_InMemoryRandomAccessStream);
                if (SUCCEEDED(RoActivateInstance(stream_cls.Get(), &stream_insp)) &&
                    stream_insp &&
                    SUCCEEDED(stream_insp.As(&mem_stream)) &&
                    mem_stream) {
                    ComPtr<ABI::Windows::Storage::Streams::IOutputStream> out_stream;
                    ComPtr<ABI::Windows::Storage::Streams::IDataWriterFactory> dw_factory;
                    ComPtr<ABI::Windows::Storage::Streams::IDataWriter> writer;
                    HStringReference dw_cls(RuntimeClass_Windows_Storage_Streams_DataWriter);
                    if (SUCCEEDED(mem_stream.As(&out_stream)) &&
                        out_stream &&
                        SUCCEEDED(RoGetActivationFactory(dw_cls.Get(), IID_PPV_ARGS(&dw_factory))) &&
                        dw_factory &&
                        SUCCEEDED(dw_factory->CreateDataWriter(out_stream.Get(), &writer)) &&
                        writer) {
                        if (SUCCEEDED(writer->WriteBytes(
                                static_cast<UINT32>(artwork.size()),
                                reinterpret_cast<BYTE *>(artwork.data())))) {
                            ComPtr<StoreAsyncOp> store_op;
                            if (SUCCEEDED(writer->StoreAsync(&store_op)) && store_op) {
                                const int serial = ++art_serial;
                                PendingArtworkJob job;
                                job.operation = store_op;
                                job.stream = mem_stream;
                                job.writer = writer;
                                job.metadata_key = new_key;
                                art_jobs.insert(serial, job);

                                auto bridge_ref = bridge;
                                auto done_cb = Microsoft::WRL::Callback<StoreCompletedHandler>(
                                    [bridge_ref, serial](auto *, auto) noexcept -> HRESULT {
                                        if (bridge_ref) {
                                            bridge_ref->post(QStringLiteral("artwork-ready"), 0, serial);
                                        }
                                        return S_OK;
                                    }
                                );
                                store_op->put_Completed(done_cb.Get());
                            } else {
                                ComPtr<ABI::Windows::Storage::Streams::IOutputStream> det;
                                writer->DetachStream(&det);
                                close_winrt_object(writer.Get());
                                close_winrt_object(mem_stream.Get());
                            }
                        } else {
                            ComPtr<ABI::Windows::Storage::Streams::IOutputStream> det;
                            writer->DetachStream(&det);
                            close_winrt_object(writer.Get());
                            close_winrt_object(mem_stream.Get());
                        }
                    } else {
                        close_winrt_object(mem_stream.Get());
                    }
                }
            }
        }
        updater->Update();
        (void)self;
    }

    void finish_artwork_job(MediaController *media, int serial) {
        using Microsoft::WRL::ComPtr;
        using Microsoft::WRL::Wrappers::HStringReference;

        auto it = art_jobs.find(serial);
        if (it == art_jobs.end()) return;
        PendingArtworkJob job = it.value();
        art_jobs.erase(it);

        bool attached_to_smtc = false;
        UINT32 stored_bytes = 0;
        if (job.operation && SUCCEEDED(job.operation->GetResults(&stored_bytes))) {
            if (smtc && media && media->has_queued_tracks() && job.metadata_key == metadata_key && job.stream) {
                job.stream->Seek(0);
                ComPtr<ABI::Windows::Storage::Streams::IRandomAccessStreamReferenceStatics> ref_statics;
                ComPtr<ABI::Windows::Storage::Streams::IRandomAccessStreamReference> stream_ref;
                ComPtr<ABI::Windows::Media::ISystemMediaTransportControlsDisplayUpdater> updater;
                HStringReference ref_cls(RuntimeClass_Windows_Storage_Streams_RandomAccessStreamReference);
                if (SUCCEEDED(RoGetActivationFactory(ref_cls.Get(), IID_PPV_ARGS(&ref_statics))) &&
                    ref_statics &&
                    SUCCEEDED(ref_statics->CreateFromStream(job.stream.Get(), &stream_ref)) &&
                    stream_ref &&
                    SUCCEEDED(smtc->get_DisplayUpdater(&updater)) &&
                    updater) {
                    if (SUCCEEDED(updater->put_Thumbnail(stream_ref.Get())) && SUCCEEDED(updater->Update())) {
                        if (active_art_stream) {
                            close_winrt_object(active_art_stream.Get());
                        }
                        active_art_stream = job.stream;
                        attached_to_smtc = true;
                    }
                }
            }
        }

        if (job.writer) {
            ComPtr<ABI::Windows::Storage::Streams::IOutputStream> detached;
            job.writer->DetachStream(&detached);
            close_winrt_object(job.writer.Get());
        }
        if (!attached_to_smtc && job.stream) {
            close_winrt_object(job.stream.Get());
        }
        if (job.operation) {
            ComPtr<ABI::Windows::Foundation::IAsyncInfo> async_info;
            if (SUCCEEDED(job.operation.As(&async_info)) && async_info) {
                async_info->Close();
            }
        }
    }
#endif
};

WindowsMediaIntegration::WindowsMediaIntegration(QWidget *window, MediaController *media)
    : QObject(window),
      window_(window),
      media_(media),
      impl_(std::make_unique<Impl>()) {

    connect(this, &WindowsMediaIntegration::command_queued,
            this, &WindowsMediaIntegration::dispatch_command,
            Qt::QueuedConnection);

    timer_ = new QTimer(this);
    timer_->setInterval(500);
    connect(timer_, &QTimer::timeout, this, &WindowsMediaIntegration::refresh);

#ifdef _WIN32
    if (!window_ || !media_ || QGuiApplication::platformName() != QStringLiteral("windows")) {
        return;
    }

    impl_->hwnd = reinterpret_cast<HWND>(window_->winId());
    if (!impl_->hwnd) {
        return;
    }

    impl_->bridge = std::make_shared<CallbackBridge>(this);
    impl_->taskbar_message = RegisterWindowMessageW(L"TaskbarButtonCreated");
    if (!impl_->taskbar_message) {
        report_once(QStringLiteral("Windows thumbnail controls unavailable: RegisterWindowMessageW(TaskbarButtonCreated) failed."));
    }

    if (QCoreApplication *app = QCoreApplication::instance()) {
        app->installNativeEventFilter(this);
        app->installEventFilter(this);
    }
    active_ = true;

    QString smtc_err;
    if (impl_->init_smtc(this, smtc_err)) {
        report_once(QStringLiteral("Windows system media controls connected; awaiting taskbar thumbnail registration."));
    } else {
        report_once(QStringLiteral("Windows system media controls unavailable: %1").arg(smtc_err));
        impl_->close_smtc(this);
    }

    connect(media_, &MediaController::changed, this, &WindowsMediaIntegration::refresh);
    connect(media_, &MediaController::track_loaded, this, &WindowsMediaIntegration::on_track_loaded);
    timer_->start();
    refresh();
#endif
}

WindowsMediaIntegration::~WindowsMediaIntegration() {
    close();
}

void WindowsMediaIntegration::report_once(const QString &message) {
    if (!media_ || message.isEmpty() || reported_messages_.contains(message)) {
        return;
    }
    reported_messages_.insert(message);
    emit media_->status(message);
}

bool WindowsMediaIntegration::eventFilter(QObject *watched, QEvent *event) {
#ifdef _WIN32
    if (!closed_ && impl_ && impl_->smtc && event) {
        const QEvent::Type t = event->type();
        if (t == QEvent::KeyPress || t == QEvent::KeyRelease || t == QEvent::ShortcutOverride) {
            auto *ke = static_cast<QKeyEvent *>(event);
            switch (ke->key()) {
                case Qt::Key_MediaPlay:
                case Qt::Key_MediaPause:
                case Qt::Key_MediaTogglePlayPause:
                case Qt::Key_MediaStop:
                case Qt::Key_MediaNext:
                case Qt::Key_MediaPrevious:
                    event->accept();
                    return true;
                default:
                    break;
            }
        }
    }
#endif
    return QObject::eventFilter(watched, event);
}

bool WindowsMediaIntegration::nativeEventFilter(const QByteArray &eventType, void *message, qintptr *result) {
    (void)eventType;
#ifdef _WIN32
    if (closed_ || !active_ || !impl_ || !message) {
        return false;
    }
    const auto *msg = static_cast<const MSG *>(message);
    if (msg->hwnd != impl_->hwnd) {
        return false;
    }
    if (impl_->taskbar_message != 0 && msg->message == impl_->taskbar_message) {
        emit command_queued(QStringLiteral("taskbar-ready"), 0, 0);
        return false;
    }
    if (msg->message == WM_COMMAND && HIWORD(msg->wParam) == THBN_CLICKED) {
        const UINT id = LOWORD(msg->wParam);
        if (id == kBtnIdPrevious) {
            emit command_queued(QStringLiteral("previous"), 0, 0);
            if (result) *result = 0;
            return true;
        }
        if (id == kBtnIdPlayPause) {
            emit command_queued(QStringLiteral("toggle"), 0, 0);
            if (result) *result = 0;
            return true;
        }
        if (id == kBtnIdNext) {
            emit command_queued(QStringLiteral("next"), 0, 0);
            if (result) *result = 0;
            return true;
        }
    }
    if (impl_->smtc && msg->message == WM_APPCOMMAND) {
        const int cmd = (static_cast<int>(HIWORD(msg->lParam)) & 0x0FFF);
        if (is_transport_appcommand(cmd)) {
            emit command_queued(
                QStringLiteral("appcommand"),
                static_cast<qulonglong>(msg->wParam),
                static_cast<qlonglong>(msg->lParam)
            );
            if (result) *result = 1;
            return true;
        }
    }
#else
    (void)message;
    (void)result;
#endif
    return false;
}

void WindowsMediaIntegration::dispatch_command(const QString &command, qulonglong wparam, qlonglong lparam) {
#ifdef _WIN32
    if (closed_ || !impl_ || !media_) {
        return;
    }
    if (command == QStringLiteral("taskbar-ready")) {
        if (impl_->taskbar) {
            impl_->taskbar->close();
            impl_->taskbar.reset();
        }
        auto tb = std::make_unique<TaskbarThumbToolbar>(impl_->hwnd);
        QString tb_err;
        if (!tb->init(tb_err)) {
            report_once(QStringLiteral("Windows taskbar thumbnail controls unavailable: %1").arg(tb_err));
            return;
        }
        impl_->taskbar = std::move(tb);
        refresh();
        if (impl_->taskbar && impl_->taskbar->is_added()) {
            report_once(QStringLiteral("Windows taskbar thumbnail media controls connected."));
        }
    } else if (command == QStringLiteral("artwork-ready")) {
        impl_->finish_artwork_job(media_, static_cast<int>(lparam));
    } else if (command == QStringLiteral("appcommand")) {
        DefWindowProcW(
            impl_->hwnd,
            WM_APPCOMMAND,
            static_cast<WPARAM>(wparam),
            static_cast<LPARAM>(lparam)
        );
    } else if (command == QStringLiteral("play")) {
        if (!media_->is_playing()) {
            media_->toggle_play();
        }
    } else if (command == QStringLiteral("pause")) {
        if (media_->is_playing()) {
            media_->toggle_play();
        }
    } else if (command == QStringLiteral("toggle")) {
        media_->toggle_play();
    } else if (command == QStringLiteral("stop")) {
        media_->stop();
    } else if (command == QStringLiteral("next")) {
        media_->skip(1);
    } else if (command == QStringLiteral("previous")) {
        media_->skip(-1);
    } else if (command == QStringLiteral("seek")) {
        if (media_->has_loaded_track()) {
            const int max_sec = std::max(0, static_cast<int>(std::lround(media_->duration_seconds())));
            const int req_sec = static_cast<int>(std::clamp<qlonglong>(lparam, 0, max_sec));
            media_->seek_seconds(req_sec);
        }
    }
#else
    (void)command;
    (void)wparam;
    (void)lparam;
#endif
}

void WindowsMediaIntegration::on_track_loaded(const QueueItem &, const TrackMetadataInfo &) {
#ifdef _WIN32
    if (impl_) {
        impl_->metadata_key.clear();
    }
#endif
    refresh();
}

void WindowsMediaIntegration::refresh() {
#ifdef _WIN32
    if (closed_ || !impl_ || !media_) {
        return;
    }

    const bool queued = media_->has_queued_tracks();
    const bool playing = queued && media_->is_playing();
    const bool paused = queued && media_->is_paused();
    const bool present = queued && media_->has_loaded_track();

    if (impl_->taskbar) {
        QString tb_err;
        if (!impl_->taskbar->update(playing, queued, false, tb_err)) {
            report_once(QStringLiteral("Windows taskbar thumbnail controls failed: %1").arg(tb_err));
            impl_->taskbar->close();
            impl_->taskbar.reset();
        }
    }

    if (!impl_->smtc) {
        return;
    }

    impl_->smtc->put_IsEnabled(queued);
    impl_->smtc->put_IsNextEnabled(queued);
    impl_->smtc->put_IsPreviousEnabled(queued);

    const ABI::Windows::Media::MediaPlaybackStatus pb_status =
        playing ? ABI::Windows::Media::MediaPlaybackStatus_Playing
                : ((present && paused) ? ABI::Windows::Media::MediaPlaybackStatus_Paused
                                       : ABI::Windows::Media::MediaPlaybackStatus_Stopped);
    if (FAILED(impl_->smtc->put_PlaybackStatus(pb_status))) {
        report_once(QStringLiteral("Windows system media controls failed updating playback status."));
        impl_->close_smtc(this);
        return;
    }

    QString cur_key;
    if (present) {
        const QueueItem &item = media_->current_item();
        const TrackMetadataInfo &meta = media_->current_meta();
        cur_key = QStringLiteral("%1|%2|%3|%4|%5")
                      .arg(item.identity(),
                           meta.tags.value(QStringLiteral("title")),
                           meta.tags.value(QStringLiteral("artist")),
                           meta.tags.value(QStringLiteral("album")))
                      .arg(meta.art_bytes.size());
    }
    if (cur_key != impl_->metadata_key || (!present && impl_->active_art_stream)) {
        impl_->metadata_key = cur_key;
        impl_->update_smtc_metadata(this, media_, present, cur_key);
    }

    if (impl_->smtc2) {
        const double dur = present ? std::max(0.0, media_->duration_seconds()) : 0.0;
        const double pos = present ? std::clamp(media_->position_seconds(), 0.0, dur) : 0.0;

        Microsoft::WRL::ComPtr<IInspectable> tl_insp;
        Microsoft::WRL::ComPtr<ABI::Windows::Media::ISystemMediaTransportControlsTimelineProperties> timeline;
        Microsoft::WRL::Wrappers::HStringReference tl_cls(
            RuntimeClass_Windows_Media_SystemMediaTransportControlsTimelineProperties
        );
        if (SUCCEEDED(RoActivateInstance(tl_cls.Get(), &tl_insp)) &&
            tl_insp &&
            SUCCEEDED(tl_insp.As(&timeline)) &&
            timeline) {
            const ABI::Windows::Foundation::TimeSpan zero_ts{0};
            const ABI::Windows::Foundation::TimeSpan end_ts{static_cast<INT64>(std::llround(dur * 10000000.0))};
            const ABI::Windows::Foundation::TimeSpan pos_ts{static_cast<INT64>(std::llround(pos * 10000000.0))};
            timeline->put_StartTime(zero_ts);
            timeline->put_MinSeekTime(zero_ts);
            timeline->put_EndTime(end_ts);
            timeline->put_MaxSeekTime(end_ts);
            timeline->put_Position(pos_ts);
            impl_->smtc2->UpdateTimelineProperties(timeline.Get());
        }
    }
#endif
}

void WindowsMediaIntegration::close() {
    if (closed_) {
        return;
    }
    closed_ = true;
    if (timer_) {
        timer_->stop();
    }
#ifdef _WIN32
    if (impl_ && impl_->bridge) {
        impl_->bridge->detach();
    }
    if (active_) {
        if (QCoreApplication *app = QCoreApplication::instance()) {
            app->removeNativeEventFilter(this);
            app->removeEventFilter(this);
        }
        active_ = false;
    }
    if (media_) {
        disconnect(media_, &MediaController::changed, this, &WindowsMediaIntegration::refresh);
        disconnect(media_, &MediaController::track_loaded, this, &WindowsMediaIntegration::on_track_loaded);
    }
    if (impl_) {
        impl_->close_smtc(this);
        if (impl_->taskbar) {
            impl_->taskbar->close();
            impl_->taskbar.reset();
        }
        if (impl_->ro_uninit) {
            RoUninitialize();
            impl_->ro_uninit = false;
        }
    }
#endif
}

} // namespace zlaf::qt
