#include "platform/win_platform_bridge.hpp"
#include "logic/studio_album.hpp"
#include "logic/studio_json.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <set>

#if !defined(_WIN32) && defined(ZLAF_HAS_GDK_PIXBUF)
  #include <gdk-pixbuf/gdk-pixbuf.h>
#endif

#ifdef _WIN32
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #include <windows.h>
  #include <dwmapi.h>
  #include <objbase.h>
  #include <roapi.h>
  #include <shellapi.h>
  #include <shobjidl.h>
  #include <systemmediatransportcontrolsinterop.h>
  #include <wincodec.h>
  #include <windows.foundation.h>
  #include <windows.media.h>
  #include <windows.storage.streams.h>
  #include <winstring.h>
  #include <wrl/client.h>
  #include <wrl/event.h>
  #include <wrl/wrappers/corewrappers.h>
#endif

namespace zlaf::studio::platform {

#ifdef _WIN32
namespace {

constexpr UINT kBtnIdPrevious = 0x7A10;
constexpr UINT kBtnIdPlayPause = 0x7A11;
constexpr UINT kBtnIdNext = 0x7A12;

std::wstring u8_to_w(std::string_view s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

std::string w_to_u8(std::wstring_view w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::string hex_hresult(HRESULT hr) {
    char buf[16]{};
    std::snprintf(buf, sizeof(buf), "0x%08X", static_cast<unsigned>(hr));
    return buf;
}

using RtlGetVersionFn = LONG(WINAPI *)(PRTL_OSVERSIONINFOW);

RTL_OSVERSIONINFOW query_real_windows_version() noexcept {
    RTL_OSVERSIONINFOW info{};
    info.dwOSVersionInfoSize = sizeof(info);
    if (HMODULE ntdll = GetModuleHandleW(L"ntdll.dll")) {
        auto fn = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(ntdll, "RtlGetVersion"));
        if (fn && fn(&info) == 0) {
            return info;
        }
    }
    return info;
}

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
    explicit ScopedHString(std::string_view utf8) noexcept {
        const std::wstring w = u8_to_w(utf8);
        if (!w.empty()) {
            WindowsCreateString(w.c_str(), static_cast<UINT32>(w.size()), &hstr_);
        }
    }
    ~ScopedHString() {
        if (hstr_) WindowsDeleteString(hstr_);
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

enum class ThumbShape {
    Previous = 0,
    Play = 1,
    Pause = 2,
    Next = 3
};

/* Pure C++ anti-aliased 20x20 BGRA32 HICON generator (zero Qt/GDI+ dependencies). */
HICON create_thumb_hicon(ThumbShape shape) {
    constexpr int W = 20;
    constexpr int H = 20;
    std::array<uint8_t, W * H * 4> bgra{};

    auto fill_rect = [&](float x0, float y0, float x1, float y1) {
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) {
                const float fx = static_cast<float>(x) + 0.5f;
                const float fy = static_cast<float>(y) + 0.5f;
                if (fx >= x0 && fx <= x1 && fy >= y0 && fy <= y1) {
                    const size_t idx = static_cast<size_t>(y * W + x) * 4u;
                    bgra[idx + 0] = 0xDC;
                    bgra[idx + 1] = 0xDC;
                    bgra[idx + 2] = 0xDC;
                    bgra[idx + 3] = 0xFF;
                }
            }
        }
    };

    /* 4x supersampled triangle rasterizer for crisp diagonal edges */
    auto fill_tri = [&](float ax, float ay, float bx, float by, float cx, float cy) {
        auto edge = [](float x0, float y0, float x1, float y1, float px, float py) {
            return (px - x0) * (y1 - y0) - (py - y0) * (x1 - x0);
        };
        const float area = edge(ax, ay, bx, by, cx, cy);
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) {
                int hits = 0;
                for (int sy = 0; sy < 4; ++sy) {
                    for (int sx = 0; sx < 4; ++sx) {
                        const float px = static_cast<float>(x) + (static_cast<float>(sx) + 0.5f) * 0.25f;
                        const float py = static_cast<float>(y) + (static_cast<float>(sy) + 0.5f) * 0.25f;
                        const float w0 = edge(bx, by, cx, cy, px, py);
                        const float w1 = edge(cx, cy, ax, ay, px, py);
                        const float w2 = edge(ax, ay, bx, by, px, py);
                        if (area >= 0.0f) {
                            if (w0 >= 0.0f && w1 >= 0.0f && w2 >= 0.0f) ++hits;
                        } else {
                            if (w0 <= 0.0f && w1 <= 0.0f && w2 <= 0.0f) ++hits;
                        }
                    }
                }
                if (hits > 0) {
                    const uint8_t alpha = static_cast<uint8_t>((hits * 255) / 16);
                    const size_t idx = static_cast<size_t>(y * W + x) * 4u;
                    if (alpha > bgra[idx + 3]) {
                        bgra[idx + 0] = 0xDC;
                        bgra[idx + 1] = 0xDC;
                        bgra[idx + 2] = 0xDC;
                        bgra[idx + 3] = alpha;
                    }
                }
            }
        }
    };

    if (shape == ThumbShape::Pause) {
        fill_rect(5.0f, 4.0f, 9.0f, 16.0f);
        fill_rect(12.0f, 4.0f, 16.0f, 16.0f);
    } else if (shape == ThumbShape::Previous) {
        fill_rect(3.0f, 4.0f, 6.0f, 16.0f);
        fill_tri(16.0f, 4.0f, 6.0f, 10.0f, 16.0f, 16.0f);
    } else if (shape == ThumbShape::Play) {
        fill_tri(5.0f, 4.0f, 16.0f, 10.0f, 5.0f, 16.0f);
    } else if (shape == ThumbShape::Next) {
        fill_tri(4.0f, 4.0f, 14.0f, 10.0f, 4.0f, 16.0f);
        fill_rect(14.0f, 4.0f, 17.0f, 16.0f);
    }

    std::array<BYTE, 80> and_mask{};
    return CreateIcon(nullptr, W, H, 1, 32, and_mask.data(), bgra.data());
}

class ScopedCoInit {
public:
    ScopedCoInit() {
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        uninit_ = (hr == S_OK || hr == S_FALSE);
    }
    ~ScopedCoInit() {
        if (uninit_) CoUninitialize();
    }
private:
    bool uninit_ = false;
};

class TaskbarThumbToolbar {
public:
    explicit TaskbarThumbToolbar(HWND hwnd) : hwnd_(hwnd) {}
    ~TaskbarThumbToolbar() { close(); }

