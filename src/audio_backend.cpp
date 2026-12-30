#include "audio_ring.hpp"
#include "zlaf/zlaf_core.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <new>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #include <windows.h>
  #include <objbase.h>
  #include <mmreg.h>
  #include <ks.h>
  #include <ksmedia.h>
  #include <mmdeviceapi.h>
  #include <audioclient.h>
  #include <endpointvolume.h>
  #include <avrt.h>
#elif defined(__linux__) && !defined(__ANDROID__)
  #include <dlfcn.h>
  #include <fcntl.h>
  #include <fstream>
  #include <poll.h>
  #include <sstream>
  #include <unistd.h>
#endif

namespace {

void copy_cstr(char *dst, size_t cap, const char *src) noexcept {
    if (dst == nullptr || cap == 0) {
        return;
    }
    if (src == nullptr) {
        dst[0] = '\0';
        return;
    }
    const size_t n = std::min(cap - 1, std::strlen(src));
    std::memcpy(dst, src, n);
    dst[n] = '\0';
}

void set_err(char *err_out, size_t err_cap, const std::string& msg) noexcept {
    copy_cstr(err_out, err_cap, msg.c_str());
}

// Convert integer PCM (1/2/3/4 bytes LE) into interleaved float32 [-1.0, 1.0] for Shared-mode output.
void pcm_to_float32(
    const uint8_t *pcm,
    size_t frames,
    uint16_t channels,
    uint16_t sample_width,
    float *out_f32
) noexcept {
    const size_t total = frames * static_cast<size_t>(channels);
    if (sample_width == 1) {
        for (size_t i = 0; i < total; ++i) {
            out_f32[i] = static_cast<float>(static_cast<int8_t>(pcm[i])) / 128.0f;
        }
    } else if (sample_width == 2) {
        for (size_t i = 0; i < total; ++i) {
            const uint8_t *p = pcm + i * 2;
            const int16_t s = static_cast<int16_t>(static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8));
            out_f32[i] = static_cast<float>(s) / 32768.0f;
        }
    } else if (sample_width == 3) {
        for (size_t i = 0; i < total; ++i) {
            const uint8_t *p = pcm + i * 3;
            int32_t u = static_cast<int32_t>(p[0]) | (static_cast<int32_t>(p[1]) << 8) | (static_cast<int32_t>(p[2]) << 16);
            if (u & 0x800000) {
                u -= 0x1000000;
            }
            out_f32[i] = static_cast<float>(u) / 8388608.0f;
        }
    } else {
        for (size_t i = 0; i < total; ++i) {
            const uint8_t *p = pcm + i * 4;
            const uint32_t u = static_cast<uint32_t>(p[0])
                             | (static_cast<uint32_t>(p[1]) << 8)
                             | (static_cast<uint32_t>(p[2]) << 16)
                             | (static_cast<uint32_t>(p[3]) << 24);
            out_f32[i] = static_cast<float>(static_cast<double>(static_cast<int32_t>(u)) / 2147483648.0);
        }
    }
}

#ifdef _WIN32

struct ComInitGuard {
    HRESULT hr{E_FAIL};
    bool should_uninit{false};
    ComInitGuard() noexcept {
        hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (SUCCEEDED(hr)) {
            should_uninit = true;
        } else if (hr == RPC_E_CHANGED_MODE) {
            hr = S_OK;
        }
    }
    ~ComInitGuard() {
        if (should_uninit) {
            CoUninitialize();
        }
    }
};

static const PROPERTYKEY kPkeyDeviceFriendlyName = {
    {0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}},
    14
};

static const GUID kSubtypePcm = {
    0x00000001, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}
};

static const GUID kSubtypeIeeeFloat = {
    0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}
};

#ifndef AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM
  #define AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM 0x80000000
#endif
#ifndef AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY
  #define AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY 0x08000000
#endif
#ifndef AUDCLNT_E_INVALID_DEVICE_PERIOD
  #define AUDCLNT_E_INVALID_DEVICE_PERIOD static_cast<HRESULT>(0x88890020)
#endif
#ifndef AUDCLNT_E_BUFFER_SIZE_ERROR
  #define AUDCLNT_E_BUFFER_SIZE_ERROR static_cast<HRESULT>(0x88890016)
#endif

std::string wide_to_utf8(const wchar_t *wstr) {
    if (wstr == nullptr || wstr[0] == L'\0') {
        return {};
    }
    const int needed = WideCharToMultiByte(CP_UTF8, 0, wstr, -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1) {
        return {};
    }
    std::string out(static_cast<size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr, -1, out.data(), needed, nullptr, nullptr);
    return out;
}

std::wstring utf8_to_wide(const char *str) {
    if (str == nullptr || str[0] == '\0') {
        return {};
    }
    const int needed = MultiByteToWideChar(CP_UTF8, 0, str, -1, nullptr, 0);
    if (needed <= 1) {
        return {};
    }
    std::wstring out(static_cast<size_t>(needed - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, str, -1, out.data(), needed);
    return out;
}

DWORD channel_mask_for_count(uint16_t channels) noexcept {
    switch (channels) {
        case 1: return KSAUDIO_SPEAKER_MONO;
        case 2: return KSAUDIO_SPEAKER_STEREO;
        case 4: return KSAUDIO_SPEAKER_QUAD;
        case 6: return KSAUDIO_SPEAKER_5POINT1_SURROUND;
        case 8: return KSAUDIO_SPEAKER_7POINT1_SURROUND;
        default: return 0;
    }
}

void build_waveformat_pcm(
    WAVEFORMATEXTENSIBLE& wf,
    uint32_t sample_rate,
    uint16_t channels,
    uint16_t container_bytes,
    uint16_t valid_bits,
    bool use_plain_wfex
) noexcept {
    std::memset(&wf, 0, sizeof(wf));
    wf.Format.nChannels = channels;
    wf.Format.nSamplesPerSec = sample_rate;
    wf.Format.wBitsPerSample = static_cast<WORD>(container_bytes * 8);
    wf.Format.nBlockAlign = static_cast<WORD>(channels * container_bytes);
    wf.Format.nAvgBytesPerSec = sample_rate * static_cast<DWORD>(wf.Format.nBlockAlign);
    if (use_plain_wfex && channels <= 2 && container_bytes == 2 && valid_bits == 16) {
        wf.Format.wFormatTag = WAVE_FORMAT_PCM;
        wf.Format.cbSize = 0;
    } else {
        wf.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
        wf.Format.cbSize = 22;
        wf.Samples.wValidBitsPerSample = valid_bits;
        wf.dwChannelMask = channel_mask_for_count(channels);
        wf.SubFormat = kSubtypePcm;
    }
}

void build_waveformat_float(
    WAVEFORMATEXTENSIBLE& wf,
    uint32_t sample_rate,
    uint16_t channels
) noexcept {
    std::memset(&wf, 0, sizeof(wf));
    wf.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    wf.Format.nChannels = channels;
    wf.Format.nSamplesPerSec = sample_rate;
    wf.Format.wBitsPerSample = 32;
    wf.Format.nBlockAlign = static_cast<WORD>(channels * 4);
    wf.Format.nAvgBytesPerSec = sample_rate * static_cast<DWORD>(wf.Format.nBlockAlign);
    wf.Format.cbSize = 22;
    wf.Samples.wValidBitsPerSample = 32;
    wf.dwChannelMask = channel_mask_for_count(channels);
    wf.SubFormat = kSubtypeIeeeFloat;
}

std::string get_device_friendly_name(IMMDevice *dev) {
    if (dev == nullptr) {
        return "Unknown WASAPI Endpoint";
    }
    IPropertyStore *props = nullptr;
    if (FAILED(dev->OpenPropertyStore(STGM_READ, &props)) || props == nullptr) {
        return "WASAPI Endpoint";
    }
    PROPVARIANT pv;
    PropVariantInit(&pv);
    std::string name = "WASAPI Endpoint";
    if (SUCCEEDED(props->GetValue(kPkeyDeviceFriendlyName, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal != nullptr) {
        name = wide_to_utf8(pv.pwszVal);
    }
    PropVariantClear(&pv);
    props->Release();
    return name;
}

std::string get_device_id_utf8(IMMDevice *dev) {
    if (dev == nullptr) {
        return {};
    }
    LPWSTR wid = nullptr;
    if (FAILED(dev->GetId(&wid)) || wid == nullptr) {
        return {};
    }
    std::string id = wide_to_utf8(wid);
    CoTaskMemFree(wid);
    return id;
}

// Resolve an explicit MMDevice endpoint (NEVER falls back to default when hw_id is non-empty!).
HRESULT resolve_wasapi_endpoint(
    const char *device_hw_id,
    IMMDevice **out_device,
    std::string& err_msg
) {
    *out_device = nullptr;
    IMMDeviceEnumerator *enumerator = nullptr;
    HRESULT hr = CoCreateInstance(
        __uuidof(MMDeviceEnumerator),
        nullptr,
        CLSCTX_ALL,
        __uuidof(IMMDeviceEnumerator),
        reinterpret_cast<void**>(&enumerator)
    );
    if (FAILED(hr) || enumerator == nullptr) {
        err_msg = "Failed to initialize Windows MMDeviceEnumerator.";
        return FAILED(hr) ? hr : E_FAIL;
    }

    if (device_hw_id != nullptr && device_hw_id[0] != '\0') {
        const std::wstring wid = utf8_to_wide(device_hw_id);
        hr = enumerator->GetDevice(wid.c_str(), out_device);
        if (FAILED(hr) || *out_device == nullptr) {
            enumerator->Release();
            err_msg = std::string("Requested WASAPI output device '") + device_hw_id +
                      "' is unavailable (no silent fallback to another audio output).";
            return FAILED(hr) ? hr : E_FAIL;
        }
        DWORD state = 0;
        if (SUCCEEDED((*out_device)->GetState(&state)) && state != DEVICE_STATE_ACTIVE) {
            (*out_device)->Release();
            *out_device = nullptr;
            enumerator->Release();
            err_msg = std::string("Requested WASAPI output device '") + device_hw_id +
                      "' is disconnected or disabled (no silent fallback to another audio output).";
            return E_FAIL;
        }
    } else {
        hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, out_device);
        if (FAILED(hr) || *out_device == nullptr) {
            enumerator->Release();
            err_msg = "No active default Windows WASAPI audio output endpoint found.";
            return FAILED(hr) ? hr : E_FAIL;
        }
    }

    enumerator->Release();
    return S_OK;
}

struct ExclusiveCandidate {
    uint16_t container_bytes;
    uint16_t valid_bits;
    bool plain_wfex;
};

bool negotiate_wasapi_exclusive(
    IAudioClient *client,
    uint32_t sample_rate,
    uint16_t channels,
    uint16_t sample_width,
    WAVEFORMATEXTENSIBLE& out_wf,
    uint16_t& out_container_bytes,
    uint16_t& out_valid_bits
) {
    std::vector<ExclusiveCandidate> cands;
    if (sample_width <= 2) {
        cands.push_back({2, 16, false});
        cands.push_back({2, 16, true});
        cands.push_back({4, 24, false});
        cands.push_back({3, 24, false});
        cands.push_back({4, 32, false});
    } else if (sample_width == 3) {
        cands.push_back({3, 24, false});
        cands.push_back({4, 24, false});
        cands.push_back({4, 32, false});
    } else {
        cands.push_back({4, 32, false});
    }

    for (const auto& c : cands) {
        WAVEFORMATEXTENSIBLE wf;
        build_waveformat_pcm(wf, sample_rate, channels, c.container_bytes, c.valid_bits, c.plain_wfex);
        const HRESULT hr = client->IsFormatSupported(
            AUDCLNT_SHAREMODE_EXCLUSIVE,
            reinterpret_cast<const WAVEFORMATEX*>(&wf),
            nullptr
        );
        if (hr == S_OK) {
            out_wf = wf;
            out_container_bytes = c.container_bytes;
            out_valid_bits = c.valid_bits;
            return true;
        }
    }
    return false;
}

std::string format_wasapi_hresult(HRESULT hr) {
    char hex[32];
    std::snprintf(hex, sizeof(hex), "0x%08lX", static_cast<unsigned long>(hr));
    if (hr == AUDCLNT_E_UNSUPPORTED_FORMAT) {
        return std::string("DAC rejected sample rate/bit depth in WASAPI Exclusive (") + hex + ")";
    }
    if (hr == AUDCLNT_E_DEVICE_IN_USE) {
        return std::string("Audio device is currently in exclusive use by another application (") + hex + ")";
    }
    if (hr == AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED) {
        return std::string("WASAPI Exclusive mode is disabled in Windows Sound properties for this endpoint (") + hex + ")";
    }
    if (hr == AUDCLNT_E_DEVICE_INVALIDATED) {
        return std::string("Audio endpoint was disconnected or reconfigured (") + hex + ")";
    }
    if (hr == AUDCLNT_E_INVALID_DEVICE_PERIOD) {
        return std::string("DAC rejected requested WASAPI Exclusive DMA period (") + hex + ")";
    }
    if (hr == AUDCLNT_E_BUFFER_SIZE_ERROR) {
        return std::string("DAC rejected requested WASAPI Exclusive buffer size (") + hex + ")";
    }
    return std::string("WASAPI error ") + hex;
}

bool probe_wasapi_hardware_volume(
    IMMDevice *dev,
    IAudioEndpointVolume **out_epv,
    DWORD *out_mask,
    std::string *detail_out = nullptr
) noexcept {
    if (out_epv) *out_epv = nullptr;
    if (out_mask) *out_mask = 0;
    if (!dev) return false;
    IAudioEndpointVolume *epv = nullptr;
    const HRESULT hr = dev->Activate(
        __uuidof(IAudioEndpointVolume),
        CLSCTX_ALL,
        nullptr,
        reinterpret_cast<void **>(&epv)
    );
    if (FAILED(hr) || !epv) {
        if (detail_out) *detail_out = "WASAPI endpoint does not expose IAudioEndpointVolume.";
        return false;
    }
    DWORD mask = 0;
    const HRESULT qhr = epv->QueryHardwareSupport(&mask);
    if (FAILED(qhr) || (mask & ENDPOINT_HARDWARE_SUPPORT_VOLUME) == 0) {
        epv->Release();
        if (detail_out) *detail_out = "WASAPI endpoint lacks hardware volume support (no software volume fallback in bit-perfect mode).";
        return false;
    }
    if (out_mask) *out_mask = mask;
    if (out_epv) {
        *out_epv = epv;
    } else {
        epv->Release();
    }
    if (detail_out) {
        *detail_out = (mask & ENDPOINT_HARDWARE_SUPPORT_MUTE)
            ? "Hardware DAC volume and mute supported (1:1 bit-perfect PCM preserved)."
            : "Hardware DAC volume supported (1:1 bit-perfect PCM preserved).";
    }
    return true;
}

#elif defined(__linux__) && !defined(__ANDROID__)

// Dynamic ALSA (libasound.so.2) & PulseAudio (libpulse-simple.so.0) symbols for zero build-time header dependency
enum {
    ZLAF_SND_PCM_STREAM_PLAYBACK = 0,
    ZLAF_SND_PCM_FORMAT_S16_LE   = 2,
    ZLAF_SND_PCM_FORMAT_S24_LE   = 6,  // 24-in-32 LSB? Note: ALSA S24_3LE = 32, S32_LE = 10
    ZLAF_SND_PCM_FORMAT_S32_LE   = 10,
    ZLAF_SND_PCM_FORMAT_S24_3LE  = 32,
    ZLAF_SND_PCM_ACCESS_RW_INTERLEAVED = 3
};

struct AlsaApi {
    void *handle{nullptr};
    int (*pcm_open)(void **, const char *, int, int){nullptr};
    int (*pcm_close)(void *){nullptr};
    int (*pcm_prepare)(void *){nullptr};
    int (*pcm_drop)(void *){nullptr};
    int (*pcm_hw_free)(void *){nullptr};
    int (*pcm_pause)(void *, int){nullptr};
    long (*pcm_writei)(void *, const void *, unsigned long){nullptr};
    int (*pcm_recover)(void *, int, int){nullptr};
    int (*pcm_delay)(void *, long *){nullptr};
    int (*pcm_poll_descriptors_count)(void *){nullptr};
    int (*pcm_poll_descriptors)(void *, struct pollfd *, unsigned int){nullptr};
    const char *(*strerror_fn)(int){nullptr};

    int (*hw_malloc)(void **){nullptr};
    void (*hw_free)(void *){nullptr};
    int (*hw_any)(void *, void *){nullptr};
    int (*hw_set_rate_resample)(void *, void *, unsigned int){nullptr};
    int (*hw_set_access)(void *, void *, int){nullptr};
    int (*hw_set_format)(void *, void *, int){nullptr};
    int (*hw_set_channels)(void *, void *, unsigned int){nullptr};
    int (*hw_set_rate)(void *, void *, unsigned int, int){nullptr};
    int (*hw_set_rate_near)(void *, void *, unsigned int *, int *){nullptr};
    int (*hw_set_period_size_near)(void *, void *, unsigned long *, int *){nullptr};
    int (*hw_set_buffer_size_near)(void *, void *, unsigned long *){nullptr};
    int (*hw_set_buffer_time_near)(void *, void *, unsigned int *, int *){nullptr};
    int (*hw_apply)(void *, void *){nullptr};
    int (*hw_get_rate)(const void *, unsigned int *, int *){nullptr};
    int (*hw_get_channels)(const void *, unsigned int *){nullptr};
    int (*hw_get_format)(const void *, int *){nullptr};

    // Optional ALSA hardware mixer symbols for #77 hardware-only bit-perfect volume
    int (*mixer_open)(void **, int){nullptr};
    int (*mixer_close)(void *){nullptr};
    int (*mixer_attach)(void *, const char *){nullptr};
    int (*mixer_selem_register)(void *, void *, void **){nullptr};
    int (*mixer_load)(void *){nullptr};
    void *(*mixer_first_elem)(void *){nullptr};
    void *(*mixer_elem_next)(void *){nullptr};
    int (*mixer_selem_is_active)(void *){nullptr};
    int (*mixer_selem_has_playback_volume)(void *){nullptr};
    int (*mixer_selem_get_playback_volume_range)(void *, long *, long *){nullptr};
    int (*mixer_selem_set_playback_volume_all)(void *, long){nullptr};
    int (*mixer_selem_has_playback_switch)(void *){nullptr};
    int (*mixer_selem_set_playback_switch_all)(void *, int){nullptr};
    const char *(*mixer_selem_get_name)(void *){nullptr};
    bool mixer_loaded{false};

    std::once_flag load_once;
    bool loaded{false};

    bool load() {
        std::call_once(load_once, [this]() {
            handle = dlopen("libasound.so.2", RTLD_LAZY | RTLD_LOCAL);
            if (handle == nullptr) {
                loaded = false;
                return;
            }
            auto sym = [this](const char *name) { return dlsym(handle, name); };
            pcm_open = reinterpret_cast<decltype(pcm_open)>(sym("snd_pcm_open"));
            pcm_close = reinterpret_cast<decltype(pcm_close)>(sym("snd_pcm_close"));
            pcm_prepare = reinterpret_cast<decltype(pcm_prepare)>(sym("snd_pcm_prepare"));
            pcm_drop = reinterpret_cast<decltype(pcm_drop)>(sym("snd_pcm_drop"));
            pcm_hw_free = reinterpret_cast<decltype(pcm_hw_free)>(sym("snd_pcm_hw_free"));
            pcm_pause = reinterpret_cast<decltype(pcm_pause)>(sym("snd_pcm_pause"));
            pcm_writei = reinterpret_cast<decltype(pcm_writei)>(sym("snd_pcm_writei"));
            pcm_recover = reinterpret_cast<decltype(pcm_recover)>(sym("snd_pcm_recover"));
            pcm_delay = reinterpret_cast<decltype(pcm_delay)>(sym("snd_pcm_delay"));
            pcm_poll_descriptors_count = reinterpret_cast<decltype(pcm_poll_descriptors_count)>(sym("snd_pcm_poll_descriptors_count"));
            pcm_poll_descriptors = reinterpret_cast<decltype(pcm_poll_descriptors)>(sym("snd_pcm_poll_descriptors"));
            strerror_fn = reinterpret_cast<decltype(strerror_fn)>(sym("snd_strerror"));

            hw_malloc = reinterpret_cast<decltype(hw_malloc)>(sym("snd_pcm_hw_params_malloc"));
            hw_free = reinterpret_cast<decltype(hw_free)>(sym("snd_pcm_hw_params_free"));
            hw_any = reinterpret_cast<decltype(hw_any)>(sym("snd_pcm_hw_params_any"));
            hw_set_rate_resample = reinterpret_cast<decltype(hw_set_rate_resample)>(sym("snd_pcm_hw_params_set_rate_resample"));
            hw_set_access = reinterpret_cast<decltype(hw_set_access)>(sym("snd_pcm_hw_params_set_access"));
            hw_set_format = reinterpret_cast<decltype(hw_set_format)>(sym("snd_pcm_hw_params_set_format"));
            hw_set_channels = reinterpret_cast<decltype(hw_set_channels)>(sym("snd_pcm_hw_params_set_channels"));
            hw_set_rate = reinterpret_cast<decltype(hw_set_rate)>(sym("snd_pcm_hw_params_set_rate"));
            hw_set_rate_near = reinterpret_cast<decltype(hw_set_rate_near)>(sym("snd_pcm_hw_params_set_rate_near"));
            hw_set_period_size_near = reinterpret_cast<decltype(hw_set_period_size_near)>(sym("snd_pcm_hw_params_set_period_size_near"));
            hw_set_buffer_size_near = reinterpret_cast<decltype(hw_set_buffer_size_near)>(sym("snd_pcm_hw_params_set_buffer_size_near"));
            hw_set_buffer_time_near = reinterpret_cast<decltype(hw_set_buffer_time_near)>(sym("snd_pcm_hw_params_set_buffer_time_near"));
            hw_apply = reinterpret_cast<decltype(hw_apply)>(sym("snd_pcm_hw_params"));
            hw_get_rate = reinterpret_cast<decltype(hw_get_rate)>(sym("snd_pcm_hw_params_get_rate"));
            hw_get_channels = reinterpret_cast<decltype(hw_get_channels)>(sym("snd_pcm_hw_params_get_channels"));
            hw_get_format = reinterpret_cast<decltype(hw_get_format)>(sym("snd_pcm_hw_params_get_format"));

            mixer_open = reinterpret_cast<decltype(mixer_open)>(sym("snd_mixer_open"));
            mixer_close = reinterpret_cast<decltype(mixer_close)>(sym("snd_mixer_close"));
            mixer_attach = reinterpret_cast<decltype(mixer_attach)>(sym("snd_mixer_attach"));
            mixer_selem_register = reinterpret_cast<decltype(mixer_selem_register)>(sym("snd_mixer_selem_register"));
            mixer_load = reinterpret_cast<decltype(mixer_load)>(sym("snd_mixer_load"));
            mixer_first_elem = reinterpret_cast<decltype(mixer_first_elem)>(sym("snd_mixer_first_elem"));
            mixer_elem_next = reinterpret_cast<decltype(mixer_elem_next)>(sym("snd_mixer_elem_next"));
            mixer_selem_is_active = reinterpret_cast<decltype(mixer_selem_is_active)>(sym("snd_mixer_selem_is_active"));
            mixer_selem_has_playback_volume = reinterpret_cast<decltype(mixer_selem_has_playback_volume)>(sym("snd_mixer_selem_has_playback_volume"));
            mixer_selem_get_playback_volume_range = reinterpret_cast<decltype(mixer_selem_get_playback_volume_range)>(sym("snd_mixer_selem_get_playback_volume_range"));
            mixer_selem_set_playback_volume_all = reinterpret_cast<decltype(mixer_selem_set_playback_volume_all)>(sym("snd_mixer_selem_set_playback_volume_all"));
            mixer_selem_has_playback_switch = reinterpret_cast<decltype(mixer_selem_has_playback_switch)>(sym("snd_mixer_selem_has_playback_switch"));
            mixer_selem_set_playback_switch_all = reinterpret_cast<decltype(mixer_selem_set_playback_switch_all)>(sym("snd_mixer_selem_set_playback_switch_all"));
            mixer_selem_get_name = reinterpret_cast<decltype(mixer_selem_get_name)>(sym("snd_mixer_selem_get_name"));
            mixer_loaded = mixer_open && mixer_close && mixer_attach && mixer_selem_register &&
                           mixer_load && mixer_first_elem && mixer_elem_next &&
                           mixer_selem_is_active && mixer_selem_has_playback_volume &&
                           mixer_selem_get_playback_volume_range && mixer_selem_set_playback_volume_all &&
                           mixer_selem_get_name;

            loaded = pcm_open && pcm_close && pcm_prepare && pcm_writei && hw_malloc && hw_free &&
                     hw_any && hw_set_rate_resample && hw_set_access && hw_set_format &&
                     hw_set_channels && (hw_set_rate || hw_set_rate_near) && hw_apply && hw_get_rate &&
                     hw_get_channels && hw_get_format;
        });
        return loaded;
    }
};

struct AlsaFormatCand {
    int fmt;
    uint16_t cbytes;
    uint16_t vbits;
};

std::vector<AlsaFormatCand> alsa_format_candidates(uint16_t sample_width) {
    // Prefer exact/MSB-aligned ALSA enums first (S24_3LE packed 24, S32_LE MSB-aligned),
    // falling back to S24_LE (24-in-32 LSB-aligned) only if S32_LE is rejected by the DAC.
    if (sample_width <= 2) {
        return {
            {ZLAF_SND_PCM_FORMAT_S16_LE, 2, 16},
            {ZLAF_SND_PCM_FORMAT_S24_3LE, 3, 24},
            {ZLAF_SND_PCM_FORMAT_S32_LE, 4, 32},
            {ZLAF_SND_PCM_FORMAT_S24_LE, 4, 24}
        };
    }
    if (sample_width == 3) {
        return {
            {ZLAF_SND_PCM_FORMAT_S24_3LE, 3, 24},
            {ZLAF_SND_PCM_FORMAT_S32_LE, 4, 24},
            {ZLAF_SND_PCM_FORMAT_S24_LE, 4, 24}
        };
    }
    return {
        {ZLAF_SND_PCM_FORMAT_S32_LE, 4, 32}
    };
}

bool alsa_apply_exact_rate_channels_format(
    AlsaApi &alsa,
    void *pcm,
    void *hwp,
    int fmt,
    unsigned int sample_rate,
    unsigned int channels
) {
    if (alsa.hw_any(pcm, hwp) < 0) return false;
    if (alsa.hw_set_rate_resample(pcm, hwp, 0) < 0) return false;
    if (alsa.hw_set_access(pcm, hwp, ZLAF_SND_PCM_ACCESS_RW_INTERLEAVED) < 0) return false;
    if (alsa.hw_set_format(pcm, hwp, fmt) < 0) return false;
    if (alsa.hw_set_channels(pcm, hwp, channels) < 0) return false;
    if (alsa.hw_set_rate) {
        return alsa.hw_set_rate(pcm, hwp, sample_rate, 0) >= 0;
    }
    unsigned int r = sample_rate;
    int dir = 0;
    return alsa.hw_set_rate_near(pcm, hwp, &r, &dir) >= 0 && r == sample_rate && dir == 0;
}

bool alsa_try_open_format(
    AlsaApi &alsa,
    void *pcm,
    int fmt,
    unsigned int sample_rate,
    unsigned int channels,
    unsigned int buffer_ms,
    bool apply_buffering,
    bool verify_applied
) {
    void *hwp = nullptr;
    if (alsa.hw_malloc(&hwp) < 0 || hwp == nullptr) {
        return false;
    }
    auto cleanup = [&]() { alsa.hw_free(hwp); };

    auto try_with_buffering = [&](bool period_first) -> bool {
        if (!alsa_apply_exact_rate_channels_format(alsa, pcm, hwp, fmt, sample_rate, channels)) {
            return false;
        }
        if (!apply_buffering) {
            return true;
        }
        const unsigned long min_buffer_frames =
            static_cast<unsigned long>(std::max(1u, sample_rate) * std::max(20u, buffer_ms > 0 ? buffer_ms : 40u) / 1000u);
        const unsigned long period_target = std::max<unsigned long>(64u, min_buffer_frames / 4u);

        if (alsa.hw_set_period_size_near && alsa.hw_set_buffer_size_near) {
            if (period_first) {
                unsigned long period = period_target;
                int pdir = 0;
                if (alsa.hw_set_period_size_near(pcm, hwp, &period, &pdir) < 0) {
                    return false;
                }
                unsigned long buffer_size = std::max(period * 3u, min_buffer_frames);
                if (alsa.hw_set_buffer_size_near(pcm, hwp, &buffer_size) < 0) {
                    return false;
                }
            } else {
                unsigned long buffer_size = std::max(period_target * 3u, min_buffer_frames);
                if (alsa.hw_set_buffer_size_near(pcm, hwp, &buffer_size) < 0) {
                    return false;
                }
                unsigned long period = std::min(period_target, std::max<unsigned long>(1u, buffer_size / 2u));
                int pdir = 0;
                if (alsa.hw_set_period_size_near(pcm, hwp, &period, &pdir) < 0) {
                    return false;
                }
            }
            if (alsa.hw_apply(pcm, hwp) < 0) {
                return false;
            }
        } else {
            if (alsa.hw_set_buffer_time_near) {
                unsigned int buf_us = std::max(20u, buffer_ms > 0 ? buffer_ms : 40u) * 1000u;
                int bdir = 0;
                alsa.hw_set_buffer_time_near(pcm, hwp, &buf_us, &bdir);
            }
            if (alsa.hw_apply(pcm, hwp) < 0) {
                return false;
            }
        }
        if (!verify_applied) {
            return true;
        }
        unsigned int got_r = 0, got_ch = 0;
        int got_dir = 0, got_fmt = -1;
        alsa.hw_get_rate(hwp, &got_r, &got_dir);
        alsa.hw_get_channels(hwp, &got_ch);
        alsa.hw_get_format(hwp, &got_fmt);
        return got_r == sample_rate && got_dir == 0 && got_ch == channels && got_fmt == fmt;
    };

    bool ok = false;
    if (!apply_buffering) {
        ok = alsa_apply_exact_rate_channels_format(alsa, pcm, hwp, fmt, sample_rate, channels);
    } else if (try_with_buffering(true)) {
        ok = true;
    } else if (alsa.hw_set_period_size_near && alsa.hw_set_buffer_size_near && try_with_buffering(false)) {
        ok = true;
    }
    cleanup();
    return ok;
}

AlsaApi& alsa_api() {
    static AlsaApi api;
    return api;
}

void mark_alsa_fds_cloexec(AlsaApi &alsa, void *pcm) noexcept {
    if (!pcm || !alsa.pcm_poll_descriptors_count || !alsa.pcm_poll_descriptors) {
        return;
    }
    const int count = alsa.pcm_poll_descriptors_count(pcm);
    if (count <= 0 || count > 64) {
        return;
    }
    std::vector<struct pollfd> pfds(static_cast<size_t>(count));
    const int filled = alsa.pcm_poll_descriptors(pcm, pfds.data(), static_cast<unsigned int>(count));
    if (filled <= 0) {
        return;
    }
    for (int i = 0; i < filled; ++i) {
        const int fd = pfds[static_cast<size_t>(i)].fd;
        if (fd >= 0) {
            const int flags = ::fcntl(fd, F_GETFD);
            if (flags >= 0 && (flags & FD_CLOEXEC) == 0) {
                (void)::fcntl(fd, F_SETFD, flags | FD_CLOEXEC);
            }
        }
    }
}

struct PulseSinkInfoPrefix {
    const char *name;
    uint32_t index;
    const char *description;
};

struct PulseCtlApi {
    void *handle{nullptr};
    void *(*mainloop_new)(void){nullptr};
    void (*mainloop_free)(void *){nullptr};
    void *(*mainloop_get_api)(void *){nullptr};
    int (*mainloop_iterate)(void *, int, int *){nullptr};
    void *(*context_new)(void *, const char *){nullptr};
    int (*context_connect)(void *, const char *, int, const void *){nullptr};
    void (*context_disconnect)(void *){nullptr};
    void (*context_unref)(void *){nullptr};
    int (*context_get_state)(void *){nullptr};
    void *(*context_get_sink_info_list)(void *, void (*)(void *, const void *, int, void *), void *){nullptr};
    void *(*context_suspend_sink_by_id)(void *, uint32_t, int, void *, void *){nullptr};
    void *(*context_suspend_sink_by_name)(void *, const char *, int, void *, void *){nullptr};
    int (*operation_get_state)(void *){nullptr};
    void (*operation_unref)(void *){nullptr};

    std::once_flag load_once;
    bool loaded{false};

    bool load() {
        std::call_once(load_once, [this]() {
            handle = dlopen("libpulse.so.0", RTLD_LAZY | RTLD_LOCAL);
            if (!handle) {
                loaded = false;
                return;
            }
            auto sym = [this](const char *name) { return dlsym(handle, name); };
            mainloop_new = reinterpret_cast<decltype(mainloop_new)>(sym("pa_mainloop_new"));
            mainloop_free = reinterpret_cast<decltype(mainloop_free)>(sym("pa_mainloop_free"));
            mainloop_get_api = reinterpret_cast<decltype(mainloop_get_api)>(sym("pa_mainloop_get_api"));
            mainloop_iterate = reinterpret_cast<decltype(mainloop_iterate)>(sym("pa_mainloop_iterate"));
            context_new = reinterpret_cast<decltype(context_new)>(sym("pa_context_new"));
            context_connect = reinterpret_cast<decltype(context_connect)>(sym("pa_context_connect"));
            context_disconnect = reinterpret_cast<decltype(context_disconnect)>(sym("pa_context_disconnect"));
            context_unref = reinterpret_cast<decltype(context_unref)>(sym("pa_context_unref"));
            context_get_state = reinterpret_cast<decltype(context_get_state)>(sym("pa_context_get_state"));
            context_get_sink_info_list = reinterpret_cast<decltype(context_get_sink_info_list)>(sym("pa_context_get_sink_info_list"));
            context_suspend_sink_by_id = reinterpret_cast<decltype(context_suspend_sink_by_id)>(sym("pa_context_suspend_sink_by_id"));
            context_suspend_sink_by_name = reinterpret_cast<decltype(context_suspend_sink_by_name)>(sym("pa_context_suspend_sink_by_name"));
            operation_get_state = reinterpret_cast<decltype(operation_get_state)>(sym("pa_operation_get_state"));
            operation_unref = reinterpret_cast<decltype(operation_unref)>(sym("pa_operation_unref"));
            loaded = mainloop_new && mainloop_free && mainloop_get_api && mainloop_iterate &&
                     context_new && context_connect && context_disconnect && context_unref &&
                     context_get_state && context_suspend_sink_by_id && operation_get_state &&
                     operation_unref;
        });
        return loaded;
    }
};

PulseCtlApi& pulse_ctl_api() {
    static PulseCtlApi api;
    return api;
}

struct PulseSampleSpec {
    int format; // PA_SAMPLE_FLOAT32LE = 5
    uint32_t rate;
    uint8_t channels;
};

struct PulseApi {
    void *handle{nullptr};
    void *handle_simple{nullptr};
    void *(*simple_new)(const char *, const char *, int, const char *, const char *, const PulseSampleSpec *, const void *, const void *, int *){nullptr};
    void (*simple_free)(void *){nullptr};
    int (*simple_write)(void *, const void *, size_t, int *){nullptr};
    int (*simple_drain)(void *, int *){nullptr};
    int (*simple_flush)(void *, int *){nullptr};
    /* Returns latency in microseconds (pa_usec_t); optional on older Pulse. */
    uint64_t (*simple_get_latency)(void *, int *){nullptr};
    const char *(*strerror_fn)(int){nullptr};

    std::once_flag load_once;
    bool loaded{false};

    bool load() {
        std::call_once(load_once, [this]() {
            handle_simple = dlopen("libpulse-simple.so.0", RTLD_LAZY | RTLD_LOCAL);
            if (handle_simple == nullptr) {
                loaded = false;
                return;
            }
            handle = handle_simple;
            simple_new = reinterpret_cast<decltype(simple_new)>(dlsym(handle_simple, "pa_simple_new"));
            simple_free = reinterpret_cast<decltype(simple_free)>(dlsym(handle_simple, "pa_simple_free"));
            simple_write = reinterpret_cast<decltype(simple_write)>(dlsym(handle_simple, "pa_simple_write"));
            simple_drain = reinterpret_cast<decltype(simple_drain)>(dlsym(handle_simple, "pa_simple_drain"));
            simple_flush = reinterpret_cast<decltype(simple_flush)>(dlsym(handle_simple, "pa_simple_flush"));
            simple_get_latency = reinterpret_cast<decltype(simple_get_latency)>(dlsym(handle_simple, "pa_simple_get_latency"));
            strerror_fn = reinterpret_cast<decltype(strerror_fn)>(dlsym(handle_simple, "pa_strerror"));
            loaded = simple_new && simple_free && simple_write && simple_flush;
        });
        return loaded;
    }
};

PulseApi& pulse_api() {
    static PulseApi api;
    return api;
}

bool is_direct_alsa_hw_id(const std::string& id) {
    if (id.rfind("hw:", 0) != 0) {
        return false;
    }
    if (id.find("plug") != std::string::npos || id.find("dmix") != std::string::npos) {
        return false;
    }
    return id.size() > 3;
}

std::string alsa_card_id_from_hw_id(const std::string &hw_id) {
    if (!is_direct_alsa_hw_id(hw_id)) return {};
    const size_t card_pos = hw_id.find("CARD=");
    if (card_pos != std::string::npos) {
        const size_t start = card_pos + 5;
        const size_t comma = hw_id.find(',', start);
        return hw_id.substr(start, comma == std::string::npos ? std::string::npos : (comma - start));
    }
    const size_t start = 3;
    const size_t comma = hw_id.find(',', start);
    return hw_id.substr(start, comma == std::string::npos ? std::string::npos : (comma - start));
}

std::string alsa_card_ctl_name_from_hw_id(const std::string &hw_id) {
    if (!is_direct_alsa_hw_id(hw_id)) return {};
    const size_t card_pos = hw_id.find("CARD=");
    if (card_pos != std::string::npos) {
        const std::string cid = alsa_card_id_from_hw_id(hw_id);
        return cid.empty() ? std::string{} : ("hw:CARD=" + cid);
    }
    const std::string cid = alsa_card_id_from_hw_id(hw_id);
    return cid.empty() ? std::string{} : ("hw:" + cid);
}

bool alsa_hw_volume_probe_or_set(
    const std::string &hw_id,
    bool apply,
    float scalar_0_1,
    std::string *elem_name_out = nullptr
) noexcept {
    if (!is_direct_alsa_hw_id(hw_id)) return false;
    auto &alsa = alsa_api();
    if (!alsa.load() || !alsa.mixer_loaded) return false;
    const std::string ctl = alsa_card_ctl_name_from_hw_id(hw_id);
    if (ctl.empty()) return false;

    void *mixer = nullptr;
    if (alsa.mixer_open(&mixer, 0) < 0 || !mixer) return false;
    if (alsa.mixer_attach(mixer, ctl.c_str()) < 0 ||
        alsa.mixer_selem_register(mixer, nullptr, nullptr) < 0 ||
        alsa.mixer_load(mixer) < 0) {
        alsa.mixer_close(mixer);
        return false;
    }

    static const char *const kPreferred[] = {"PCM", "Master", "DAC", "Digital", "Headphone", "Speaker"};
    void *chosen = nullptr;
    int chosen_rank = 100;
    long chosen_min = 0, chosen_max = 0;
    std::string chosen_name;

    for (void *elem = alsa.mixer_first_elem(mixer); elem != nullptr; elem = alsa.mixer_elem_next(elem)) {
        if (!alsa.mixer_selem_is_active(elem)) continue;
        if (!alsa.mixer_selem_has_playback_volume(elem)) continue;
        long vmin = 0, vmax = 0;
        if (alsa.mixer_selem_get_playback_volume_range(elem, &vmin, &vmax) < 0 || vmax <= vmin) continue;
        const char *nm = alsa.mixer_selem_get_name(elem);
        std::string sname = nm ? nm : "";
        int rank = 50;
        for (int r = 0; r < 6; ++r) {
            if (sname == kPreferred[r]) { rank = r; break; }
        }
        if (rank < chosen_rank) {
            chosen = elem;
            chosen_rank = rank;
            chosen_min = vmin;
            chosen_max = vmax;
            chosen_name = std::move(sname);
            if (rank == 0) break;
        }
    }

    bool ok = false;
    if (chosen != nullptr) {
        ok = true;
        if (elem_name_out) *elem_name_out = chosen_name;
        if (apply) {
            const float v = std::clamp(scalar_0_1, 0.0f, 1.0f);
            const double mapped = static_cast<double>(chosen_min) +
                                  static_cast<double>(chosen_max - chosen_min) * static_cast<double>(v);
            const long raw_val = std::clamp<long>(std::llround(mapped), chosen_min, chosen_max);
            ok = (alsa.mixer_selem_set_playback_volume_all(chosen, raw_val) >= 0);
            if (alsa.mixer_selem_has_playback_switch && alsa.mixer_selem_set_playback_switch_all &&
                alsa.mixer_selem_has_playback_switch(chosen)) {
                (void)alsa.mixer_selem_set_playback_switch_all(chosen, v <= 0.0005f ? 0 : 1);
            }
        }
    }
    alsa.mixer_close(mixer);
    return ok;
}

struct LinuxAlsaCard {
    int index{0};
    std::string short_id;
    std::string long_name;
};

std::vector<LinuxAlsaCard> parse_proc_asound_cards() {
    std::vector<LinuxAlsaCard> cards;
    std::ifstream f("/proc/asound/cards");
    std::string line;
    while (std::getline(f, line)) {
        // Format: " 0 [PCH            ]: HDA-Intel - HDA Intel PCH"
        const size_t lb = line.find('[');
        const size_t rb = line.find(']');
        const size_t colon = line.find(':');
        if (lb != std::string::npos && rb != std::string::npos && rb > lb && colon != std::string::npos) {
            int idx = std::atoi(line.substr(0, lb).c_str());
            std::string sid = line.substr(lb + 1, rb - lb - 1);
            while (!sid.empty() && sid.back() == ' ') {
                sid.pop_back();
            }
            std::string desc = (colon + 2 < line.size()) ? line.substr(colon + 2) : sid;
            cards.push_back({idx, sid, desc});
        }
    }
    return cards;
}

std::vector<zlaf_audio_device_info_t> enumerate_linux_devices() {
    std::vector<zlaf_audio_device_info_t> list;
    int32_t idx = 0;

    if (pulse_api().load()) {
        zlaf_audio_device_info_t d{};
        d.index = idx++;
        copy_cstr(d.hw_id, sizeof(d.hw_id), "pulse:default");
        copy_cstr(d.name, sizeof(d.name), "System Audio Server (PipeWire / PulseAudio Shared)");
        copy_cstr(d.host_api, sizeof(d.host_api), "PulseAudio / PipeWire");
        d.default_sample_rate = 48000;
        d.max_output_channels = 8;
        d.is_default_output = 1;
        d.is_wasapi = 0;
        d.supports_exclusive_bitperfect = 0;
        list.push_back(d);
    }

    const auto cards = parse_proc_asound_cards();
    std::vector<zlaf_audio_device_info_t> analog;
    std::vector<zlaf_audio_device_info_t> hdmi;
    std::ifstream pcm_f("/proc/asound/pcm");
    std::string line;
    while (std::getline(pcm_f, line)) {
        // Format: "00-03: HDMI 0 : HDMI 0 : playback 1"
        if (line.find("playback") == std::string::npos) {
            continue;
        }
        const size_t dash = line.find('-');
        const size_t colon = line.find(':');
        if (dash == std::string::npos || colon == std::string::npos || dash > colon) {
            continue;
        }
        const int card_num = std::atoi(line.substr(0, dash).c_str());
        const int dev_num = std::atoi(line.substr(dash + 1, colon - dash - 1).c_str());
        std::string card_id = std::to_string(card_num);
        std::string card_desc = "ALSA Card " + card_id;
        for (const auto& c : cards) {
            if (c.index == card_num) {
                if (!c.short_id.empty()) {
                    card_id = c.short_id;
                }
                card_desc = c.long_name;
                break;
            }
        }
        const size_t second_colon = line.find(':', colon + 1);
        std::string pcm_name = (second_colon != std::string::npos)
            ? line.substr(colon + 1, second_colon - colon - 1)
            : line.substr(colon + 1);
        while (!pcm_name.empty() && pcm_name.front() == ' ') pcm_name.erase(pcm_name.begin());
        while (!pcm_name.empty() && pcm_name.back() == ' ') pcm_name.pop_back();

        zlaf_audio_device_info_t d{};
        std::string hw = "hw:CARD=" + card_id + ",DEV=" + std::to_string(dev_num);
        std::string disp = card_desc + " - " + pcm_name + " (" + hw + ")";
        copy_cstr(d.hw_id, sizeof(d.hw_id), hw.c_str());
        copy_cstr(d.name, sizeof(d.name), disp.c_str());
        copy_cstr(d.host_api, sizeof(d.host_api), "ALSA Direct Hardware");
        d.default_sample_rate = 48000;
        d.max_output_channels = 8;
        d.is_default_output = 0;
        d.is_wasapi = 0;
        d.supports_exclusive_bitperfect = 1;
        const bool is_hdmi =
            pcm_name.find("HDMI") != std::string::npos ||
            pcm_name.find("hdmi") != std::string::npos ||
            card_desc.find("HDMI") != std::string::npos ||
            card_desc.find("hdmi") != std::string::npos;
        (is_hdmi ? hdmi : analog).push_back(d);
    }

    // Keep full inventory (analog + HDMI + USB). Prefer analog ahead of HDMI for ordering/default
    // when Pulse/PipeWire shared route is unavailable — never filter to HDMI-only.
    auto append_hw = [&](std::vector<zlaf_audio_device_info_t> &src) {
        for (auto &d : src) {
            d.index = idx++;
            if (list.empty()) {
                d.is_default_output = 1;
            }
            list.push_back(d);
        }
    };
    append_hw(analog);
    append_hw(hdmi);

    return list;
}

#endif

} // namespace

struct zlaf_audio_stream_s {
    zlaf::SpscByteRing ring;
    uint16_t src_channels{2};
    uint16_t src_sample_width{2};
    uint32_t stream_rate{44100};
    uint32_t device_rate{44100}; /* hardware / server rate when it differs from stream_rate */
    uint16_t stream_channels{2};
    uint16_t stream_container_bytes{2};
    uint16_t stream_valid_bits{16};
    bool exclusive{false};
    bool bitperfect{false};
    bool lsb_aligned_24in32{false};
    std::atomic<bool> supports_hw_volume{false};
    std::atomic<bool> hw_volume_dirty{false};
    std::atomic<float> hw_volume_scalar{1.0f};
    std::atomic<bool> stop_requested{false};
    std::atomic<bool> paused{false};
    std::atomic<bool> worker_running{false};
    std::atomic<bool> worker_finished{false};
    std::mutex flush_mtx;
    std::condition_variable flush_cv;
    std::atomic<uint64_t> flush_req_seq{0};
    std::atomic<uint64_t> flush_ack_seq{0};
    std::atomic<float> linear_gain{1.0f};
    std::atomic<uint64_t> frames_rendered{0};
    std::atomic<uint64_t> underrun_count{0};
    /* Source-rate frames still in the device/OS pipeline (updated only on the render thread). */
    std::atomic<uint64_t> buffered_output_frames{0};
    uint64_t fixed_latency_device_frames{0}; /* WASAPI GetStreamLatency etc., in device-rate frames */

    /** Publish device-pipeline delay in source-rate frames (atomics only; no locks). */
    void publish_buffered_device_frames(uint64_t device_frames) noexcept {
        const uint32_t src = stream_rate ? stream_rate : 1u;
        const uint32_t dev = device_rate ? device_rate : src;
        uint64_t total_dev = device_frames + fixed_latency_device_frames;
        uint64_t src_frames = total_dev;
        if (dev != src) {
            src_frames = (total_dev * static_cast<uint64_t>(src) + (dev / 2u)) / static_cast<uint64_t>(dev);
        }
        buffered_output_frames.store(src_frames, std::memory_order_relaxed);
    }

    void clear_buffered_output() noexcept {
        buffered_output_frames.store(0, std::memory_order_relaxed);
    }

    // Invoked exclusively on the render consumer thread so read_pos_ never races with producer writes.
    template <typename ResetFn>
    void service_pending_flush(ResetFn &&on_reset) noexcept {
        const uint64_t req = flush_req_seq.load(std::memory_order_acquire);
        if (req <= flush_ack_seq.load(std::memory_order_relaxed)) {
            return;
        }
        ring.clear();
        clear_buffered_output();
        on_reset();
        {
            std::lock_guard<std::mutex> lk(flush_mtx);
            flush_ack_seq.store(req, std::memory_order_release);
        }
        flush_cv.notify_all();
    }

    void on_worker_exit() noexcept {
        {
            std::lock_guard<std::mutex> lk(flush_mtx);
            worker_running.store(false, std::memory_order_release);
            worker_finished.store(true, std::memory_order_release);
            clear_buffered_output();
            const uint64_t req = flush_req_seq.load(std::memory_order_acquire);
            if (flush_ack_seq.load(std::memory_order_relaxed) < req) {
                ring.clear();
                flush_ack_seq.store(req, std::memory_order_release);
            }
        }
        flush_cv.notify_all();
    }

    mutable std::mutex meta_mutex;
    std::string active_hw_id;
    std::string active_name;
    std::string backend_label;
    std::string last_error;

    std::jthread worker;

#ifdef _WIN32
    std::wstring win_device_id;
    WAVEFORMATEXTENSIBLE win_wf{};
    uint32_t buffer_ms{40};
    void *win_wake_event{nullptr}; /* guarded by flush_mtx */
#elif defined(__linux__) && !defined(__ANDROID__)
    void *alsa_pcm{nullptr};
    void *pulse_simple{nullptr};
    int alsa_format{0};
    std::mutex hw_vol_mtx;
#endif

    explicit zlaf_audio_stream_s(size_t ring_cap) : ring(ring_cap) {}
};

extern "C" {

ZLAF_API int zlaf_list_audio_output_devices(
    zlaf_audio_device_info_t **out_devices,
    size_t *out_count
) {
    if (out_devices == nullptr || out_count == nullptr) {
        return ZLAF_ERR_INVALID_ARG;
    }
    *out_devices = nullptr;
    *out_count = 0;

#ifdef _WIN32
    ComInitGuard com;
    if (FAILED(com.hr)) {
        return ZLAF_ERR_IO;
    }

    IMMDeviceEnumerator *enumerator = nullptr;
    HRESULT hr = CoCreateInstance(
        __uuidof(MMDeviceEnumerator),
        nullptr,
        CLSCTX_ALL,
        __uuidof(IMMDeviceEnumerator),
        reinterpret_cast<void**>(&enumerator)
    );
    if (FAILED(hr) || enumerator == nullptr) {
        return ZLAF_ERR_IO;
    }

    std::string default_id;
    IMMDevice *def_dev = nullptr;
    if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &def_dev)) && def_dev != nullptr) {
        default_id = get_device_id_utf8(def_dev);
        def_dev->Release();
    }

    IMMDeviceCollection *collection = nullptr;
    hr = enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &collection);
    if (FAILED(hr) || collection == nullptr) {
        enumerator->Release();
        return ZLAF_ERR_IO;
    }

    UINT count = 0;
    collection->GetCount(&count);
    if (count == 0) {
        collection->Release();
        enumerator->Release();
        return ZLAF_OK;
    }

    auto *arr = static_cast<zlaf_audio_device_info_t*>(std::calloc(count, sizeof(zlaf_audio_device_info_t)));
    if (arr == nullptr) {
        collection->Release();
        enumerator->Release();
        return ZLAF_ERR_OOM;
    }

    size_t valid = 0;
    for (UINT i = 0; i < count; ++i) {
        IMMDevice *dev = nullptr;
        if (FAILED(collection->Item(i, &dev)) || dev == nullptr) {
            continue;
        }
        const std::string id = get_device_id_utf8(dev);
        const std::string name = get_device_friendly_name(dev);

        uint32_t mix_rate = 48000;
        uint16_t mix_ch = 2;
        int32_t supports_exclusive = 0;
        IAudioClient *client = nullptr;
        if (SUCCEEDED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client))) && client != nullptr) {
            WAVEFORMATEX *mix = nullptr;
            if (SUCCEEDED(client->GetMixFormat(&mix)) && mix != nullptr) {
                mix_rate = mix->nSamplesPerSec;
                mix_ch = mix->nChannels;
                CoTaskMemFree(mix);
            }

            // Probe exclusive capability honestly so shared-only hotplug (e.g. Bluetooth) can warn.
            WAVEFORMATEXTENSIBLE wf{};
            uint16_t cb = 0, vb = 0;
            bool exclusive_forbidden = false;
            auto probe_excl = [&](uint32_t rate, uint16_t ch, uint16_t width) -> bool {
                std::vector<ExclusiveCandidate> cands;
                if (width <= 2) {
                    cands.push_back({2, 16, false});
                    cands.push_back({2, 16, true});
                    cands.push_back({4, 24, false});
                    cands.push_back({3, 24, false});
                    cands.push_back({4, 32, false});
                } else if (width == 3) {
                    cands.push_back({3, 24, false});
                    cands.push_back({4, 24, false});
                    cands.push_back({4, 32, false});
                } else {
                    cands.push_back({4, 32, false});
                }
                for (const auto &c : cands) {
                    build_waveformat_pcm(wf, rate, ch, c.container_bytes, c.valid_bits, c.plain_wfex);
                    const HRESULT hr = client->IsFormatSupported(
                        AUDCLNT_SHAREMODE_EXCLUSIVE,
                        reinterpret_cast<const WAVEFORMATEX *>(&wf),
                        nullptr
                    );
                    if (hr == S_OK) {
                        cb = c.container_bytes;
                        vb = c.valid_bits;
                        return true;
                    }
                    if (hr == AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED) {
                        exclusive_forbidden = true;
                        return false;
                    }
                }
                return false;
            };
            if (probe_excl(mix_rate, mix_ch, 2) ||
                (!exclusive_forbidden && probe_excl(44100, 2, 2)) ||
                (!exclusive_forbidden && probe_excl(48000, 2, 2))) {
                supports_exclusive = 1;
            } else {
                supports_exclusive = 0;
            }
            (void)cb;
            (void)vb;
            client->Release();
        }

        zlaf_audio_device_info_t& info = arr[valid];
        info.index = static_cast<int32_t>(valid);
        copy_cstr(info.hw_id, sizeof(info.hw_id), id.c_str());
        copy_cstr(info.name, sizeof(info.name), name.c_str());
        copy_cstr(info.host_api, sizeof(info.host_api), "Windows WASAPI");
        info.default_sample_rate = mix_rate;
        info.max_output_channels = mix_ch;
        info.is_default_output = (!default_id.empty() && id == default_id) ? 1 : 0;
        info.is_wasapi = 1;
        info.supports_exclusive_bitperfect = supports_exclusive;
        ++valid;
        dev->Release();
    }

    collection->Release();
    enumerator->Release();
    *out_devices = arr;
    *out_count = valid;
    return ZLAF_OK;