    bool init(std::string &err_out) {
        const HRESULT co_hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        if (co_hr == S_OK || co_hr == S_FALSE) {
            co_uninit_ = true;
        } else if (co_hr != RPC_E_CHANGED_MODE) {
            err_out = "CoInitializeEx failed (" + hex_hresult(co_hr) + ")";
            return false;
        }

        HRESULT hr = CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&taskbar_));
        if (FAILED(hr) || !taskbar_) {
            close();
            err_out = "CoCreateInstance(ITaskbarList3) failed (" + hex_hresult(hr) + ")";
            return false;
        }
        hr = taskbar_->HrInit();
        if (FAILED(hr)) {
            close();
            err_out = "ITaskbarList3::HrInit failed (" + hex_hresult(hr) + ")";
            return false;
        }

        const std::array<ThumbShape, 4> shapes = {
            ThumbShape::Previous, ThumbShape::Play, ThumbShape::Pause, ThumbShape::Next
        };
        for (size_t i = 0; i < 4; ++i) {
            icons_[i] = create_thumb_hicon(shapes[i]);
            if (!icons_[i]) {
                close();
                err_out = "CreateIcon failed for taskbar thumbnail transport button.";
                return false;
            }
        }
        return true;
    }

    bool update(bool playing, bool enabled, bool hidden, std::string &err_out) {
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
            err_out = std::string("ITaskbarList3::") +
                      (added_ ? "ThumbBarUpdateButtons" : "ThumbBarAddButtons") +
                      " failed (" + hex_hresult(hr) + ")";
            return false;
        }
        added_ = true;
        has_last_state_ = true;
        last_state_ = desired;
        return true;
    }

    void set_progress(uint64_t completed, uint64_t total, bool active, bool indeterminate, bool error_state) {
        if (!taskbar_ || !hwnd_) return;
        if (!active) {
            taskbar_->SetProgressState(hwnd_, TBPF_NOPROGRESS);
            return;
        }
        if (indeterminate) {
            taskbar_->SetProgressState(hwnd_, TBPF_INDETERMINATE);
            return;
        }
        taskbar_->SetProgressState(hwnd_, error_state ? TBPF_ERROR : TBPF_NORMAL);
        if (total > 0) {
            taskbar_->SetProgressValue(hwnd_, std::min(completed, total), total);
        }
    }

    bool is_added() const noexcept { return added_; }

    void close() noexcept {
        if (taskbar_) {
            if (hwnd_) taskbar_->SetProgressState(hwnd_, TBPF_NOPROGRESS);
            if (added_) {
                std::string ignored;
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
    std::string artwork_key;
};

struct SmtcCallbackBridge {
    std::mutex mtx;
    UiDispatcher *dispatcher = nullptr;
    std::weak_ptr<int> guard;
    std::function<void(const std::string &, uint64_t, int64_t)> on_cmd;

    void post(std::string cmd, uint64_t wp = 0, int64_t lp = 0) {
        std::lock_guard<std::mutex> lk(mtx);
        if (!dispatcher || !on_cmd) return;
        auto fn = on_cmd;
        post_guarded(dispatcher, guard, [fn = std::move(fn), cmd = std::move(cmd), wp, lp]() {
            fn(cmd, wp, lp);
        });
    }

    void detach() {
        std::lock_guard<std::mutex> lk(mtx);
        dispatcher = nullptr;
        on_cmd = nullptr;
    }
};

BOOL CALLBACK monitor_enum_cb(HMONITOR hmon, HDC, LPRECT, LPARAM lparam) {
    auto *out = reinterpret_cast<std::vector<MonitorWorkArea> *>(lparam);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(hmon, &mi)) {
        MonitorWorkArea area{};
        area.x = mi.rcWork.left;
        area.y = mi.rcWork.top;
        area.width = std::max<int>(320, mi.rcWork.right - mi.rcWork.left);
        area.height = std::max<int>(240, mi.rcWork.bottom - mi.rcWork.top);
        if (mi.dwFlags & MONITORINFOF_PRIMARY) {
            out->insert(out->begin(), area);
        } else {
            out->push_back(area);
        }
    }
    return TRUE;
}

} // namespace
#endif

bool windows_mica_supported() noexcept {
#ifdef _WIN32
    if (is_windows_remote_session()) return false;
    const auto ver = query_real_windows_version();
    return ver.dwMajorVersion > 10 || (ver.dwMajorVersion == 10 && ver.dwBuildNumber >= 22621);
#else
    return false;
#endif
}

bool is_windows_high_contrast() noexcept {
#ifdef _WIN32
    HIGHCONTRASTW hc{};
    hc.cbSize = sizeof(hc);
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0)) {
        return (hc.dwFlags & HCF_HIGHCONTRASTON) != 0;
    }
#endif
    return false;
}

bool is_windows_remote_session() noexcept {
#ifdef _WIN32
    return GetSystemMetrics(SM_REMOTESESSION) != 0;
#else
    return false;
#endif
}

bool is_windows_dark_app_theme() noexcept {
#ifdef _WIN32
    DWORD val = 1;
    DWORD cb = sizeof(val);
    const LSTATUS st = RegGetValueW(
        HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"AppsUseLightTheme",
        RRF_RT_REG_DWORD,
        nullptr,
        &val,
        &cb
    );
    if (st == ERROR_SUCCESS) {
        return val == 0;
    }
#endif
    return true;
}

std::string windows_os_display_label() {
#ifdef _WIN32
    const auto ver = query_real_windows_version();
    if (ver.dwBuildNumber >= 22000) {
        return "Windows 11 (Build " + std::to_string(ver.dwBuildNumber) + ")";
    }
    if (ver.dwMajorVersion > 0) {
        return "Windows " + std::to_string(ver.dwMajorVersion) + "." +
               std::to_string(ver.dwMinorVersion) + " (Build " + std::to_string(ver.dwBuildNumber) + ")";
    }
    return "Windows";
#else
    std::string distro = "Linux";
    std::ifstream osrel("/etc/os-release");
    if (osrel) {
        std::string line;
        while (std::getline(osrel, line)) {
            if (line.rfind("PRETTY_NAME=", 0) == 0) {
                std::string v = line.substr(12);
                if (v.size() >= 2 && v.front() == '"' && v.back() == '"') {
                    v = v.substr(1, v.size() - 2);
                }
                if (!v.empty()) distro = v;
                break;
            }
        }
    }
    const char *wl = std::getenv("WAYLAND_DISPLAY");
    return distro + ((wl && wl[0]) ? " (Wayland)" : " (X11)");
#endif
}

std::string apply_win32_window_chrome(
    void *raw_hwnd,
    bool dark,
    std::optional<bool> mica,
    bool layered_alpha,
    int opacity_percent
) {
#ifdef _WIN32
    HWND hwnd = static_cast<HWND>(raw_hwnd);
    if (!hwnd || !IsWindow(hwnd)) return {};

    std::string warn;
    BOOL dark_val = dark ? TRUE : FALSE;
    HRESULT hr = DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark_val, sizeof(dark_val));
    if (FAILED(hr)) {
        warn = "Windows title-bar theme failed (" + hex_hresult(hr) + ").";
    }

    if (mica.has_value() && windows_mica_supported() && !is_windows_high_contrast()) {
        int backdrop = *mica ? 2 /* DWMSBT_MAINWINDOW */ : 1 /* DWMSBT_NONE */;
        hr = DwmSetWindowAttribute(hwnd, 38 /* DWMWA_SYSTEMBACKDROP_TYPE */, &backdrop, sizeof(backdrop));
        if (FAILED(hr) && warn.empty()) {
            warn = "Windows Mica request failed (" + hex_hresult(hr) + ").";
        }
    }

    const LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    const int clamped_pct = std::clamp(opacity_percent, 40, 100);
    const bool want_layer = layered_alpha && clamped_pct < 100 && !is_windows_high_contrast() && !is_windows_remote_session();
    if (want_layer) {
        if ((ex & WS_EX_LAYERED) == 0) {
            SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex | WS_EX_LAYERED);
        }
        const BYTE alpha = static_cast<BYTE>((clamped_pct * 255 + 50) / 100);
        SetLayeredWindowAttributes(hwnd, 0, alpha, LWA_ALPHA);
    } else if ((ex & WS_EX_LAYERED) != 0) {
        SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA);
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex & ~static_cast<LONG_PTR>(WS_EX_LAYERED));
    }

    return warn;
#else
    (void)raw_hwnd;
    (void)dark;
    (void)mica;
    (void)layered_alpha;
    (void)opacity_percent;
    return {};
#endif
}

std::string_view aero_glass_tier_label(AeroGlassTier tier) noexcept {
    switch (tier) {
    case AeroGlassTier::Off: return "off";
    case AeroGlassTier::Unavailable: return "unavailable (solid chrome)";
    case AeroGlassTier::VistaBlurBehind: return "Vista/7 DWM blur-behind";
    case AeroGlassTier::Win10AccentBlur: return "DWM glass sheet + Windows 10 accent blur";
    case AeroGlassTier::Win11Backdrop: return "DWM glass sheet + Windows 11 system backdrop";
    case AeroGlassTier::TransparentOnly: return "DWM glass sheet (no blur on Windows 8)";
    }
    return "unknown";
}