#elif defined(__linux__) && !defined(__ANDROID__)
    const auto vec = enumerate_linux_devices();
    if (vec.empty()) {
        return ZLAF_OK;
    }
    auto *arr = static_cast<zlaf_audio_device_info_t*>(std::calloc(vec.size(), sizeof(zlaf_audio_device_info_t)));
    if (arr == nullptr) {
        return ZLAF_ERR_OOM;
    }
    std::memcpy(arr, vec.data(), vec.size() * sizeof(zlaf_audio_device_info_t));
    *out_devices = arr;
    *out_count = vec.size();
    return ZLAF_OK;
#else
    return ZLAF_OK;
#endif
}

ZLAF_API void zlaf_free_audio_devices(zlaf_audio_device_info_t *devices) {
    std::free(devices);
}

ZLAF_API int zlaf_check_bitperfect_format(
    const char *device_hw_id,
    uint32_t sample_rate,
    uint16_t channels,
    uint16_t sample_width,
    uint16_t *out_container_bytes,
    uint16_t *out_valid_bits,
    char *detail_out,
    size_t detail_cap
) {
    if (sample_rate == 0 || channels == 0 || sample_width < 1 || sample_width > 4) {
        set_err(detail_out, detail_cap, "Invalid PCM format parameters for bit-perfect check.");
        return ZLAF_ERR_INVALID_ARG;
    }

#ifdef _WIN32
    ComInitGuard com;
    if (FAILED(com.hr)) {
        set_err(detail_out, detail_cap, "COM initialization failed.");
        return ZLAF_ERR_IO;
    }
    IMMDevice *dev = nullptr;
    std::string err;
    if (FAILED(resolve_wasapi_endpoint(device_hw_id, &dev, err)) || dev == nullptr) {
        set_err(detail_out, detail_cap, err);
        return ZLAF_ERR_IO;
    }
    IAudioClient *client = nullptr;
    HRESULT hr = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client));
    if (FAILED(hr) || client == nullptr) {
        dev->Release();
        set_err(detail_out, detail_cap, "Failed to activate WASAPI IAudioClient on endpoint.");
        return ZLAF_ERR_IO;
    }

    WAVEFORMATEXTENSIBLE wf{};
    uint16_t cbytes = 0;
    uint16_t vbits = 0;
    const bool ok = negotiate_wasapi_exclusive(client, sample_rate, channels, sample_width, wf, cbytes, vbits);
    const std::string dev_name = get_device_friendly_name(dev);
    client->Release();
    dev->Release();

    if (!ok) {
        char msg[256];
        std::snprintf(
            msg, sizeof(msg),
            "WASAPI Exclusive rejected %u Hz / %u-bit / %u ch on '%s' (no silent fallback to shared mixer).",
            sample_rate, static_cast<unsigned>(sample_width * 8), static_cast<unsigned>(channels), dev_name.c_str()
        );
        set_err(detail_out, detail_cap, msg);
        return ZLAF_ERR_UNSUPPORTED;
    }

    if (out_container_bytes != nullptr) *out_container_bytes = cbytes;
    if (out_valid_bits != nullptr) *out_valid_bits = vbits;
    char msg[256];
    std::snprintf(
        msg, sizeof(msg),
        "Verified WASAPI Exclusive %u Hz / %u-bit (%u-in-%u) / %u ch on '%s'",
        sample_rate, static_cast<unsigned>(vbits), static_cast<unsigned>(vbits),
        static_cast<unsigned>(cbytes * 8), static_cast<unsigned>(channels), dev_name.c_str()
    );
    set_err(detail_out, detail_cap, msg);
    return ZLAF_OK;

#elif defined(__linux__) && !defined(__ANDROID__)
    const std::string hw = (device_hw_id != nullptr) ? device_hw_id : "";
    if (!is_direct_alsa_hw_id(hw)) {
        set_err(
            detail_out, detail_cap,
            "Direct ALSA bit-perfect playback requires an explicit hw:CARD=...,DEV=... hardware device (no plug/shared fallback)."
        );
        return ZLAF_ERR_UNSUPPORTED;
    }
    auto& alsa = alsa_api();
    if (!alsa.load()) {
        set_err(detail_out, detail_cap, "libasound.so.2 is unavailable for Direct ALSA hardware verification.");
        return ZLAF_ERR_IO;
    }
    void *pcm = nullptr;
    int rc = alsa.pcm_open(&pcm, hw.c_str(), ZLAF_SND_PCM_STREAM_PLAYBACK, 1 /* SND_PCM_NONBLOCK */);
    if (rc < 0 || pcm == nullptr) {
        std::string em = "Direct ALSA open failed on '" + hw + "'";
        if (alsa.strerror_fn) em += std::string(": ") + alsa.strerror_fn(rc);
        set_err(detail_out, detail_cap, em);
        return ZLAF_ERR_IO;
    }
    mark_alsa_fds_cloexec(alsa, pcm);

    const auto cands = alsa_format_candidates(sample_width);
    bool matched = false;
    uint16_t best_cb = 0;
    uint16_t best_vb = 0;
    for (const auto& c : cands) {
        if (alsa_try_open_format(alsa, pcm, c.fmt, sample_rate, channels, 0, false, false)) {
            matched = true;
            best_cb = c.cbytes;
            best_vb = c.vbits;
            break;
        }
    }
    alsa.pcm_close(pcm);

    if (!matched) {
        set_err(detail_out, detail_cap, "ALSA hardware endpoint rejected exact no-resample PCM rate/bit depth.");
        return ZLAF_ERR_UNSUPPORTED;
    }
    if (out_container_bytes) *out_container_bytes = best_cb;
    if (out_valid_bits) *out_valid_bits = best_vb;
    set_err(detail_out, detail_cap, "Verified Direct ALSA hw: exact no-resample hardware format.");
    return ZLAF_OK;