#ifdef _WIN32
namespace {

/* Undocumented user32 accent API (Windows 10 Start/Action Center glass). */
struct AccentPolicy {
    int accent_state;
    int accent_flags;
    DWORD gradient_color;
    int animation_id;
};
struct WindowCompositionAttribData {
    int attrib;
    void *data;
    SIZE_T size;
};
constexpr int kWcaAccentPolicy = 19;
constexpr int kAccentDisabled = 0;
constexpr int kAccentEnableBlurBehind = 3;
using SetWindowCompositionAttributeFn = BOOL(WINAPI *)(HWND, WindowCompositionAttribData *);

bool set_win10_accent(HWND hwnd, int state) {
    static const auto fn = reinterpret_cast<SetWindowCompositionAttributeFn>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute"));
    if (!fn) return false;
    AccentPolicy policy{state, 0, 0, 0};
    WindowCompositionAttribData data{kWcaAccentPolicy, &policy, sizeof(policy)};
    return fn(hwnd, &data) != FALSE;
}

/* What winit installs for transparent surfaces: per-pixel alpha, empty blur region. */
void restore_per_pixel_alpha(HWND hwnd) {
    HRGN empty = CreateRectRgn(0, 0, -1, -1);
    DWM_BLURBEHIND bb{};
    bb.dwFlags = DWM_BB_ENABLE | DWM_BB_BLURREGION;
    bb.fEnable = TRUE;
    bb.hRgnBlur = empty;
    DwmEnableBlurBehindWindow(hwnd, &bb);
    if (empty) DeleteObject(empty);
}

} // namespace
#endif

AeroGlassResult apply_win32_aero_glass(void *raw_hwnd, bool enable, bool prefer_mica) {
    AeroGlassResult out;
#ifdef _WIN32
    HWND hwnd = static_cast<HWND>(raw_hwnd);
    if (!hwnd || !IsWindow(hwnd)) {
        out.tier = AeroGlassTier::Unavailable;
        out.detail = "No native window handle.";
        return out;
    }
    const auto ver = query_real_windows_version();
    const bool win10 = ver.dwMajorVersion >= 10;
    const bool win11_backdrop = windows_mica_supported();

    BOOL composition = FALSE;
    const bool comp_ok = SUCCEEDED(DwmIsCompositionEnabled(&composition)) && composition;
    const bool blocked = !comp_ok || is_windows_high_contrast() || is_windows_remote_session();

    if (!enable || blocked) {
        MARGINS none{0, 0, 0, 0};
        DwmExtendFrameIntoClientArea(hwnd, &none);
        restore_per_pixel_alpha(hwnd);
        if (win10 && !win11_backdrop) set_win10_accent(hwnd, kAccentDisabled);
        out.tier = enable ? AeroGlassTier::Unavailable : AeroGlassTier::Off;
        if (enable) {
            out.detail = !comp_ok ? "Desktop composition is off; using solid themed chrome."
                       : is_windows_high_contrast() ? "High contrast is on; using solid themed chrome."
                                                    : "Remote session; using solid themed chrome.";
        }
        return out;
    }

    MARGINS sheet{-1, -1, -1, -1};
    HRESULT hr = DwmExtendFrameIntoClientArea(hwnd, &sheet);
    if (FAILED(hr)) {
        out.tier = AeroGlassTier::Unavailable;
        out.detail = "DwmExtendFrameIntoClientArea failed (" + hex_hresult(hr) + ").";
        return out;
    }
    DWM_BLURBEHIND bb{};
    bb.dwFlags = DWM_BB_ENABLE;
    bb.fEnable = TRUE;
    bb.hRgnBlur = nullptr;
    hr = DwmEnableBlurBehindWindow(hwnd, &bb);
    if (FAILED(hr)) {
        out.detail = "DwmEnableBlurBehindWindow failed (" + hex_hresult(hr) + ").";
    }

    out.active = true;
    if (ver.dwMajorVersion == 6 && ver.dwMinorVersion <= 1) {
        out.tier = AeroGlassTier::VistaBlurBehind;
    } else if (win11_backdrop) {
        int backdrop = prefer_mica ? 2 /* DWMSBT_MAINWINDOW */ : 3 /* DWMSBT_TRANSIENTWINDOW */;
        hr = DwmSetWindowAttribute(hwnd, 38 /* DWMWA_SYSTEMBACKDROP_TYPE */, &backdrop, sizeof(backdrop));
        out.tier = SUCCEEDED(hr) ? AeroGlassTier::Win11Backdrop : AeroGlassTier::TransparentOnly;
        if (FAILED(hr)) out.detail = "Windows 11 backdrop request failed (" + hex_hresult(hr) + ").";
    } else if (win10) {
        out.tier = set_win10_accent(hwnd, kAccentEnableBlurBehind) ? AeroGlassTier::Win10AccentBlur
                                                                   : AeroGlassTier::TransparentOnly;
    } else {
        out.tier = AeroGlassTier::TransparentOnly;
    }
    return out;
#else
    (void)raw_hwnd;
    (void)enable;
    (void)prefer_mica;
    out.tier = AeroGlassTier::Unavailable;
    return out;
#endif
}

void apply_win32_app_icon(void *raw_hwnd) {
#ifdef _WIN32
    HWND hwnd = static_cast<HWND>(raw_hwnd);
    if (!hwnd || !IsWindow(hwnd)) {
        return;
    }
    // Resource 101 ICON from apps/studio/win32/zlaf_studio.rc (LoadIcon shares; do not DestroyIcon).
    HICON icon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(101));
    if (!icon) {
        return;
    }
    SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(icon));
    SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(icon));
#else
    (void)raw_hwnd;
#endif
}

std::vector<MonitorWorkArea> enumerate_win32_monitors() {
    std::vector<MonitorWorkArea> out;
#ifdef _WIN32
    EnumDisplayMonitors(nullptr, nullptr, monitor_enum_cb, reinterpret_cast<LPARAM>(&out));
    if (out.empty()) {
        RECT rc{};
        if (SystemParametersInfoW(SPI_GETWORKAREA, 0, &rc, 0)) {
            out.push_back(MonitorWorkArea{
                rc.left,
                rc.top,
                std::max<int>(320, rc.right - rc.left),
                std::max<int>(240, rc.bottom - rc.top)
            });
        }
    }
#endif
    return out;
}