#else
    set_err(detail_out, detail_cap, "Bit-perfect hardware verification is not supported on this OS target.");
    return ZLAF_ERR_UNSUPPORTED;
#endif
}

ZLAF_API int zlaf_audio_stream_open(
    const zlaf_audio_stream_config_t *cfg,
    zlaf_audio_stream_t **out_stream,
    zlaf_audio_stream_state_t *out_state,
    char *err_out,
    size_t err_cap
) {
    if (cfg == nullptr || out_stream == nullptr) {
        set_err(err_out, err_cap, "Invalid audio stream configuration pointer.");
        return ZLAF_ERR_INVALID_ARG;
    }
    *out_stream = nullptr;
    if (out_state != nullptr) {
        std::memset(out_state, 0, sizeof(*out_state));
    }
    if (cfg->sample_rate == 0 || cfg->channels == 0 || cfg->sample_width < 1 || cfg->sample_width > 4) {
        set_err(err_out, err_cap, "Invalid audio stream PCM parameters.");
        return ZLAF_ERR_INVALID_ARG;
    }

    // Explicit headless test sink for CI self-tests without OS audio endpoints.
    // Never auto-selected as a fallback and never listed in zlaf_list_audio_output_devices().
    if (cfg->device_hw_id != nullptr && std::strcmp(cfg->device_hw_id, "__null__") == 0) {
        if (cfg->exclusive_bitperfect != 0) {
            set_err(err_out, err_cap, "Headless null test sink does not support exclusive bit-perfect output.");
            return ZLAF_ERR_UNSUPPORTED;
        }
        const uint32_t buf_ms = std::clamp<uint32_t>(cfg->buffer_ms == 0 ? 240u : cfg->buffer_ms, 40u, 2000u);
        const size_t out_fb = static_cast<size_t>(cfg->channels) * sizeof(float);
        const size_t ring_frames = std::max<size_t>(4096, (static_cast<size_t>(cfg->sample_rate) * buf_ms) / 1000u);
        auto *s = new (std::nothrow) zlaf_audio_stream_s(ring_frames * out_fb);
        if (s == nullptr) {
            set_err(err_out, err_cap, "Out of memory allocating headless null audio stream.");
            return ZLAF_ERR_OOM;
        }
        s->src_channels = cfg->channels;
        s->src_sample_width = cfg->sample_width;
        s->stream_rate = cfg->sample_rate;
        s->device_rate = cfg->sample_rate;
        s->stream_channels = cfg->channels;
        s->stream_container_bytes = static_cast<uint16_t>(sizeof(float));
        s->stream_valid_bits = 32;
        s->exclusive = false;
        s->bitperfect = false;
        s->active_hw_id = "__null__";
        s->active_name = "Headless Null Sink";
        s->backend_label = "Null";
        s->worker_running.store(true, std::memory_order_release);
        s->worker = std::jthread([s]() {
            const size_t frame_bytes = static_cast<size_t>(s->stream_channels) * static_cast<size_t>(s->stream_container_bytes);
            const size_t max_frames = std::max<size_t>(256, s->stream_rate / 100u);
            std::vector<uint8_t> scratch(max_frames * frame_bytes);
            while (!s->stop_requested.load(std::memory_order_acquire)) {
                s->service_pending_flush([]() {});
                if (s->paused.load(std::memory_order_acquire)) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));
                    continue;
                }
                const size_t rd = s->ring.read(scratch.data(), scratch.size());
                if (rd > 0 && frame_bytes > 0) {
                    s->frames_rendered.fetch_add(rd / frame_bytes, std::memory_order_relaxed);
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            s->on_worker_exit();
        });
        if (out_state != nullptr) {
            zlaf_audio_stream_get_state(s, out_state);
        }
        *out_stream = s;
        return ZLAF_OK;
    }