std::vector<std::string> pick_open_files_win32(
    void *owner_hwnd,
    std::string_view title,
    std::string_view initial_dir,
    const std::vector<FileDialogFilter> &filters,
    bool allow_multi_select
) {
    std::vector<std::string> results;
#ifdef _WIN32
    ScopedCoInit co;
    Microsoft::WRL::ComPtr<IFileOpenDialog> dlg;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))) || !dlg) {
        return results;
    }

    DWORD opts = 0;
    dlg->GetOptions(&opts);
    opts |= FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST;
    if (allow_multi_select) opts |= FOS_ALLOWMULTISELECT;
    dlg->SetOptions(opts);

    if (!title.empty()) {
        const std::wstring wt = u8_to_w(title);
        dlg->SetTitle(wt.c_str());
    }

    std::vector<std::pair<std::wstring, std::wstring>> wfilters;
    std::vector<COMDLG_FILTERSPEC> specs;
    if (!filters.empty()) {
        wfilters.reserve(filters.size());
        specs.reserve(filters.size());
        for (const auto &f : filters) {
            wfilters.emplace_back(u8_to_w(f.label), u8_to_w(f.pattern));
            specs.push_back(COMDLG_FILTERSPEC{wfilters.back().first.c_str(), wfilters.back().second.c_str()});
        }
        dlg->SetFileTypes(static_cast<UINT>(specs.size()), specs.data());
        dlg->SetFileTypeIndex(1);
    }

    if (!initial_dir.empty()) {
        const std::wstring wdir = u8_to_w(path_to_native_u8(u8_to_path(initial_dir)));
        Microsoft::WRL::ComPtr<IShellItem> folder_item;
        if (SUCCEEDED(SHCreateItemFromParsingName(wdir.c_str(), nullptr, IID_PPV_ARGS(&folder_item))) && folder_item) {
            dlg->SetFolder(folder_item.Get());
        }
    }

    if (FAILED(dlg->Show(static_cast<HWND>(owner_hwnd)))) {
        return results;
    }

    if (allow_multi_select) {
        Microsoft::WRL::ComPtr<IShellItemArray> arr;
        if (SUCCEEDED(dlg->GetResults(&arr)) && arr) {
            DWORD count = 0;
            arr->GetCount(&count);
            for (DWORD i = 0; i < count; ++i) {
                Microsoft::WRL::ComPtr<IShellItem> item;
                if (SUCCEEDED(arr->GetItemAt(i, &item)) && item) {
                    PWSTR psz = nullptr;
                    if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &psz)) && psz) {
                        results.push_back(w_to_u8(psz));
                        CoTaskMemFree(psz);
                    }
                }
            }
        }
    } else {
        Microsoft::WRL::ComPtr<IShellItem> item;
        if (SUCCEEDED(dlg->GetResult(&item)) && item) {
            PWSTR psz = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &psz)) && psz) {
                results.push_back(w_to_u8(psz));
                CoTaskMemFree(psz);
            }
        }
    }
#else
    (void)owner_hwnd;
    (void)title;
    (void)initial_dir;
    (void)filters;
    (void)allow_multi_select;
#endif
    return results;
}

std::string pick_save_file_win32(
    void *owner_hwnd,
    std::string_view title,
    std::string_view initial_path,
    std::string_view default_ext,
    const std::vector<FileDialogFilter> &filters
) {
#ifdef _WIN32
    ScopedCoInit co;
    Microsoft::WRL::ComPtr<IFileSaveDialog> dlg;
    if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))) || !dlg) {
        return {};
    }

    DWORD opts = 0;
    dlg->GetOptions(&opts);
    opts |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_OVERWRITEPROMPT;
    dlg->SetOptions(opts);

    if (!title.empty()) {
        const std::wstring wt = u8_to_w(title);
        dlg->SetTitle(wt.c_str());
    }
    if (!default_ext.empty()) {
        std::string ext(default_ext);
        if (!ext.empty() && ext.front() == '.') ext.erase(ext.begin());
        const std::wstring wext = u8_to_w(ext);
        dlg->SetDefaultExtension(wext.c_str());
    }

    std::vector<std::pair<std::wstring, std::wstring>> wfilters;
    std::vector<COMDLG_FILTERSPEC> specs;
    if (!filters.empty()) {
        wfilters.reserve(filters.size());
        specs.reserve(filters.size());
        for (const auto &f : filters) {
            wfilters.emplace_back(u8_to_w(f.label), u8_to_w(f.pattern));
            specs.push_back(COMDLG_FILTERSPEC{wfilters.back().first.c_str(), wfilters.back().second.c_str()});
        }
        dlg->SetFileTypes(static_cast<UINT>(specs.size()), specs.data());
        dlg->SetFileTypeIndex(1);
    }

    if (!initial_path.empty()) {
        const auto fp = u8_to_path(initial_path);
        const auto dir = fp.has_parent_path() ? fp.parent_path() : fp;
        const std::wstring wdir = u8_to_w(path_to_native_u8(dir));
        Microsoft::WRL::ComPtr<IShellItem> folder_item;
        if (SUCCEEDED(SHCreateItemFromParsingName(wdir.c_str(), nullptr, IID_PPV_ARGS(&folder_item))) && folder_item) {
            dlg->SetFolder(folder_item.Get());
        }
        if (fp.has_filename() && !std::filesystem::is_directory(fp)) {
            const std::wstring wname = fp.filename().wstring();
            dlg->SetFileName(wname.c_str());
        }
    }

    if (FAILED(dlg->Show(static_cast<HWND>(owner_hwnd)))) {
        return {};
    }

    Microsoft::WRL::ComPtr<IShellItem> item;
    if (SUCCEEDED(dlg->GetResult(&item)) && item) {
        PWSTR psz = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &psz)) && psz) {
            std::string out = w_to_u8(psz);
            CoTaskMemFree(psz);
            return out;
        }
    }
#else
    (void)owner_hwnd;
    (void)title;
    (void)initial_path;
    (void)default_ext;
    (void)filters;
#endif
    return {};
}

std::string pick_folder_win32(
    void *owner_hwnd,
    std::string_view title,
    std::string_view initial_dir
) {
#ifdef _WIN32
    ScopedCoInit co;
    Microsoft::WRL::ComPtr<IFileOpenDialog> dlg;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))) || !dlg) {
        return {};
    }
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    opts |= FOS_FORCEFILESYSTEM | FOS_PICKFOLDERS | FOS_PATHMUSTEXIST;
    dlg->SetOptions(opts);

    if (!title.empty()) {
        const std::wstring wt = u8_to_w(title);
        dlg->SetTitle(wt.c_str());
    }
    if (!initial_dir.empty()) {
        const std::wstring wdir = u8_to_w(path_to_native_u8(u8_to_path(initial_dir)));
        Microsoft::WRL::ComPtr<IShellItem> folder_item;
        if (SUCCEEDED(SHCreateItemFromParsingName(wdir.c_str(), nullptr, IID_PPV_ARGS(&folder_item))) && folder_item) {
            dlg->SetFolder(folder_item.Get());
        }
    }
    if (FAILED(dlg->Show(static_cast<HWND>(owner_hwnd)))) {
        return {};
    }
    Microsoft::WRL::ComPtr<IShellItem> item;
    if (SUCCEEDED(dlg->GetResult(&item)) && item) {
        PWSTR psz = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &psz)) && psz) {
            std::string out = w_to_u8(psz);
            CoTaskMemFree(psz);
            return out;
        }
    }
#else
    (void)owner_hwnd;
    (void)title;
    (void)initial_dir;
#endif
    return {};
}

/* JPEG has no alpha. WIC's 32bppRGBA converter can leave every alpha byte at 0, and
 * Slint draws straight-zero alpha as fully invisible. Promote that case to opaque. */
static void promote_wiped_alpha(RgbaImageBuffer &image) {
    if (image.pixels.size() < 4) return;
    uint8_t max_a = 0;
    bool color = false;
    for (size_t i = 0; i + 3 < image.pixels.size(); i += 4) {
        max_a = std::max(max_a, image.pixels[i + 3]);
        color = color || image.pixels[i] != 0 || image.pixels[i + 1] != 0 || image.pixels[i + 2] != 0;
    }
    if (max_a == 0 && color) {
        for (size_t i = 3; i < image.pixels.size(); i += 4) {
            image.pixels[i] = 255;
        }
    }
}