#ifdef _WIN32
    struct WinInitHandshake {
        std::mutex mtx;
        std::condition_variable cv;
        int state{0}; // 0 = pending, 1 = ok, -1 = failed
        int err_code{ZLAF_ERR_IO};
        std::string err_msg;
        std::string dev_id;
        std::string dev_name;
        uint16_t container_bytes{4};
        uint16_t valid_bits{32};
        WAVEFORMATEXTENSIBLE wf{};
    };

    const bool want_excl = (cfg->exclusive_bitperfect != 0);
    const std::string req_hw_id = (cfg->device_hw_id != nullptr) ? cfg->device_hw_id : "";
    const uint32_t req_rate = cfg->sample_rate;
    const uint16_t req_ch = cfg->channels;
    const uint16_t req_sw = cfg->sample_width;
    const uint32_t req_buf_ms = (cfg->buffer_ms > 0) ? cfg->buffer_ms : (want_excl ? 40u : 60u);
    const size_t est_container_bytes = want_excl ? std::max<size_t>(2, req_sw == 3 ? 4 : req_sw) : 4u;
    const size_t bytes_per_sec = static_cast<size_t>(req_rate) * static_cast<size_t>(req_ch) * est_container_bytes;
    const size_t ring_bytes = std::max<size_t>(65536, bytes_per_sec); // ~1 second lock-free SPSC buffer
    auto *stream = new (std::nothrow) zlaf_audio_stream_s(ring_bytes);
    if (stream == nullptr) {
        set_err(err_out, err_cap, "Out of memory allocating lock-free audio ring buffer.");
        return ZLAF_ERR_OOM;
    }

    stream->src_channels = req_ch;
    stream->src_sample_width = req_sw;
    stream->stream_rate = req_rate;
    stream->device_rate = req_rate;
    stream->stream_channels = req_ch;
    stream->stream_container_bytes = want_excl ? static_cast<uint16_t>(req_sw) : 4;
    stream->stream_valid_bits = want_excl ? static_cast<uint16_t>(req_sw * 8) : 32;
    stream->exclusive = want_excl;
    stream->bitperfect = want_excl; // Strictly true ONLY in verified Exclusive mode!
    stream->active_hw_id = req_hw_id;
    stream->active_name = req_hw_id.empty() ? "System default output" : req_hw_id;
    stream->backend_label = want_excl ? "WASAPI Exclusive (bit-perfect)" : "WASAPI Shared (not bit-perfect)";
    stream->win_device_id = utf8_to_wide(req_hw_id.c_str());
    stream->buffer_ms = req_buf_ms;
    stream->clear_buffered_output();

    // Shared handshake state + bounded wait so a wedged headphone/USB DAC driver can NEVER
    // freeze the UI thread or cause dangling stack reference writes on timeout.
    // All COM/MMDevice/WASAPI endpoint resolution and format negotiation run exclusively on
    // this MTA worker thread to avoid STA/MTA apartment contention with the UI thread.
    auto handshake = std::make_shared<WinInitHandshake>();

    stream->worker = std::jthread([stream, handshake, req_hw_id, req_rate, req_ch, req_sw, want_excl]() {
        ComInitGuard thread_com;
        DWORD mmcss_idx = 0;
        HANDLE mmcss = AvSetMmThreadCharacteristicsW(L"Pro Audio", &mmcss_idx);

        IMMDevice *endpoint = nullptr;
        IAudioClient *client = nullptr;
        IAudioRenderClient *render = nullptr;
        IAudioEndpointVolume *ep_volume = nullptr;
        DWORD ep_volume_mask = 0;
        HANDLE event_handle = nullptr;
        bool hw_initialized = false;
        bool hw_started = false;

        auto finish_init_err = [&](int code, const std::string& msg) {
            if (client) {
                if (hw_started) {
                    client->Stop();
                }
                if (hw_initialized) {
                    client->Reset();
                }
            }
            if (ep_volume) { ep_volume->Release(); ep_volume = nullptr; }
            if (render) { render->Release(); render = nullptr; }
            if (client) { client->Release(); client = nullptr; }
            if (endpoint) { endpoint->Release(); endpoint = nullptr; }
            if (event_handle) {
                {
                    std::lock_guard<std::mutex> lk(stream->flush_mtx);
                    if (stream->win_wake_event == event_handle) {
                        stream->win_wake_event = nullptr;
                    }
                }
                CloseHandle(event_handle);
                event_handle = nullptr;
            }
            if (mmcss) AvRevertMmThreadCharacteristics(mmcss);
            {
                std::lock_guard<std::mutex> lk(handshake->mtx);
                handshake->err_code = code;
                handshake->err_msg = msg;
                handshake->state = -1;
            }
            handshake->cv.notify_all();
            stream->on_worker_exit();
        };

        if (FAILED(thread_com.hr)) {
            finish_init_err(ZLAF_ERR_IO, "COM initialization failed for WASAPI.");
            return;
        }

        std::string resolve_err;
        if (FAILED(resolve_wasapi_endpoint(req_hw_id.empty() ? nullptr : req_hw_id.c_str(), &endpoint, resolve_err)) ||
            !endpoint) {
            finish_init_err(ZLAF_ERR_IO, resolve_err);
            return;
        }

        const std::string dev_id = get_device_id_utf8(endpoint);
        const std::string dev_name = get_device_friendly_name(endpoint);
        if (stream->stop_requested.load(std::memory_order_acquire)) {
            finish_init_err(ZLAF_ERR_CANCELLED, "Audio stream open cancelled.");
            return;
        }

        HRESULT hr_w = endpoint->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client));
        if (FAILED(hr_w) || !client) {
            finish_init_err(ZLAF_ERR_IO, "Failed to activate WASAPI IAudioClient.");
            return;
        }

        WAVEFORMATEXTENSIBLE wf{};
        uint16_t container_bytes = 4;
        uint16_t valid_bits = 32;
        if (want_excl) {
            if (!negotiate_wasapi_exclusive(client, req_rate, req_ch, req_sw, wf, container_bytes, valid_bits)) {
                char msg[256];
                std::snprintf(
                    msg, sizeof(msg),
                    "WASAPI Exclusive rejected %u Hz / %u-bit / %u ch on '%s' (refusing silent fallback to Shared mixer).",
                    req_rate, static_cast<unsigned>(req_sw * 8),
                    static_cast<unsigned>(req_ch), dev_name.c_str()
                );
                finish_init_err(ZLAF_ERR_UNSUPPORTED, msg);
                return;
            }
        } else {
            build_waveformat_float(wf, req_rate, req_ch);
            container_bytes = 4;
            valid_bits = 32;
        }

        if (stream->stop_requested.load(std::memory_order_acquire)) {
            finish_init_err(ZLAF_ERR_CANCELLED, "Audio stream open cancelled.");
            return;
        }

        stream->stream_container_bytes = container_bytes;
        stream->stream_valid_bits = valid_bits;
        stream->win_wf = wf;
        stream->win_device_id = utf8_to_wide(dev_id.c_str());
        {
            std::lock_guard<std::mutex> lk(stream->meta_mutex);
            stream->active_hw_id = dev_id;
            stream->active_name = dev_name;
        }

        const REFERENCE_TIME req_dur = static_cast<REFERENCE_TIME>(stream->buffer_ms) * 10000;
        if (stream->exclusive) {
            event_handle = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            if (!event_handle) {
                finish_init_err(ZLAF_ERR_IO, "Failed to create WASAPI Exclusive event handle.");
                return;
            }
            {
                std::lock_guard<std::mutex> lk(stream->flush_mtx);
                stream->win_wake_event = event_handle;
            }
            REFERENCE_TIME def_period = 0, min_period = 0;
            if (FAILED(client->GetDevicePeriod(&def_period, &min_period))) {
                def_period = 0;
                min_period = 0;
            }
            const REFERENCE_TIME floor_period = (def_period > 0) ? def_period : ((min_period > 0) ? min_period : 100000);
            constexpr REFERENCE_TIME kMaxExclPeriod = 400000; // 40 ms cap for WaveRT/USB-DAC hardware DMA limits
            const REFERENCE_TIME cap_period = std::max<REFERENCE_TIME>(kMaxExclPeriod, floor_period);
            const REFERENCE_TIME excl_dur = std::clamp<REFERENCE_TIME>(req_dur, floor_period, cap_period);

            auto try_init_wasapi_exclusive = [&](REFERENCE_TIME dur) -> HRESULT {
                if (!client) {
                    return E_POINTER;
                }
                HRESULT hr = client->Initialize(
                    AUDCLNT_SHAREMODE_EXCLUSIVE,
                    AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                    dur,
                    dur,
                    reinterpret_cast<const WAVEFORMATEX*>(&stream->win_wf),
                    nullptr
                );
                if (hr == AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED) {
                    UINT32 aligned_frames = 0;
                    if (SUCCEEDED(client->GetBufferSize(&aligned_frames)) && aligned_frames > 0) {
                        if (client) {
                            client->Release();
                            client = nullptr;
                        }
                        const HRESULT act_hr = endpoint->Activate(
                            __uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client));
                        if (FAILED(act_hr) || !client) {
                            return FAILED(act_hr) ? act_hr : E_FAIL;
                        }
                        const REFERENCE_TIME aligned_dur = static_cast<REFERENCE_TIME>(
                            (10000000.0 * static_cast<double>(aligned_frames) / static_cast<double>(stream->stream_rate)) + 0.5);
                        hr = client->Initialize(
                            AUDCLNT_SHAREMODE_EXCLUSIVE,
                            AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                            aligned_dur,
                            aligned_dur,
                            reinterpret_cast<const WAVEFORMATEX*>(&stream->win_wf),
                            nullptr
                        );
                    }
                }
                return hr;
            };

            auto is_period_or_size_err = [](HRESULT hr) noexcept -> bool {
                return hr == AUDCLNT_E_INVALID_DEVICE_PERIOD ||
                       hr == E_INVALIDARG ||
                       hr == AUDCLNT_E_BUFFER_SIZE_ERROR;
            };

            hr_w = try_init_wasapi_exclusive(excl_dur);
            if (is_period_or_size_err(hr_w) && excl_dur != floor_period) {
                if (client) {
                    client->Release();
                    client = nullptr;
                }
                const HRESULT act_hr = endpoint->Activate(
                    __uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client));
                if (FAILED(act_hr) || !client) {
                    hr_w = FAILED(act_hr) ? act_hr : E_FAIL;
                } else {
                    hr_w = try_init_wasapi_exclusive(floor_period);
                }
            }
            if (is_period_or_size_err(hr_w) && min_period > 0 && min_period != floor_period) {
                if (client) {
                    client->Release();
                    client = nullptr;
                }
                const HRESULT act_hr = endpoint->Activate(
                    __uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client));
                if (FAILED(act_hr) || !client) {
                    hr_w = FAILED(act_hr) ? act_hr : E_FAIL;
                } else {
                    hr_w = try_init_wasapi_exclusive(min_period);
                }
            }
            if (FAILED(hr_w) || !client) {
                finish_init_err(ZLAF_ERR_IO, format_wasapi_hresult(hr_w) + " (refusing silent fallback to Shared mixer).");
                return;
            }
            hw_initialized = true;
            hr_w = client->SetEventHandle(event_handle);
            if (FAILED(hr_w)) {
                finish_init_err(ZLAF_ERR_IO, "WASAPI SetEventHandle failed.");
                return;
            }
        } else {
            hr_w = client->Initialize(
                AUDCLNT_SHAREMODE_SHARED,
                AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                req_dur,
                0,
                reinterpret_cast<const WAVEFORMATEX*>(&stream->win_wf),
                nullptr
            );
            if (hr_w == E_INVALIDARG || hr_w == AUDCLNT_E_BUFFER_SIZE_ERROR) {
                if (client) {
                    client->Release();
                    client = nullptr;
                }
                const HRESULT act_hr = endpoint->Activate(
                    __uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client));
                if (SUCCEEDED(act_hr) && client) {
                    hr_w = client->Initialize(
                        AUDCLNT_SHAREMODE_SHARED,
                        AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                        0,
                        0,
                        reinterpret_cast<const WAVEFORMATEX*>(&stream->win_wf),
                        nullptr
                    );
                } else {
                    hr_w = FAILED(act_hr) ? act_hr : E_FAIL;
                }
            }
            if (FAILED(hr_w) || !client) {
                finish_init_err(ZLAF_ERR_IO, format_wasapi_hresult(hr_w));
                return;
            }
            hw_initialized = true;
        }

        UINT32 buffer_frames = 0;
        if (FAILED(client->GetBufferSize(&buffer_frames)) || buffer_frames == 0) {
            finish_init_err(ZLAF_ERR_IO, "WASAPI GetBufferSize returned invalid buffer size.");
            return;
        }
        hr_w = client->GetService(__uuidof(IAudioRenderClient), reinterpret_cast<void**>(&render));
        if (FAILED(hr_w) || !render) {
            finish_init_err(ZLAF_ERR_IO, "WASAPI GetService(IAudioRenderClient) failed.");
            return;
        }

        // Prime initial buffer with silence so Start() never clicks
        BYTE *init_buf = nullptr;
        if (SUCCEEDED(render->GetBuffer(buffer_frames, &init_buf)) && init_buf != nullptr) {
            render->ReleaseBuffer(buffer_frames, AUDCLNT_BUFFERFLAGS_SILENT);
        }
        hr_w = client->Start();
        if (FAILED(hr_w)) {
            finish_init_err(ZLAF_ERR_IO, "WASAPI IAudioClient::Start() failed.");
            return;
        }
        hw_started = true;

        REFERENCE_TIME stream_latency_hns = 0;
        if (SUCCEEDED(client->GetStreamLatency(&stream_latency_hns)) && stream_latency_hns > 0 &&
            stream->stream_rate > 0) {
            const double lat_sec = static_cast<double>(stream_latency_hns) / 10000000.0;
            stream->fixed_latency_device_frames = static_cast<uint64_t>(
                std::llround(lat_sec * static_cast<double>(stream->device_rate))
            );
        } else {
            stream->fixed_latency_device_frames = 0;
        }

        stream->worker_running.store(true, std::memory_order_release);
        if (stream->exclusive) {
            if (probe_wasapi_hardware_volume(endpoint, &ep_volume, &ep_volume_mask)) {
                stream->supports_hw_volume.store(true, std::memory_order_release);
            } else {
                stream->supports_hw_volume.store(false, std::memory_order_release);
            }
        }
        {
            std::lock_guard<std::mutex> lk(handshake->mtx);
            handshake->dev_id = dev_id;
            handshake->dev_name = dev_name;
            handshake->container_bytes = container_bytes;
            handshake->valid_bits = valid_bits;
            handshake->wf = wf;
            handshake->state = 1;
        }
        handshake->cv.notify_all();

        const size_t frame_bytes = static_cast<size_t>(stream->stream_channels) * static_cast<size_t>(stream->stream_container_bytes);
        bool running_hw = true;
        int excl_timeouts = 0;
        int getbuf_failures = 0;

        auto publish_wasapi_padding = [&]() noexcept {
            UINT32 pad = 0;
            if (SUCCEEDED(client->GetCurrentPadding(&pad))) {
                stream->publish_buffered_device_frames(pad);
            }
        };

        auto apply_pending_hw_volume = [&]() noexcept {
            if (!ep_volume || !stream->hw_volume_dirty.exchange(false, std::memory_order_acq_rel)) {
                return;
            }
            const float vol = std::clamp(stream->hw_volume_scalar.load(std::memory_order_relaxed), 0.0f, 1.0f);
            (void)ep_volume->SetMasterVolumeLevelScalar(vol, nullptr);
            if ((ep_volume_mask & ENDPOINT_HARDWARE_SUPPORT_MUTE) != 0) {
                (void)ep_volume->SetMute(vol <= 0.0005f ? TRUE : FALSE, nullptr);
            }
        };

        while (!stream->stop_requested.load(std::memory_order_acquire)) {
            apply_pending_hw_volume();
            stream->service_pending_flush([&]() {
                if (!running_hw && hw_initialized) {
                    client->Reset();
                }
            });

            const bool want_pause = stream->paused.load(std::memory_order_acquire);
            if (want_pause && running_hw) {
                client->Stop();
                running_hw = false;
                publish_wasapi_padding();
            } else if (!want_pause && !running_hw) {
                if (FAILED(client->Start())) {
                    std::lock_guard<std::mutex> lk(stream->meta_mutex);
                    stream->last_error = "WASAPI audio endpoint failed to resume playback.";
                    break;
                }
                running_hw = true;
                excl_timeouts = 0;
            }
            if (want_pause) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                continue;
            }

            UINT32 frames_to_write = 0;
            if (stream->exclusive) {
                const DWORD wait_rc = WaitForSingleObject(event_handle, 50);
                if (wait_rc != WAIT_OBJECT_0) {
                    if (wait_rc == WAIT_FAILED) {
                        std::lock_guard<std::mutex> lk(stream->meta_mutex);
                        stream->last_error = "WASAPI exclusive event wait failed during playback.";
                        break;
                    }
                    UINT32 pad_chk = 0;
                    const HRESULT hr_chk = client->GetCurrentPadding(&pad_chk);
                    if (SUCCEEDED(hr_chk)) {
                        stream->publish_buffered_device_frames(pad_chk);
                    }
                    if (FAILED(hr_chk) || ++excl_timeouts >= 40) {
                        std::lock_guard<std::mutex> lk(stream->meta_mutex);
                        stream->last_error = "WASAPI exclusive audio endpoint stopped responding or disconnected.";
                        break;
                    }
                    continue;
                }
                excl_timeouts = 0;
                frames_to_write = buffer_frames;
            } else {
                UINT32 padding = 0;
                if (FAILED(client->GetCurrentPadding(&padding))) {
                    std::lock_guard<std::mutex> lk(stream->meta_mutex);
                    stream->last_error = "WASAPI endpoint invalidated during playback.";
                    break;
                }
                stream->publish_buffered_device_frames(padding);
                frames_to_write = (buffer_frames > padding) ? (buffer_frames - padding) : 0;
                if (frames_to_write == 0) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(4));
                    continue;
                }
            }

            BYTE *dst = nullptr;
            hr_w = render->GetBuffer(frames_to_write, &dst);
            if (FAILED(hr_w) || dst == nullptr) {
                if (hr_w == AUDCLNT_E_DEVICE_INVALIDATED ||
                    hr_w == AUDCLNT_E_RESOURCES_INVALIDATED ||
                    hr_w == AUDCLNT_E_SERVICE_NOT_RUNNING ||
                    hr_w == AUDCLNT_E_ENDPOINT_CREATE_FAILED ||
                    hr_w == AUDCLNT_E_CPUUSAGE_EXCEEDED ||
                    ++getbuf_failures >= 16) {
                    std::lock_guard<std::mutex> lk(stream->meta_mutex);
                    stream->last_error = "Audio output device disconnected or invalidated during playback.";
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                continue;
            }
            getbuf_failures = 0;

            const size_t want_bytes = static_cast<size_t>(frames_to_write) * frame_bytes;
            const size_t got_bytes = stream->ring.read(dst, want_bytes);
            const size_t got_frames = got_bytes / frame_bytes;

            if (got_bytes < want_bytes) {
                std::memset(dst + got_bytes, 0, want_bytes - got_bytes);
                if (got_bytes > 0) {
                    stream->underrun_count.fetch_add(1, std::memory_order_relaxed);
                }
            }

            // Apply software gain ONLY in Shared mode; NEVER touch samples in Bit-Perfect Exclusive mode!
            if (!stream->bitperfect && got_frames > 0) {
                const float gain = std::clamp(stream->linear_gain.load(std::memory_order_relaxed), 0.0f, 2.0f);
                if (std::fabs(gain - 1.0f) > 1e-6f) {
                    auto *fbuf = reinterpret_cast<float*>(dst);
                    const size_t n_floats = got_frames * static_cast<size_t>(stream->stream_channels);
                    for (size_t i = 0; i < n_floats; ++i) {
                        fbuf[i] = std::clamp(fbuf[i] * gain, -1.0f, 1.0f);
                    }
                }
            }

            const DWORD flags = (got_bytes == 0) ? AUDCLNT_BUFFERFLAGS_SILENT : 0;
            render->ReleaseBuffer(frames_to_write, flags);
            if (got_frames > 0) {
                stream->frames_rendered.fetch_add(got_frames, std::memory_order_relaxed);
            }
            publish_wasapi_padding();
        }

        if (client) {
            if (running_hw && hw_started) {
                client->Stop();
            }
            if (hw_initialized) {
                client->Reset();
            }
        }
        if (ep_volume) { ep_volume->Release(); ep_volume = nullptr; }
        if (render) { render->Release(); render = nullptr; }
        if (client) { client->Release(); client = nullptr; }
        if (endpoint) { endpoint->Release(); endpoint = nullptr; }
        if (event_handle) {
            {
                std::lock_guard<std::mutex> lk(stream->flush_mtx);
                if (stream->win_wake_event == event_handle) {
                    stream->win_wake_event = nullptr;
                }
            }
            CloseHandle(event_handle);
            event_handle = nullptr;
        }
        if (mmcss) AvRevertMmThreadCharacteristics(mmcss);
        stream->on_worker_exit();
    });

    int ready_state = 0;
    int fail_code = ZLAF_ERR_IO;
    std::string fail_err;
    {
        std::unique_lock<std::mutex> lk(handshake->mtx);
        const bool signaled = handshake->cv.wait_for(
            lk,
            std::chrono::milliseconds(4000),
            [&handshake]() { return handshake->state != 0; }
        );
        if (!signaled) {
            ready_state = -2;
            fail_code = ZLAF_ERR_IO;
            fail_err = "Audio output endpoint did not respond within 4 seconds (driver may be hung).";
        } else {
            ready_state = handshake->state;
            fail_code = handshake->err_code;
            fail_err = handshake->err_msg;
        }
    }

    if (ready_state != 1) {
        stream->stop_requested.store(true, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lk(stream->flush_mtx);
            if (stream->win_wake_event != nullptr) {
                SetEvent(static_cast<HANDLE>(stream->win_wake_event));
            }
        }
        stream->flush_cv.notify_all();
        if (ready_state == -2) {
            // Driver is wedged inside COM/WASAPI init: hand ownership to a detached reaper so the
            // calling/UI thread never hangs and there is zero use-after-free.
            std::thread([stream]() {
                if (stream->worker.joinable()) {
                    stream->worker.join();
                }
                delete stream;
            }).detach();
        } else {
            if (stream->worker.joinable()) {
                stream->worker.join();
            }
            delete stream;
        }
        set_err(err_out, err_cap, fail_err);
        return fail_code;
    }

    *out_stream = stream;
    if (out_state != nullptr) {
        zlaf_audio_stream_get_state(stream, out_state);
    }
    return ZLAF_OK;

#elif defined(__linux__) && !defined(__ANDROID__)
    const std::string req_hw = (cfg->device_hw_id != nullptr) ? cfg->device_hw_id : "";
    const bool want_excl = (cfg->exclusive_bitperfect != 0);

    if (want_excl) {
        if (!is_direct_alsa_hw_id(req_hw)) {
            set_err(
                err_out, err_cap,
                "Direct ALSA bit-perfect mode requires an explicit hw:CARD=...,DEV=... hardware target — select one under Settings > Playback -> Audio output device (refusing shared/plug fallback)."
            );
            return ZLAF_ERR_UNSUPPORTED;
        }
        auto& alsa = alsa_api();
        if (!alsa.load()) {
            set_err(err_out, err_cap, "libasound.so.2 is unavailable for Direct ALSA output.");
            return ZLAF_ERR_IO;
        }
        void *pcm = nullptr;
        int rc = alsa.pcm_open(&pcm, req_hw.c_str(), ZLAF_SND_PCM_STREAM_PLAYBACK, 0);
        if (rc < 0 || pcm == nullptr) {
            std::string em = "Failed to open Direct ALSA hardware '" + req_hw + "' (no silent fallback)";
            if (alsa.strerror_fn) em += std::string(": ") + alsa.strerror_fn(rc);
            set_err(err_out, err_cap, em);
            return ZLAF_ERR_IO;
        }
        mark_alsa_fds_cloexec(alsa, pcm);

        const auto cands = alsa_format_candidates(cfg->sample_width);
        bool ok_hw = false;
        uint16_t cb = 0, vb = 0;
        int chosen_fmt = 0;
        const unsigned int buffer_ms = (cfg->buffer_ms > 0) ? cfg->buffer_ms : 40u;
        for (const auto& c : cands) {
            if (alsa_try_open_format(
                    alsa, pcm, c.fmt, cfg->sample_rate, cfg->channels, buffer_ms, true, true
                )) {
                ok_hw = true;
                cb = c.cbytes;
                vb = c.vbits;
                chosen_fmt = c.fmt;
                break;
            }
        }

        if (!ok_hw) {
            alsa.pcm_close(pcm);
            set_err(err_out, err_cap, "ALSA hardware endpoint rejected exact no-resample PCM format (refusing shared fallback).");
            return ZLAF_ERR_UNSUPPORTED;
        }
        alsa.pcm_prepare(pcm);

        const size_t ring_bytes = std::max<size_t>(65536, static_cast<size_t>(cfg->sample_rate) * cfg->channels * cb);
        auto *stream = new (std::nothrow) zlaf_audio_stream_s(ring_bytes);
        if (!stream) {
            alsa.pcm_close(pcm);
            return ZLAF_ERR_OOM;
        }
        stream->src_channels = cfg->channels;
        stream->src_sample_width = cfg->sample_width;
        stream->stream_rate = cfg->sample_rate;
        stream->device_rate = cfg->sample_rate;
        stream->stream_channels = cfg->channels;
        stream->stream_container_bytes = cb;
        stream->stream_valid_bits = vb;
        stream->exclusive = true;
        stream->bitperfect = true;
        stream->active_hw_id = req_hw;
        stream->active_name = req_hw;
        stream->backend_label = "Direct ALSA hw: (bit-perfect)";
        stream->alsa_pcm = pcm;
        stream->alsa_format = chosen_fmt;
        stream->lsb_aligned_24in32 = (chosen_fmt == ZLAF_SND_PCM_FORMAT_S24_LE);
        stream->fixed_latency_device_frames = 0;
        stream->clear_buffered_output();
        stream->supports_hw_volume.store(alsa_hw_volume_probe_or_set(req_hw, false, 1.0f), std::memory_order_release);
        stream->worker_running.store(true, std::memory_order_release);

        stream->worker = std::jthread([stream]() {
            auto& a = alsa_api();
            const size_t frame_bytes = static_cast<size_t>(stream->stream_channels) * stream->stream_container_bytes;
            const size_t chunk_frames = 512;
            std::vector<uint8_t> buf(chunk_frames * frame_bytes, 0);
            auto publish_alsa_delay = [&]() noexcept {
                if (!a.pcm_delay || !stream->alsa_pcm) {
                    return;
                }
                long delay_frames = 0;
                if (a.pcm_delay(stream->alsa_pcm, &delay_frames) == 0 && delay_frames > 0) {
                    stream->publish_buffered_device_frames(static_cast<uint64_t>(delay_frames));
                } else if (delay_frames <= 0) {
                    stream->publish_buffered_device_frames(0);
                }
            };
            while (!stream->stop_requested.load(std::memory_order_acquire)) {
                stream->service_pending_flush([&]() {
                    if (a.pcm_drop) a.pcm_drop(stream->alsa_pcm);
                    a.pcm_prepare(stream->alsa_pcm);
                });
                if (stream->paused.load(std::memory_order_acquire)) {
                    publish_alsa_delay();
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                    continue;
                }
                const size_t got = stream->ring.read(buf.data(), buf.size());
                const size_t frames = got / frame_bytes;
                if (frames == 0) {
                    publish_alsa_delay();
                    std::this_thread::sleep_for(std::chrono::milliseconds(3));
                    continue;
                }
                long wr = a.pcm_writei(stream->alsa_pcm, buf.data(), static_cast<unsigned long>(frames));
                if (wr < 0) {
                    stream->underrun_count.fetch_add(1, std::memory_order_relaxed);
                    const int rec = a.pcm_recover
                        ? a.pcm_recover(stream->alsa_pcm, static_cast<int>(wr), 1)
                        : a.pcm_prepare(stream->alsa_pcm);
                    if (rec < 0) {
                        std::lock_guard<std::mutex> lk(stream->meta_mutex);
                        stream->last_error = "ALSA hardware device disconnected or unrecoverable write error.";
                        break;
                    }
                } else {
                    stream->frames_rendered.fetch_add(static_cast<uint64_t>(wr), std::memory_order_relaxed);
                }
                publish_alsa_delay();
            }
            if (a.pcm_drop) a.pcm_drop(stream->alsa_pcm);
            if (a.pcm_hw_free) a.pcm_hw_free(stream->alsa_pcm);
            a.pcm_close(stream->alsa_pcm);
            stream->alsa_pcm = nullptr;
            stream->on_worker_exit();
        });

        *out_stream = stream;
        if (out_state) zlaf_audio_stream_get_state(stream, out_state);
        return ZLAF_OK;
    } else {
        auto& pulse = pulse_api();
        if (!pulse.load()) {
            set_err(err_out, err_cap, "libpulse-simple.so.0 is unavailable for Linux Shared output.");
            return ZLAF_ERR_IO;
        }
        if (!req_hw.empty() && req_hw != "pulse:default" && req_hw.rfind("pulse:", 0) != 0) {
            set_err(err_out, err_cap, "Shared Linux output requested non-Pulse device ID (refusing silent device change).");
            return ZLAF_ERR_INVALID_ARG;
        }
        const char *sink = (req_hw.rfind("pulse:", 0) == 0 && req_hw != "pulse:default") ? (req_hw.c_str() + 6) : nullptr;
        PulseSampleSpec ss{5 /* PA_SAMPLE_FLOAT32LE */, cfg->sample_rate, static_cast<uint8_t>(cfg->channels)};
        int pa_err = 0;
        void *pa = pulse.simple_new(nullptr, "7ZLAF Studio", 1 /* PA_STREAM_PLAYBACK */, sink, "Audio Playback", &ss, nullptr, nullptr, &pa_err);
        if (!pa) {
            std::string em = "PulseAudio/PipeWire stream open failed";
            if (pulse.strerror_fn) em += std::string(": ") + pulse.strerror_fn(pa_err);
            set_err(err_out, err_cap, em);
            return ZLAF_ERR_IO;
        }
        const size_t ring_bytes = std::max<size_t>(65536, static_cast<size_t>(cfg->sample_rate) * cfg->channels * 4);
        auto *stream = new (std::nothrow) zlaf_audio_stream_s(ring_bytes);
        if (!stream) {
            pulse.simple_free(pa);
            return ZLAF_ERR_OOM;
        }
        stream->src_channels = cfg->channels;
        stream->src_sample_width = cfg->sample_width;
        stream->stream_rate = cfg->sample_rate;
        stream->device_rate = cfg->sample_rate;
        stream->stream_channels = cfg->channels;
        stream->stream_container_bytes = 4;
        stream->stream_valid_bits = 32;
        stream->exclusive = false;
        stream->bitperfect = false;
        stream->active_hw_id = req_hw.empty() ? "pulse:default" : req_hw;
        stream->active_name = "PipeWire / PulseAudio Shared";
        stream->backend_label = "PulseAudio/PipeWire Shared (not bit-perfect)";
        stream->pulse_simple = pa;
        stream->fixed_latency_device_frames = 0;
        stream->clear_buffered_output();
        stream->supports_hw_volume.store(alsa_hw_volume_probe_or_set(req_hw, false, 1.0f), std::memory_order_release);
        stream->worker_running.store(true, std::memory_order_release);

        stream->worker = std::jthread([stream]() {
            auto& p = pulse_api();
            const size_t frame_bytes = static_cast<size_t>(stream->stream_channels) * 4;
            std::vector<uint8_t> buf(512 * frame_bytes, 0);
            auto publish_pulse_latency = [&]() noexcept {
                if (!p.simple_get_latency || !stream->pulse_simple) {
                    return;
                }
                int pe = 0;
                const uint64_t usec = p.simple_get_latency(stream->pulse_simple, &pe);
                if (pe != 0) {
                    return;
                }
                // #84: Clamp implausible server latency spikes (e.g. WSLg PulseAudioRDP) so audible clock never stalls.
                const uint64_t clamped_usec = std::min<uint64_t>(usec, 2000000ULL);
                const uint32_t rate = stream->device_rate ? stream->device_rate : stream->stream_rate;
                if (rate == 0) {
                    stream->publish_buffered_device_frames(0);
                    return;
                }
                const uint64_t device_frames =
                    (clamped_usec * static_cast<uint64_t>(rate) + 500000ull) / 1000000ull;
                stream->publish_buffered_device_frames(device_frames);
            };
            while (!stream->stop_requested.load(std::memory_order_acquire)) {
                stream->service_pending_flush([&]() {
                    int pe = 0;
                    p.simple_flush(stream->pulse_simple, &pe);
                });
                if (stream->paused.load(std::memory_order_acquire)) {
                    publish_pulse_latency();
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                    continue;
                }
                const size_t got = stream->ring.read(buf.data(), buf.size());
                const size_t frames = got / frame_bytes;
                if (frames == 0) {
                    publish_pulse_latency();
                    std::this_thread::sleep_for(std::chrono::milliseconds(4));
                    continue;
                }
                const float gain = std::clamp(stream->linear_gain.load(std::memory_order_relaxed), 0.0f, 2.0f);
                if (std::fabs(gain - 1.0f) > 1e-6f) {
                    auto *fbuf = reinterpret_cast<float*>(buf.data());
                    const size_t nf = frames * stream->stream_channels;
                    for (size_t i = 0; i < nf; ++i) {
                        fbuf[i] = std::clamp(fbuf[i] * gain, -1.0f, 1.0f);
                    }
                }
                int pe = 0;
                if (p.simple_write(stream->pulse_simple, buf.data(), frames * frame_bytes, &pe) >= 0) {
                    stream->frames_rendered.fetch_add(frames, std::memory_order_relaxed);
                    publish_pulse_latency();
                } else {
                    std::string em = "PulseAudio/PipeWire playback stream write failed";
                    if (p.strerror_fn) em += std::string(": ") + p.strerror_fn(pe);
                    {
                        std::lock_guard<std::mutex> lk(stream->meta_mutex);
                        stream->last_error = std::move(em);
                    }
                    break;
                }
            }
            p.simple_free(stream->pulse_simple);
            stream->pulse_simple = nullptr;
            stream->on_worker_exit();
        });

        *out_stream = stream;
        if (out_state) zlaf_audio_stream_get_state(stream, out_state);
        return ZLAF_OK;
    }
#else
    set_err(err_out, err_cap, "Native hardware audio backend is unavailable on this platform.");
    return ZLAF_ERR_UNSUPPORTED;
#endif
}

ZLAF_API int zlaf_audio_stream_write_pcm(
    zlaf_audio_stream_t *stream,
    const uint8_t *pcm_data,
    size_t pcm_len,
    size_t *out_written
) {
    if (out_written != nullptr) {
        *out_written = 0;
    }
    if (stream == nullptr || (pcm_len > 0 && pcm_data == nullptr)) {
        return ZLAF_ERR_INVALID_ARG;
    }
    if (stream->stop_requested.load(std::memory_order_acquire)) {
        return ZLAF_ERR_CANCELLED;
    }
    if (!stream->worker_running.load(std::memory_order_acquire)) {
        return ZLAF_ERR_IO;
    }
    {
        std::lock_guard<std::mutex> lk(stream->meta_mutex);
        if (!stream->last_error.empty()) {
            return ZLAF_ERR_IO;
        }
    }
    const size_t in_frame_bytes = static_cast<size_t>(stream->src_channels) * static_cast<size_t>(stream->src_sample_width);
    const size_t out_frame_bytes = static_cast<size_t>(stream->stream_channels) * static_cast<size_t>(stream->stream_container_bytes);
    const size_t in_frames = pcm_len / in_frame_bytes;
    if (in_frames == 0) {
        return ZLAF_OK;
    }

    const size_t max_out_frames = stream->ring.available_write() / out_frame_bytes;
    const size_t frames_to_stage = std::min(in_frames, max_out_frames);
    if (frames_to_stage == 0) {
        return ZLAF_OK;
    }

    const size_t stage_bytes = frames_to_stage * out_frame_bytes;
    thread_local std::vector<uint8_t> staged;
    if (staged.size() < stage_bytes) {
        staged.resize(stage_bytes);
    } else if (staged.capacity() > 4u * 1024u * 1024u && stage_bytes < 256u * 1024u) {
        staged.resize(stage_bytes);
        staged.shrink_to_fit();
    }

    if (stream->bitperfect) {
        size_t written_stage = 0;
        const int rc = zlaf::stage_bitperfect_pcm_ex(
            pcm_data,
            frames_to_stage,
            stream->src_channels,
            stream->src_sample_width,
            stream->stream_channels,
            stream->stream_container_bytes,
            stream->stream_valid_bits,
            stream->lsb_aligned_24in32,
            staged.data(),
            staged.size(),
            &written_stage
        );
        if (rc != ZLAF_OK) {
            return rc;
        }
    } else {
        pcm_to_float32(
            pcm_data,
            frames_to_stage,
            stream->src_channels,
            stream->src_sample_width,
            reinterpret_cast<float*>(staged.data())
        );
    }

    const size_t ring_wr = stream->ring.write(staged.data(), stage_bytes);
    const size_t actual_frames = ring_wr / out_frame_bytes;
    if (out_written != nullptr) {
        *out_written = actual_frames * in_frame_bytes;
    }
    return ZLAF_OK;
}

ZLAF_API size_t zlaf_audio_stream_available_write(const zlaf_audio_stream_t *stream) {
    if (stream == nullptr) {
        return 0;
    }
    const size_t in_fb = static_cast<size_t>(stream->src_channels) * static_cast<size_t>(stream->src_sample_width);
    const size_t out_fb = static_cast<size_t>(stream->stream_channels) * static_cast<size_t>(stream->stream_container_bytes);
    return (stream->ring.available_write() / out_fb) * in_fb;
}

ZLAF_API uint64_t zlaf_audio_stream_get_queued_ring_frames(const zlaf_audio_stream_t *stream) {
    if (stream == nullptr) {
        return 0;
    }
    const size_t out_fb = static_cast<size_t>(stream->stream_channels) *
                          static_cast<size_t>(stream->stream_container_bytes);
    if (out_fb == 0) {
        return 0;
    }
    return static_cast<uint64_t>(stream->ring.available_read() / out_fb);
}

ZLAF_API uint64_t zlaf_audio_stream_get_buffered_output_frames(const zlaf_audio_stream_t *stream) {
    if (stream == nullptr) {
        return 0;
    }
    return stream->buffered_output_frames.load(std::memory_order_relaxed);
}

ZLAF_API int zlaf_audio_stream_set_paused(zlaf_audio_stream_t *stream, int paused) {
    if (stream == nullptr) {
        return ZLAF_ERR_INVALID_ARG;
    }
    stream->paused.store(paused != 0, std::memory_order_release);
#ifdef _WIN32
    {
        std::lock_guard<std::mutex> lk(stream->flush_mtx);
        if (stream->win_wake_event != nullptr) {
            SetEvent(static_cast<HANDLE>(stream->win_wake_event));
        }
    }
#endif
    return ZLAF_OK;
}

ZLAF_API int zlaf_audio_stream_set_volume(zlaf_audio_stream_t *stream, float linear_gain) {
    if (stream == nullptr) {
        return ZLAF_ERR_INVALID_ARG;
    }
    if (!std::isfinite(linear_gain)) {
        return ZLAF_ERR_INVALID_ARG;
    }
    if (stream->bitperfect) {
        // #77: Never touch PCM samples in bit-perfect mode; route ONLY to true hardware volume registers.
        if (!stream->supports_hw_volume.load(std::memory_order_acquire)) {
            stream->linear_gain.store(1.0f, std::memory_order_relaxed);
            return ZLAF_OK;
        }
        const float hw_scalar = std::clamp(linear_gain, 0.0f, 1.0f);
        stream->hw_volume_scalar.store(hw_scalar, std::memory_order_relaxed);
        stream->hw_volume_dirty.store(true, std::memory_order_release);
#ifdef _WIN32
        {
            std::lock_guard<std::mutex> lk(stream->flush_mtx);
            if (stream->win_wake_event != nullptr) {
                SetEvent(static_cast<HANDLE>(stream->win_wake_event));
            }
        }
#elif defined(__linux__) && !defined(__ANDROID__)
        {
            std::lock_guard<std::mutex> lk(stream->hw_vol_mtx);
            (void)alsa_hw_volume_probe_or_set(stream->active_hw_id, true, hw_scalar);
        }
#endif
        return ZLAF_OK;
    }
    stream->linear_gain.store(std::clamp(linear_gain, 0.0f, 2.0f), std::memory_order_relaxed);
    return ZLAF_OK;
}