bool decode_image_bytes_rgba(std::span<const uint8_t> bytes, RgbaImageBuffer &out) {
    if (bytes.empty()) return false;

    /* If input is a raw 7ZART container, unwrap to PNG/BMP image bytes first via lib7zlaf */
    std::vector<uint8_t> unwrapped;
    std::span<const uint8_t> img_span = bytes;
    if (bytes.size() >= 6 && std::memcmp(bytes.data(), "7ZART", 5) == 0) {
        uint8_t *dec_bytes = nullptr;
        size_t dec_len = 0;
        char mime[32]{};
        int32_t w = 0, h = 0;
        if (zlaf_decode_7zart_buffer(bytes.data(), bytes.size(), &dec_bytes, &dec_len, mime, sizeof(mime), &w, &h) == ZLAF_OK &&
            dec_bytes && dec_len > 0) {
            unwrapped.assign(dec_bytes, dec_bytes + dec_len);
            zlaf_free_buffer(dec_bytes);
            img_span = unwrapped;
        } else {
            if (dec_bytes) zlaf_free_buffer(dec_bytes);
            return false;
        }
    }

#ifdef _WIN32
    ScopedCoInit co;
    Microsoft::WRL::ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(
            CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)
        )) || !factory) {
        return false;
    }

    Microsoft::WRL::ComPtr<IWICStream> stream;
    if (FAILED(factory->CreateStream(&stream)) || !stream) return false;
    if (FAILED(stream->InitializeFromMemory(
            const_cast<BYTE *>(img_span.data()), static_cast<DWORD>(img_span.size())
        ))) {
        return false;
    }

    Microsoft::WRL::ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(factory->CreateDecoderFromStream(
            stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder
        )) || !decoder) {
        return false;
    }

    Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame)) || !frame) return false;

    UINT w = 0, h = 0;
    if (FAILED(frame->GetSize(&w, &h)) || w == 0 || h == 0 || w > 8192 || h > 8192) {
        return false;
    }

    Microsoft::WRL::ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(&converter)) || !converter) return false;
    /* 32bppBGRA sets alpha to 255 for sources without an alpha channel (JPEG).
     * 32bppRGBA does not, which made album covers fully transparent in Slint. */
    if (FAILED(converter->Initialize(
            frame.Get(),
            GUID_WICPixelFormat32bppBGRA,
            WICBitmapDitherTypeNone,
            nullptr,
            0.0,
            WICBitmapPaletteTypeCustom
        ))) {
        return false;
    }

    const uint32_t stride = w * 4u;
    std::vector<uint8_t> bgra(static_cast<size_t>(stride) * h);
    if (FAILED(converter->CopyPixels(nullptr, stride, static_cast<UINT>(bgra.size()), bgra.data()))) {
        return false;
    }
    std::vector<uint8_t> pixels(bgra.size());
    for (size_t i = 0; i + 3 < bgra.size(); i += 4) {
        pixels[i + 0] = bgra[i + 2];
        pixels[i + 1] = bgra[i + 1];
        pixels[i + 2] = bgra[i + 0];
        pixels[i + 3] = bgra[i + 3];
    }

    static std::atomic<uint64_t> g_next_cache_id{1};
    out.width = w;
    out.height = h;
    out.stride = stride;
    out.pixels = std::move(pixels);
    out.cache_id = g_next_cache_id.fetch_add(1, std::memory_order_relaxed);
    promote_wiped_alpha(out);
    return true;
#elif defined(ZLAF_HAS_GDK_PIXBUF)
    GdkPixbufLoader *loader = gdk_pixbuf_loader_new();
    if (!loader) return false;
    GError *err = nullptr;
    const gboolean wrote = gdk_pixbuf_loader_write(
        loader,
        reinterpret_cast<const guchar *>(img_span.data()),
        static_cast<gsize>(img_span.size()),
        &err
    );
    if (err) {
        g_error_free(err);
        err = nullptr;
    }
    const gboolean closed = gdk_pixbuf_loader_close(loader, &err);
    if (err) {
        g_error_free(err);
        err = nullptr;
    }
    if (!wrote && !closed) {
        g_object_unref(loader);
        return false;
    }
    GdkPixbuf *pb = gdk_pixbuf_loader_get_pixbuf(loader);
    if (!pb) {
        g_object_unref(loader);
        return false;
    }
    const int w_i = gdk_pixbuf_get_width(pb);
    const int h_i = gdk_pixbuf_get_height(pb);
    const int n_ch = gdk_pixbuf_get_n_channels(pb);
    const int rowstride = gdk_pixbuf_get_rowstride(pb);
    const guchar *src_px = gdk_pixbuf_get_pixels(pb);
    if (w_i <= 0 || h_i <= 0 || w_i > 8192 || h_i > 8192 || (n_ch != 3 && n_ch != 4) || !src_px) {
        g_object_unref(loader);
        return false;
    }
    const uint32_t w = static_cast<uint32_t>(w_i);
    const uint32_t h = static_cast<uint32_t>(h_i);
    const uint32_t stride = w * 4u;
    std::vector<uint8_t> pixels(static_cast<size_t>(stride) * h);
    for (uint32_t y = 0; y < h; ++y) {
        const guchar *srow = src_px + static_cast<size_t>(y) * static_cast<size_t>(rowstride);
        uint8_t *drow = pixels.data() + static_cast<size_t>(y) * stride;
        if (n_ch == 4) {
            std::memcpy(drow, srow, stride);
        } else {
            for (uint32_t x = 0; x < w; ++x) {
                drow[x * 4u + 0] = srow[x * 3u + 0];
                drow[x * 4u + 1] = srow[x * 3u + 1];
                drow[x * 4u + 2] = srow[x * 3u + 2];
                drow[x * 4u + 3] = 255u;
            }
        }
    }
    g_object_unref(loader);
    static std::atomic<uint64_t> g_next_cache_id{1};
    out.width = w;
    out.height = h;
    out.stride = stride;
    out.pixels = std::move(pixels);
    out.cache_id = g_next_cache_id.fetch_add(1, std::memory_order_relaxed);
    promote_wiped_alpha(out);
    return true;
#else
    (void)img_span;
    (void)out;
    return false;
#endif
}

struct WinPlatformBridge::Impl {
    PlayerController *player = nullptr;
    UiDispatcher *dispatcher = nullptr;
    std::function<void(const std::string &)> status_reporter;
    UiLifetimeToken lifetime;
    std::vector<uint8_t> default_artwork_png;
    std::set<std::string> reported_messages;
    bool closed = false;

#ifdef _WIN32
    HWND hwnd = nullptr;
    UINT taskbar_message = 0;
    bool ro_uninit = false;
    std::shared_ptr<SmtcCallbackBridge> bridge;
    std::unique_ptr<TaskbarThumbToolbar> taskbar;

    Microsoft::WRL::ComPtr<ABI::Windows::Media::ISystemMediaTransportControls> smtc;
    Microsoft::WRL::ComPtr<ABI::Windows::Media::ISystemMediaTransportControls2> smtc2;
    EventRegistrationToken btn_token{};
    bool has_btn_token = false;
    EventRegistrationToken seek_token{};
    bool has_seek_token = false;

    std::string metadata_key;
    std::string active_artwork_key;
    std::string pending_artwork_key;
    Microsoft::WRL::ComPtr<ABI::Windows::Storage::Streams::IRandomAccessStream> active_art_stream;
    std::map<int, PendingArtworkJob> art_jobs;
    int art_serial = 0;

    void report_once(const std::string &msg) {
        if (msg.empty() || !status_reporter) return;
        if (reported_messages.insert(msg).second) {
            status_reporter(msg);
        }
    }

    void close_smtc() {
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
        active_artwork_key.clear();
        pending_artwork_key.clear();
        for (auto &[_, job] : art_jobs) {
            if (job.operation) {
                Microsoft::WRL::ComPtr<ABI::Windows::Foundation::IAsyncInfo> async_info;
                if (SUCCEEDED(job.operation.As(&async_info)) && async_info) {
                    async_info->Cancel();
                    async_info->Close();
                }
            }
            if (job.writer) {
                Microsoft::WRL::ComPtr<ABI::Windows::Storage::Streams::IOutputStream> det;
                job.writer->DetachStream(&det);
                close_winrt_object(job.writer.Get());
            }
            if (job.stream) {
                close_winrt_object(job.stream.Get());
            }
        }
        art_jobs.clear();
    }

    bool init_smtc(std::string &err_out) {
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
            err_out = "RoGetActivationFactory(SystemMediaTransportControls) failed (" + hex_hresult(hr) + ")";
            return false;
        }

        hr = interop->GetForWindow(hwnd, IID_PPV_ARGS(&smtc));
        if (FAILED(hr) || !smtc) {
            err_out = "ISystemMediaTransportControlsInterop::GetForWindow failed (" + hex_hresult(hr) + ")";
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
                    bridge_ref->post("play");
                    break;
                case ABI::Windows::Media::SystemMediaTransportControlsButton_Pause:
                    bridge_ref->post("pause");
                    break;
                case ABI::Windows::Media::SystemMediaTransportControlsButton_Stop:
                    bridge_ref->post("stop");
                    break;
                case ABI::Windows::Media::SystemMediaTransportControlsButton_Next:
                    bridge_ref->post("next");
                    break;
                case ABI::Windows::Media::SystemMediaTransportControlsButton_Previous:
                    bridge_ref->post("previous");
                    break;
                default:
                    break;
                }
                return S_OK;
            }
        );
        hr = smtc->add_ButtonPressed(btn_cb.Get(), &btn_token);
        if (FAILED(hr)) {
            close_smtc();
            err_out = "ISystemMediaTransportControls::add_ButtonPressed failed (" + hex_hresult(hr) + ")";
            return false;
        }
        has_btn_token = true;

        if (SUCCEEDED(smtc.As(&smtc2)) && smtc2) {
            auto seek_cb = Microsoft::WRL::Callback<PositionChangeHandler>(
                [bridge_ref](auto *, auto *args) noexcept -> HRESULT {
                    if (!args || !bridge_ref) return S_OK;
                    ABI::Windows::Foundation::TimeSpan ts{};
                    if (SUCCEEDED(args->get_RequestedPlaybackPosition(&ts))) {
                        const int64_t secs = std::max<int64_t>(
                            0, static_cast<int64_t>(std::llround(static_cast<double>(ts.Duration) / 10000000.0))
                        );
                        bridge_ref->post("seek", 0, secs);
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

    static std::string compute_artwork_dedup_key(
        const QueueItem &item,
        const TrackMetadataInfo &meta,
        const std::vector<uint8_t> &default_png
    ) {
        if (item.album_container && !item.art_id.empty()) {
            return "v6:" + item.album_container->canonical_path + "#" + item.art_id;
        }
        const std::vector<uint8_t> &art = !meta.art_bytes.empty() ? meta.art_bytes : default_png;
        if (art.empty()) return {};
        uint64_t h = 14695981039346656037ULL;
        const size_t n = art.size();
        const size_t head = std::min<size_t>(n, 256);
        for (size_t i = 0; i < head; ++i) {
            h ^= static_cast<uint64_t>(art[i]);
            h *= 1099511628211ULL;
        }
        if (n > 256) {
            for (size_t i = n - 256; i < n; ++i) {
                h ^= static_cast<uint64_t>(art[i]);
                h *= 1099511628211ULL;
            }
        }
        return "bytes:" + std::to_string(n) + ":" + std::to_string(h);
    }

    void cancel_pending_art_jobs() {
        for (auto &[_, job] : art_jobs) {
            if (job.operation) {
                Microsoft::WRL::ComPtr<ABI::Windows::Foundation::IAsyncInfo> async_info;
                if (SUCCEEDED(job.operation.As(&async_info)) && async_info) {
                    async_info->Cancel();
                    async_info->Close();
                }
            }
            if (job.writer) {
                Microsoft::WRL::ComPtr<ABI::Windows::Storage::Streams::IOutputStream> det;
                job.writer->DetachStream(&det);
                close_winrt_object(job.writer.Get());
            }
            if (job.stream) {
                close_winrt_object(job.stream.Get());
            }
        }
        art_jobs.clear();
        pending_artwork_key.clear();
    }

    void update_smtc_metadata(bool present, const std::string &desired_art_key) {
        using Microsoft::WRL::ComPtr;
        using Microsoft::WRL::Wrappers::HStringReference;

        if (!smtc) return;
        ComPtr<ABI::Windows::Media::ISystemMediaTransportControlsDisplayUpdater> updater;
        if (FAILED(smtc->get_DisplayUpdater(&updater)) || !updater) return;

        if (!present || !player) {
            cancel_pending_art_jobs();
            updater->ClearAll();
            if (active_art_stream) {
                close_winrt_object(active_art_stream.Get());
                active_art_stream.Reset();
            }
            active_artwork_key.clear();
            updater->Update();
            return;
        }

        const QueueItem &item = player->current_item();
        const TrackMetadataInfo &meta = player->current_meta();

        const bool art_already_live = !desired_art_key.empty() &&
                                      desired_art_key == active_artwork_key &&
                                      active_art_stream != nullptr;
        const bool art_already_inflight = !desired_art_key.empty() &&
                                          desired_art_key == pending_artwork_key &&
                                          !art_jobs.empty();

        if (!art_already_live && !art_already_inflight) {
            cancel_pending_art_jobs();
            if (desired_art_key.empty()) {
                updater->put_Thumbnail(nullptr);
                if (active_art_stream) {
                    close_winrt_object(active_art_stream.Get());
                    active_art_stream.Reset();
                }
                active_artwork_key.clear();
            }
        }

        updater->put_Type(ABI::Windows::Media::MediaPlaybackType_Music);
        ComPtr<ABI::Windows::Media::IMusicDisplayProperties> music;
        if (SUCCEEDED(updater->get_MusicProperties(&music)) && music) {
            std::string title = trim_ascii(meta.tag_value("title"));
            if (title.empty()) {
                if (!trim_ascii(item.title).empty()) {
                    title = trim_ascii(item.title);
                } else {
                    title = item.is_cd_track ? item.display_name() : path_to_u8(u8_to_path(item.file_path).stem());
                }
            }
            std::string artist = trim_ascii(meta.tag_value("artist"));
            if (artist.empty()) artist = trim_ascii(item.artist);
            std::string album = trim_ascii(meta.tag_value("album"));
            if (album.empty()) album = trim_ascii(item.album);
            std::string album_artist = trim_ascii(meta.tag_value("album_artist"));
            if (album_artist.empty() && item.album_container && item.album_container->album_meta.album_artist[0]) {
                album_artist = trim_ascii(item.album_container->album_meta.album_artist);
            }
            const int track_num = item.track_number > 0
                                      ? item.track_number
                                      : std::max(0, std::atoi(meta.tag_value("tracknumber").c_str()));

            ScopedHString h_title(title);
            ScopedHString h_artist(artist);
            ScopedHString h_album_artist(album_artist);
            music->put_Title(h_title.get());
            music->put_Artist(h_artist.get());
            music->put_AlbumArtist(h_album_artist.get());

            ComPtr<ABI::Windows::Media::IMusicDisplayProperties2> music2;
            if (SUCCEEDED(music.As(&music2)) && music2) {
                ScopedHString h_album(album);
                music2->put_AlbumTitle(h_album.get());
                music2->put_TrackNumber(static_cast<UINT32>(std::max(0, track_num)));
            }
        }

        updater->Update();

        if (!desired_art_key.empty() && !art_already_live && !art_already_inflight) {
            const std::vector<uint8_t> *artwork_ptr = nullptr;
            if (item.album_container && !item.art_id.empty()) {
                const auto &cached = item.album_container->get_artwork_bytes(item.art_id);
                if (!cached.empty()) artwork_ptr = &cached;
            }
            if (!artwork_ptr && !meta.art_bytes.empty()) {
                artwork_ptr = &meta.art_bytes;
            }
            if (!artwork_ptr && !default_artwork_png.empty()) {
                artwork_ptr = &default_artwork_png;
            }
            if (artwork_ptr && !artwork_ptr->empty()) {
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
                                static_cast<UINT32>(artwork_ptr->size()),
                                const_cast<BYTE *>(artwork_ptr->data())))) {
                            ComPtr<StoreAsyncOp> store_op;
                            if (SUCCEEDED(writer->StoreAsync(&store_op)) && store_op) {
                                const int serial = ++art_serial;
                                PendingArtworkJob job;
                                job.operation = store_op;
                                job.stream = mem_stream;
                                job.writer = writer;
                                job.artwork_key = desired_art_key;
                                pending_artwork_key = desired_art_key;
                                art_jobs[serial] = std::move(job);

                                auto bridge_ref = bridge;
                                auto done_cb = Microsoft::WRL::Callback<StoreCompletedHandler>(
                                    [bridge_ref, serial](auto *, auto) noexcept -> HRESULT {
                                        if (bridge_ref) bridge_ref->post("artwork-ready", 0, serial);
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
    }

    void finish_artwork_job(int serial) {
        using Microsoft::WRL::ComPtr;
        using Microsoft::WRL::Wrappers::HStringReference;

        auto it = art_jobs.find(serial);
        if (it == art_jobs.end()) return;
        PendingArtworkJob job = std::move(it->second);
        art_jobs.erase(it);
        if (pending_artwork_key == job.artwork_key && art_jobs.empty()) {
            pending_artwork_key.clear();
        }

        bool attached_to_smtc = false;
        UINT32 stored_bytes = 0;
        if (job.operation && SUCCEEDED(job.operation->GetResults(&stored_bytes))) {
            std::string current_desired_art;
            if (player && player->has_queued_tracks() && player->has_loaded_track()) {
                current_desired_art = compute_artwork_dedup_key(
                    player->current_item(), player->current_meta(), default_artwork_png
                );
            }
            if (smtc && !current_desired_art.empty() && job.artwork_key == current_desired_art && job.stream) {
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
                        active_artwork_key = job.artwork_key;
                        attached_to_smtc = true;
                    }
                }
            }
        }

        if (job.writer) {
            ComPtr<ABI::Windows::Storage::Streams::IOutputStream> det;
            job.writer->DetachStream(&det);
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

    void dispatch_command(const std::string &cmd, uint64_t wp, int64_t lp, WinPlatformBridge *owner) {
        if (closed || !player) return;
        if (cmd == "taskbar-ready") {
            if (taskbar) {
                taskbar->close();
                taskbar.reset();
            }
            auto tb = std::make_unique<TaskbarThumbToolbar>(hwnd);
            std::string tb_err;
            if (!tb->init(tb_err)) {
                report_once("Windows taskbar thumbnail controls unavailable: " + tb_err);
                return;
            }
            taskbar = std::move(tb);
            owner->refresh();
            if (taskbar && taskbar->is_added()) {
                report_once("Windows taskbar thumbnail media controls connected.");
            }
        } else if (cmd == "artwork-ready") {
            finish_artwork_job(static_cast<int>(lp));
        } else if (cmd == "appcommand") {
            DefWindowProcW(hwnd, WM_APPCOMMAND, static_cast<WPARAM>(wp), static_cast<LPARAM>(lp));
        } else if (cmd == "play") {
            if (!player->is_playing()) player->toggle_play_pause();
        } else if (cmd == "pause") {
            if (player->is_playing()) player->toggle_play_pause();
        } else if (cmd == "toggle") {
            player->toggle_play_pause();
        } else if (cmd == "stop") {
            player->stop();
        } else if (cmd == "next") {
            player->skip(1);
        } else if (cmd == "previous") {
            player->skip(-1);
        } else if (cmd == "seek") {
            if (player->has_loaded_track()) {
                const int max_sec = std::max(0, static_cast<int>(std::lround(player->duration_seconds())));
                const int req_sec = static_cast<int>(std::clamp<int64_t>(lp, 0, max_sec));
                player->seek_seconds(req_sec);
            }
        }
    }
#endif
};

WinPlatformBridge::WinPlatformBridge(
    PlayerController *player,
    UiDispatcher *dispatcher,
    std::function<void(const std::string &)> status_reporter
) : impl_(std::make_unique<Impl>()) {
    impl_->player = player;
    impl_->dispatcher = dispatcher;
    impl_->status_reporter = std::move(status_reporter);
}

WinPlatformBridge::~WinPlatformBridge() {
    close();
}

void WinPlatformBridge::set_default_artwork_bytes(std::vector<uint8_t> png_bytes) {
    if (impl_) impl_->default_artwork_png = std::move(png_bytes);
}

bool WinPlatformBridge::attach(void *raw_hwnd) {
#ifdef _WIN32
    if (!impl_ || impl_->closed || !raw_hwnd || !impl_->player) return false;
    HWND hwnd = static_cast<HWND>(raw_hwnd);
    if (!IsWindow(hwnd)) return false;
    if (impl_->hwnd == hwnd) return true;

    impl_->hwnd = hwnd;
    impl_->bridge = std::make_shared<SmtcCallbackBridge>();
    impl_->bridge->dispatcher = impl_->dispatcher;
    impl_->bridge->guard = impl_->lifetime.weak();
    impl_->bridge->on_cmd = [this](const std::string &cmd, uint64_t wp, int64_t lp) {
        if (impl_) impl_->dispatch_command(cmd, wp, lp, this);
    };

    impl_->taskbar_message = RegisterWindowMessageW(L"TaskbarButtonCreated");
    if (!impl_->taskbar_message) {
        impl_->report_once("Windows thumbnail controls unavailable: RegisterWindowMessageW(TaskbarButtonCreated) failed.");
    }

    std::string smtc_err;
    if (impl_->init_smtc(smtc_err)) {
        impl_->report_once("Windows system media controls connected; awaiting taskbar thumbnail registration.");
    } else {
        impl_->report_once("Windows system media controls unavailable: " + smtc_err);
        impl_->close_smtc();
    }

    /* Also attempt direct taskbar registration if the window is already visible on the taskbar */
    if (IsWindowVisible(hwnd) && !impl_->taskbar) {
        auto tb = std::make_unique<TaskbarThumbToolbar>(hwnd);
        std::string tb_err;
        if (tb->init(tb_err)) {
            impl_->taskbar = std::move(tb);
        }
    }

    refresh();
    return true;
#else
    (void)raw_hwnd;
    return false;
#endif
}

bool WinPlatformBridge::is_attached() const noexcept {
#ifdef _WIN32
    return impl_ && !impl_->closed && impl_->hwnd != nullptr;
#else
    return false;
#endif
}

bool WinPlatformBridge::handle_wndproc(
    void *raw_hwnd,
    uint32_t msg,
    uint64_t wparam,
    int64_t lparam,
    int64_t *out_result
) {
#ifdef _WIN32
    if (!impl_ || impl_->closed || !impl_->hwnd || !impl_->bridge) return false;
    if (static_cast<HWND>(raw_hwnd) != impl_->hwnd) return false;

    if (impl_->taskbar_message != 0 && msg == impl_->taskbar_message) {
        impl_->bridge->post("taskbar-ready");
        return false;
    }
    if (msg == WM_COMMAND && HIWORD(static_cast<WPARAM>(wparam)) == THBN_CLICKED) {
        const UINT id = LOWORD(static_cast<WPARAM>(wparam));
        if (id == kBtnIdPrevious) {
            impl_->bridge->post("previous");
            if (out_result) *out_result = 0;
            return true;
        }
        if (id == kBtnIdPlayPause) {
            impl_->bridge->post("toggle");
            if (out_result) *out_result = 0;
            return true;
        }
        if (id == kBtnIdNext) {
            impl_->bridge->post("next");
            if (out_result) *out_result = 0;
            return true;
        }
    }
    if (impl_->smtc && msg == WM_APPCOMMAND) {
        const int cmd = (static_cast<int>(HIWORD(static_cast<LPARAM>(lparam))) & 0x0FFF);
        if (is_transport_appcommand(cmd)) {
            impl_->bridge->post("appcommand", wparam, lparam);
            if (out_result) *out_result = 1;
            return true;
        }
    }
    if (impl_->smtc && (msg == WM_KEYDOWN || msg == WM_KEYUP || msg == WM_SYSKEYDOWN || msg == WM_SYSKEYUP)) {
        switch (static_cast<UINT>(wparam)) {
        case VK_MEDIA_NEXT_TRACK:
        case VK_MEDIA_PREV_TRACK:
        case VK_MEDIA_STOP:
        case VK_MEDIA_PLAY_PAUSE:
            if (out_result) *out_result = 0;
            return true;
        default:
            break;
        }
    }
#else
    (void)raw_hwnd;
    (void)msg;
    (void)wparam;
    (void)lparam;
    (void)out_result;
#endif
    return false;
}

void WinPlatformBridge::on_track_loaded() {
#ifdef _WIN32
    if (impl_) impl_->metadata_key.clear();
#endif
    refresh();
}

void WinPlatformBridge::refresh() {
#ifdef _WIN32
    if (!impl_ || impl_->closed || !impl_->player) return;

    const bool queued = impl_->player->has_queued_tracks();
    const bool playing = queued && impl_->player->is_playing();
    const bool paused = queued && impl_->player->is_paused();
    const bool present = queued && impl_->player->has_loaded_track();

    if (impl_->taskbar) {
        std::string tb_err;
        if (!impl_->taskbar->update(playing, queued, false, tb_err)) {
            impl_->report_once("Windows taskbar thumbnail controls failed: " + tb_err);
            impl_->taskbar->close();
            impl_->taskbar.reset();
        }
    }

    if (!impl_->smtc) return;

    impl_->smtc->put_IsEnabled(queued);
    impl_->smtc->put_IsNextEnabled(queued);
    impl_->smtc->put_IsPreviousEnabled(queued);

    const ABI::Windows::Media::MediaPlaybackStatus pb_status =
        playing ? ABI::Windows::Media::MediaPlaybackStatus_Playing
                : ((present && paused) ? ABI::Windows::Media::MediaPlaybackStatus_Paused
                                       : ABI::Windows::Media::MediaPlaybackStatus_Stopped);
    if (FAILED(impl_->smtc->put_PlaybackStatus(pb_status))) {
        impl_->report_once("Windows system media controls failed updating playback status.");
        impl_->close_smtc();
        return;
    }

    std::string cur_key;
    std::string desired_art_key;
    if (present) {
        const QueueItem &item = impl_->player->current_item();
        const TrackMetadataInfo &meta = impl_->player->current_meta();
        desired_art_key = Impl::compute_artwork_dedup_key(item, meta, impl_->default_artwork_png);
        const int track_num = item.track_number > 0
                                  ? item.track_number
                                  : std::max(0, std::atoi(meta.tag_value("tracknumber").c_str()));
        cur_key = item.identity() + "|" +
                  std::to_string(track_num) + "|" +
                  meta.tag_value("title") + "|" +
                  item.title + "|" +
                  meta.tag_value("artist") + "|" +
                  item.artist + "|" +
                  meta.tag_value("album") + "|" +
                  item.album + "|" +
                  desired_art_key;
    }
    if (cur_key != impl_->metadata_key || (!present && impl_->active_art_stream)) {
        impl_->metadata_key = cur_key;
        impl_->update_smtc_metadata(present, desired_art_key);
    }

    if (impl_->smtc2) {
        const double dur = present ? std::max(0.0, impl_->player->duration_seconds()) : 0.0;
        const double pos = present ? std::clamp(impl_->player->position_seconds(), 0.0, dur) : 0.0;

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

void WinPlatformBridge::set_taskbar_progress(
    uint64_t completed,
    uint64_t total,
    bool active,
    bool indeterminate,
    bool error_state
) {
#ifdef _WIN32
    if (!impl_ || impl_->closed || !impl_->taskbar) return;
    impl_->taskbar->set_progress(completed, total, active, indeterminate, error_state);
#else
    (void)completed;
    (void)total;
    (void)active;
    (void)indeterminate;
    (void)error_state;
#endif
}

void WinPlatformBridge::close() {
    if (!impl_ || impl_->closed) return;
    impl_->closed = true;
    impl_->lifetime.invalidate();
#ifdef _WIN32
    if (impl_->bridge) {
        impl_->bridge->detach();
    }
    impl_->close_smtc();
    if (impl_->taskbar) {
        impl_->taskbar->close();
        impl_->taskbar.reset();
    }
    if (impl_->ro_uninit) {
        RoUninitialize();
        impl_->ro_uninit = false;
    }
    impl_->hwnd = nullptr;
#endif
}

std::filesystem::path get_win32_executable_dir() {
#ifdef _WIN32
    std::wstring buf(32768, L'\0');
    const DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    if (n > 0 && n < buf.size()) {
        buf.resize(static_cast<size_t>(n));
        std::error_code ec;
        const auto p = std::filesystem::path(buf).parent_path();
        if (!p.empty()) return p;
    }
#elif defined(__linux__)
    std::error_code sym_ec;
    const auto exe = std::filesystem::read_symlink("/proc/self/exe", sym_ec);
    if (!sym_ec && !exe.empty()) {
        const auto p = exe.parent_path();
        if (!p.empty()) return p;
    }
#endif
    std::error_code ec;
    return std::filesystem::current_path(ec);
}

void pin_win32_dll_directory() {
#ifdef _WIN32
    const auto dir = get_win32_executable_dir();
    if (!dir.empty()) {
        const std::wstring w = dir.wstring();
        SetDllDirectoryW(w.c_str());
    }
#endif
}

std::vector<std::string> get_win32_command_line_args_utf8() {
    std::vector<std::string> out;
#ifdef _WIN32
    int argc = 0;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        out.reserve(static_cast<size_t>(std::max(0, argc)));
        for (int i = 0; i < argc; ++i) {
            out.push_back(w_to_u8(argv[i] ? argv[i] : L""));
        }
        LocalFree(argv);
    }
#endif
    return out;
}

void enable_win32_file_drop(void *hwnd, bool enable) {
#ifdef _WIN32
    if (hwnd) {
        DragAcceptFiles(static_cast<HWND>(hwnd), enable ? TRUE : FALSE);
    }
#else
    (void)hwnd;
    (void)enable;
#endif
}

std::vector<std::string> extract_win32_dropped_files(uint64_t wparam_hdrop) {
    std::vector<std::string> out;
#ifdef _WIN32
    HDROP hdrop = reinterpret_cast<HDROP>(static_cast<uintptr_t>(wparam_hdrop));
    if (!hdrop) return out;
    const UINT count = DragQueryFileW(hdrop, 0xFFFFFFFFu, nullptr, 0);
    out.reserve(count);
    for (UINT i = 0; i < count; ++i) {
        const UINT chars = DragQueryFileW(hdrop, i, nullptr, 0);
        if (chars == 0) continue;
        std::wstring wbuf(static_cast<size_t>(chars) + 1u, L'\0');
        const UINT copied = DragQueryFileW(hdrop, i, wbuf.data(), chars + 1u);
        if (copied > 0) {
            wbuf.resize(static_cast<size_t>(copied));
            out.push_back(w_to_u8(wbuf));
        }
    }
    DragFinish(hdrop);
#else
    (void)wparam_hdrop;
#endif
    return out;
}

} // namespace zlaf::studio::platform