ZLAF_API int zlaf_audio_stream_flush(zlaf_audio_stream_t *stream) {
    if (stream == nullptr) {
        return ZLAF_ERR_INVALID_ARG;
    }
    std::unique_lock<std::mutex> lk(stream->flush_mtx);
    if (!stream->worker_running.load(std::memory_order_acquire) ||
        stream->stop_requested.load(std::memory_order_acquire)) {
        if (!stream->worker_running.load(std::memory_order_acquire)) {
            stream->ring.clear();
        }
        return ZLAF_OK;
    }
    const uint64_t req = stream->flush_req_seq.fetch_add(1, std::memory_order_acq_rel) + 1;
#ifdef _WIN32
    if (stream->win_wake_event != nullptr) {
        SetEvent(static_cast<HANDLE>(stream->win_wake_event));
    }
#endif
    stream->flush_cv.wait_for(lk, std::chrono::milliseconds(500), [stream, req]() {
        return stream->flush_ack_seq.load(std::memory_order_acquire) >= req ||
               !stream->worker_running.load(std::memory_order_acquire) ||
               stream->stop_requested.load(std::memory_order_acquire);
    });
    if (!stream->worker_running.load(std::memory_order_acquire)) {
        stream->ring.clear();
    }
    return ZLAF_OK;
}

ZLAF_API int zlaf_audio_stream_get_state(const zlaf_audio_stream_t *stream, zlaf_audio_stream_state_t *out_state) {
    if (stream == nullptr || out_state == nullptr) {
        return ZLAF_ERR_INVALID_ARG;
    }
    std::memset(out_state, 0, sizeof(*out_state));
    {
        std::lock_guard<std::mutex> lk(stream->meta_mutex);
        copy_cstr(out_state->active_device_hw_id, sizeof(out_state->active_device_hw_id), stream->active_hw_id.c_str());
        copy_cstr(out_state->active_device_name, sizeof(out_state->active_device_name), stream->active_name.c_str());
        copy_cstr(out_state->backend_label, sizeof(out_state->backend_label), stream->backend_label.c_str());
        copy_cstr(out_state->last_error, sizeof(out_state->last_error), stream->last_error.c_str());
    }
    out_state->stream_sample_rate = stream->stream_rate;
    out_state->stream_channels = stream->stream_channels;
    out_state->stream_container_bytes = stream->stream_container_bytes;
    out_state->stream_valid_bits = stream->stream_valid_bits;
    out_state->active_exclusive = stream->exclusive ? 1 : 0;
    out_state->active_bitperfect = stream->bitperfect ? 1 : 0;
    out_state->paused = stream->paused.load(std::memory_order_acquire) ? 1 : 0;
    out_state->frames_rendered = stream->frames_rendered.load(std::memory_order_relaxed);
    out_state->underrun_count = stream->underrun_count.load(std::memory_order_relaxed);
    out_state->supports_hardware_volume = stream->supports_hw_volume.load(std::memory_order_acquire) ? 1 : 0;
    return ZLAF_OK;
}

ZLAF_API void zlaf_audio_stream_close(zlaf_audio_stream_t *stream) {
    if (stream == nullptr) {
        return;
    }
    stream->stop_requested.store(true, std::memory_order_release);
#ifdef _WIN32
    {
        std::lock_guard<std::mutex> lk(stream->flush_mtx);
        if (stream->win_wake_event != nullptr) {
            SetEvent(static_cast<HANDLE>(stream->win_wake_event));
        }
    }
#endif
    stream->flush_cv.notify_all();
    if (stream->worker.joinable()) {
#ifdef _WIN32
        bool finished = false;
        {
            std::unique_lock<std::mutex> lk(stream->flush_mtx);
            finished = stream->flush_cv.wait_for(
                lk,
                std::chrono::milliseconds(3000),
                [stream]() { return stream->worker_finished.load(std::memory_order_acquire); }
            );
        }
        if (!finished) {
            // Driver is wedged inside COM/WASAPI Stop/Reset/Release; detach cleanup so the UI thread
            // never locks up permanently.
            std::thread([stream]() {
                if (stream->worker.joinable()) {
                    stream->worker.join();
                }
                delete stream;
            }).detach();
            return;
        }
#endif
        stream->worker.join();
    }
    delete stream;
}

ZLAF_API void zlaf_audio_handback_shared_device(const char *device_hw_id) {
#ifdef _WIN32
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(350);
    ComInitGuard com;
    if (FAILED(com.hr)) {
        return;
    }
    IMMDevice *dev = nullptr;
    std::string err;
    if (FAILED(resolve_wasapi_endpoint(device_hw_id, &dev, err)) || dev == nullptr) {
        return;
    }
    for (int attempt = 0; attempt < 4 && std::chrono::steady_clock::now() < deadline; ++attempt) {
        IAudioClient *client = nullptr;
        HRESULT hr = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client));
        if (FAILED(hr) || !client) {
            break;
        }
        WAVEFORMATEX *mix = nullptr;
        hr = client->GetMixFormat(&mix);
        if (SUCCEEDED(hr) && mix != nullptr) {
            hr = client->Initialize(
                AUDCLNT_SHAREMODE_SHARED,
                0,
                200000, // 20 ms prime at endpoint's native mix format
                0,
                mix,
                nullptr
            );
            if (SUCCEEDED(hr)) {
                UINT32 buf_frames = 0;
                IAudioRenderClient *render = nullptr;
                if (SUCCEEDED(client->GetBufferSize(&buf_frames)) && buf_frames > 0 &&
                    SUCCEEDED(client->GetService(__uuidof(IAudioRenderClient), reinterpret_cast<void**>(&render))) &&
                    render != nullptr) {
                    BYTE *data = nullptr;
                    if (SUCCEEDED(render->GetBuffer(buf_frames, &data)) && data != nullptr) {
                        render->ReleaseBuffer(buf_frames, AUDCLNT_BUFFERFLAGS_SILENT);
                    }
                    if (SUCCEEDED(client->Start())) {
                        // #79: Give audiodg.exe ~2 mixer quanta to switch DAC clocks back to Shared mix format.
                        std::this_thread::sleep_for(std::chrono::milliseconds(20));
                        client->Stop();
                    }
                    client->Reset();
                    render->Release();
                } else {
                    client->Reset();
                }
                CoTaskMemFree(mix);
                client->Release();
                break;
            }
            CoTaskMemFree(mix);
        }
        client->Release();
        if (hr != AUDCLNT_E_DEVICE_IN_USE) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
    dev->Release();
#elif defined(__linux__) && !defined(__ANDROID__)
    const std::string hw_id = (device_hw_id != nullptr) ? device_hw_id : "";
    const std::string target_card_id = alsa_card_id_from_hw_id(hw_id);
    std::string target_card_desc;
    if (!target_card_id.empty()) {
        for (const auto &c : parse_proc_asound_cards()) {
            if (c.short_id == target_card_id || std::to_string(c.index) == target_card_id) {
                target_card_desc = c.long_name;
                break;
            }
        }
    }

    struct SinkEntry {
        uint32_t index = 0;
        std::string name;
        std::string desc;
    };
    struct SinkListState {
        std::vector<SinkEntry> sinks;
        bool done = false;
    } sink_state;
    std::vector<std::string> matched_sinks;

    // Step A: Enumerate real sinks via libpulse.so.0 and unsuspend each real sink index
    // (PipeWire's pipewire-pulse ignores/rejects PA_INVALID_INDEX = 0xFFFFFFFFu).
    auto& ctl = pulse_ctl_api();
    if (ctl.load()) {
        void *ml = ctl.mainloop_new();
        if (ml) {
            void *api = ctl.mainloop_get_api(ml);
            void *ctx = api ? ctl.context_new(api, "7ZLAF Studio Handback") : nullptr;
            if (ctx) {
                // PA_CONTEXT_NOAUTOSPAWN = 1
                if (ctl.context_connect(ctx, nullptr, 1, nullptr) >= 0) {
                    bool ready = false;
                    const auto ready_deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(150);
                    while (std::chrono::steady_clock::now() < ready_deadline) {
                        int ret = 0;
                        ctl.mainloop_iterate(ml, 0, &ret);
                        const int st = ctl.context_get_state(ctx);
                        if (st == 4 /* PA_CONTEXT_READY */) {
                            ready = true;
                            break;
                        }
                        if (st == 5 /* PA_CONTEXT_FAILED */ || st == 6 /* PA_CONTEXT_TERMINATED */) {
                            break;
                        }
                        std::this_thread::sleep_for(std::chrono::milliseconds(5));
                    }
                    auto wait_op = [&](void *op, int timeout_ms) {
                        if (!op) return;
                        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
                        while (std::chrono::steady_clock::now() < deadline) {
                            int ret = 0;
                            ctl.mainloop_iterate(ml, 0, &ret);
                            if (ctl.operation_get_state(op) != 0 /* PA_OPERATION_RUNNING */) {
                                break;
                            }
                            std::this_thread::sleep_for(std::chrono::milliseconds(5));
                        }
                        ctl.operation_unref(op);
                    };
                    if (ready && ctl.context_get_sink_info_list) {
                        auto sink_cb = [](void *, const void *raw_info, int eol, void *ud) {
                            auto *st = static_cast<SinkListState *>(ud);
                            if (!st) return;
                            if (eol > 0) {
                                st->done = true;
                                return;
                            }
                            if (!raw_info) return;
                            const auto *si = static_cast<const PulseSinkInfoPrefix *>(raw_info);
                            SinkEntry e;
                            e.index = si->index;
                            if (si->name) e.name = si->name;
                            if (si->description) e.desc = si->description;
                            st->sinks.push_back(std::move(e));
                        };
                        void *list_op = ctl.context_get_sink_info_list(ctx, sink_cb, &sink_state);
                        wait_op(list_op, 120);
                        for (const auto &s : sink_state.sinks) {
                            wait_op(ctl.context_suspend_sink_by_id(ctx, s.index, 0, nullptr, nullptr), 60);
                            if (ctl.context_suspend_sink_by_name && !s.name.empty()) {
                                wait_op(ctl.context_suspend_sink_by_name(ctx, s.name.c_str(), 0, nullptr, nullptr), 60);
                            }
                            const bool match_card = !target_card_id.empty() &&
                                (s.name.find(target_card_id) != std::string::npos ||
                                 s.desc.find(target_card_id) != std::string::npos ||
                                 (!target_card_desc.empty() && s.desc.find(target_card_desc) != std::string::npos));
                            if (match_card && !s.name.empty()) {
                                matched_sinks.push_back(s.name);
                            }
                        }
                    } else if (ready) {
                        wait_op(ctl.context_suspend_sink_by_id(ctx, 0xFFFFFFFFu, 0, nullptr, nullptr), 80);
                    }
                    ctl.context_disconnect(ctx);
                }
                ctl.context_unref(ctx);
            }
            ctl.mainloop_free(ml);
        }
    }

    // Step B: Write 20 ms of silence (960 stereo float frames @ 48 kHz) and drain so WirePlumber/PipeWire
    // immediately re-opens hw:CARD=... on the released ALSA card.
    auto& pulse = pulse_api();
    if (pulse.load()) {
        const PulseSampleSpec ss{5 /* PA_SAMPLE_FLOAT32LE */, 48000u, 2u};
        static constexpr size_t kWakeFrames = 960; // 20 ms @ 48 kHz
        std::vector<float> silence(kWakeFrames * 2u, 0.0f);
        auto wake_sink = [&](const char *sink_name) {
            for (int attempt = 0; attempt < 4; ++attempt) {
                int pa_err = 0;
                void *pa = pulse.simple_new(
                    nullptr, "7ZLAF Studio", 1 /* PA_STREAM_PLAYBACK */, sink_name,
                    "Device Handback", &ss, nullptr, nullptr, &pa_err
                );
                if (pa) {
                    int wr_err = 0;
                    pulse.simple_write(pa, silence.data(), silence.size() * sizeof(float), &wr_err);
                    if (pulse.simple_drain) {
                        int dr_err = 0;
                        pulse.simple_drain(pa, &dr_err);
                    }
                    pulse.simple_free(pa);
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(25));
            }
        };
        for (const auto &sn : matched_sinks) {
            wake_sink(sn.c_str());
        }
        wake_sink(nullptr);
    }
#else
    (void)device_hw_id;
#endif
}

ZLAF_API int zlaf_audio_device_supports_hardware_volume(
    const char *device_hw_id,
    int *out_supported,
    char *detail_out,
    size_t detail_cap
) {
    if (out_supported == nullptr) {
        set_err(detail_out, detail_cap, "Invalid out_supported pointer.");
        return ZLAF_ERR_INVALID_ARG;
    }
    *out_supported = 0;
    if (device_hw_id != nullptr && std::strcmp(device_hw_id, "__null__") == 0) {
        set_err(detail_out, detail_cap, "Headless null sink does not expose hardware volume control.");
        return ZLAF_OK;
    }
#ifdef _WIN32
    ComInitGuard com;
    if (FAILED(com.hr)) {
        set_err(detail_out, detail_cap, "COM initialization failed.");
        return ZLAF_ERR_IO;
    }
    IMMDevice *dev = nullptr;
    std::string err;
    if (FAILED(resolve_wasapi_endpoint(device_hw_id, &dev, err)) || !dev) {
        set_err(detail_out, detail_cap, err);
        return ZLAF_ERR_IO;
    }
    std::string detail;
    const bool ok = probe_wasapi_hardware_volume(dev, nullptr, nullptr, &detail);
    dev->Release();
    *out_supported = ok ? 1 : 0;
    set_err(detail_out, detail_cap, detail);
    return ZLAF_OK;
#elif defined(__linux__) && !defined(__ANDROID__)
    const std::string hw = (device_hw_id != nullptr) ? device_hw_id : "";
    if (!is_direct_alsa_hw_id(hw)) {
        set_err(detail_out, detail_cap, "Shared PipeWire/PulseAudio output uses OS mixer volume.");
        return ZLAF_OK;
    }
    std::string elem_name;
    const bool ok = alsa_hw_volume_probe_or_set(hw, false, 1.0f, &elem_name);
    *out_supported = ok ? 1 : 0;
    set_err(
        detail_out, detail_cap,
        ok ? ("ALSA hardware playback volume element '" + elem_name + "' available (1:1 bit-perfect PCM preserved).")
           : "ALSA hardware endpoint lacks an active playback volume control (fixed 1:1 PCM)."
    );
    return ZLAF_OK;
#else
    (void)device_hw_id;
    set_err(detail_out, detail_cap, "Hardware volume probing is unavailable on this platform.");
    return ZLAF_OK;
#endif
}

} // extern "C"
