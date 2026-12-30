#include "aiff_reader.hpp"
#include "ogg_reader.hpp"
#include "sha256.hpp"
#include "wav_io.hpp"
#include "zlaf/zlaf_core.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#ifdef _WIN32
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #include <windows.h>
  #include <objbase.h>
  #include <mfapi.h>
  #include <mfidl.h>
  #include <mfreadwrite.h>
  #include <mferror.h>
  #include <propidl.h>
#endif

namespace {

void copy_cstr(char *dst, size_t cap, const char *src) noexcept {
    if (dst == nullptr || cap == 0) return;
    if (src == nullptr) { dst[0] = '\0'; return; }
    const size_t n = std::min(cap - 1, std::strlen(src));
    std::memcpy(dst, src, n);
    dst[n] = '\0';
}

void set_err(char *err_out, size_t err_cap, const std::string& msg) noexcept {
    copy_cstr(err_out, err_cap, msg.c_str());
}

std::string lower_ext(const std::filesystem::path& p) {
    std::string ext = zlaf::path_to_utf8(p.extension());
    for (char& c : ext) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return ext;
}

void populate_tags_from_tagger(const char *utf8_path, zlaf_probe_info_t& info) {
    zlaf_media_tags_t mtags{};
    if (zlaf_read_media_tags(utf8_path, &mtags) != ZLAF_OK) {
        return;
    }
    zlaf::TagMap tmap;
    if (mtags.title[0]) tmap["title"] = mtags.title;
    if (mtags.artist[0]) tmap["artist"] = mtags.artist;
    if (mtags.album[0]) tmap["album"] = mtags.album;
    if (mtags.year[0]) tmap["year"] = mtags.year;
    if (mtags.genre[0]) tmap["genre"] = mtags.genre;
    if (mtags.track_number[0]) tmap["tracknumber"] = mtags.track_number;

    const std::string jstr = zlaf::serialize_flat_json_object(tmap);
    info.tags_json = static_cast<char*>(std::malloc(jstr.size() + 1));
    if (info.tags_json != nullptr) {
        std::memcpy(info.tags_json, jstr.data(), jstr.size() + 1);
        info.tags_json_len = jstr.size();
    }
    if (mtags.artwork_data != nullptr && mtags.artwork_len > 0) {
        info.artwork_data = static_cast<uint8_t*>(std::malloc(mtags.artwork_len));
        if (info.artwork_data != nullptr) {
            std::memcpy(info.artwork_data, mtags.artwork_data, mtags.artwork_len);
            info.artwork_len = mtags.artwork_len;
            copy_cstr(info.artwork_mime, sizeof(info.artwork_mime), mtags.artwork_mime);
            copy_cstr(info.artwork_source, sizeof(info.artwork_source), mtags.artwork_source[0] ? mtags.artwork_source : "Embedded");
        }
    }
    zlaf_free_media_tags(&mtags);
}

void attach_folder_cover_if_missing(const std::filesystem::path& fpath, zlaf_probe_info_t& info) {
    if (info.artwork_data != nullptr && info.artwork_len > 0) {
        return;
    }
    std::vector<uint8_t> fart;
    std::string fname, fmime;
    if (!zlaf::find_folder_cover_art(fpath, fart, fname, fmime) || fart.empty()) {
        return;
    }
    info.artwork_data = static_cast<uint8_t*>(std::malloc(fart.size()));
    if (info.artwork_data != nullptr) {
        std::memcpy(info.artwork_data, fart.data(), fart.size());
        info.artwork_len = fart.size();
        copy_cstr(info.artwork_mime, sizeof(info.artwork_mime), fmime.c_str());
        const std::string src = "Folder (" + fname + ")";
        copy_cstr(info.artwork_source, sizeof(info.artwork_source), src.c_str());
    }
}

#ifdef _WIN32

struct MfGuard {
    HRESULT com_hr{E_FAIL};
    bool uninit_com{false};
    bool started_mf{false};

    MfGuard() noexcept {
        com_hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (SUCCEEDED(com_hr)) {
            uninit_com = true;
        } else if (com_hr == RPC_E_CHANGED_MODE) {
            com_hr = S_OK;
        }
        if (SUCCEEDED(com_hr)) {
            if (SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE))) {
                started_mf = true;
            }
        }
    }
    ~MfGuard() {
        if (started_mf) {
            MFShutdown();
        }
        if (uninit_com) {
            CoUninitialize();
        }
    }
};

std::wstring utf8_to_wide(const char *s) {
    if (s == nullptr || s[0] == '\0') return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    if (n <= 1) return {};
    std::wstring out(static_cast<size_t>(n - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, -1, out.data(), n);
    return out;
}

bool decode_with_media_foundation(
    const char *utf8_path,
    volatile int *cancel_flag,
    uint8_t **out_pcm,
    size_t& out_pcm_len,
    uint16_t& out_ch,
    uint16_t& out_sw,
    uint32_t& out_sr,
    std::string& err_msg
) {
    *out_pcm = nullptr;
    out_pcm_len = 0;

    MfGuard mf;
    if (!mf.started_mf) {
        err_msg = "Windows Media Foundation initialization failed.";
        return false;
    }

    const std::wstring wpath = utf8_to_wide(utf8_path);
    IMFAttributes *attrs = nullptr;
    if (SUCCEEDED(MFCreateAttributes(&attrs, 2)) && attrs != nullptr) {
        // Audio-only decode: disable DXVA/video hardware setup overhead.
        attrs->SetUINT32(MF_SOURCE_READER_DISABLE_DXVA, TRUE);
        attrs->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, FALSE);
    }
    IMFSourceReader *reader = nullptr;
    HRESULT hr = MFCreateSourceReaderFromURL(wpath.c_str(), attrs, &reader);
    if (attrs) attrs->Release();
    if (FAILED(hr) || reader == nullptr) {
        char hbuf[32];
        std::snprintf(hbuf, sizeof(hbuf), "0x%08lX", static_cast<unsigned long>(hr));
        err_msg = std::string("Media Foundation could not open audio stream (") + hbuf + ").";
        return false;
    }

    reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE);
    hr = reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), TRUE);
    if (FAILED(hr)) {
        reader->Release();
        err_msg = "No decodable audio stream found in media file.";
        return false;
    }

    // Inspect native bit depth hint so lossless 24-bit FLAC/ALAC stays 24-bit instead of 16-bit!
    UINT32 target_bits = 16;
    IMFMediaType *native_type = nullptr;
    if (SUCCEEDED(reader->GetNativeMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), 0, &native_type)) && native_type != nullptr) {
        UINT32 nat_bits = 0;
        if (SUCCEEDED(native_type->GetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, &nat_bits))) {
            if (nat_bits > 24) target_bits = 32;
            else if (nat_bits > 16) target_bits = 24;
        }
        native_type->Release();
    }

    IMFMediaType *pcm_req = nullptr;
    MFCreateMediaType(&pcm_req);
    pcm_req->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    pcm_req->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
    pcm_req->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, target_bits);

    hr = reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), nullptr, pcm_req);
    if (FAILED(hr) && target_bits != 16) {
        // Retry requesting standard 16-bit PCM (common for lossy MP3/AAC/Opus decoders)
        pcm_req->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
        hr = reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), nullptr, pcm_req);
    }
    pcm_req->Release();
    if (FAILED(hr)) {
        reader->Release();
        err_msg = "Media Foundation could not configure uncompressed PCM decoder output.";
        return false;
    }

    IMFMediaType *actual_type = nullptr;
    hr = reader->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), &actual_type);
    if (FAILED(hr) || actual_type == nullptr) {
        reader->Release();
        err_msg = "Failed reading active PCM format from Media Foundation.";
        return false;
    }

    UINT32 ch = 0, sr = 0, bits = 0;
    actual_type->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &ch);
    actual_type->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &sr);
    actual_type->GetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, &bits);
    actual_type->Release();

    if (ch == 0 || sr == 0 || (bits != 8 && bits != 16 && bits != 24 && bits != 32)) {
        reader->Release();
        err_msg = "Unsupported decoded PCM channel/rate/bit-depth layout.";
        return false;
    }

    out_ch = static_cast<uint16_t>(ch);
    out_sw = static_cast<uint16_t>(bits / 8);
    out_sr = static_cast<uint32_t>(sr);

    const size_t frame_bytes = static_cast<size_t>(out_ch) * out_sw;
    size_t cap = std::max<size_t>(frame_bytes * 65536u, 1024u * 1024u);
    {
        PROPVARIANT duration_var;
        PropVariantInit(&duration_var);
        UINT64 duration_100ns = 0;
        if (SUCCEEDED(reader->GetPresentationAttribute(
                static_cast<DWORD>(MF_SOURCE_READER_MEDIASOURCE),
                MF_PD_DURATION,
                &duration_var)) &&
            duration_var.vt == VT_UI8) {
            duration_100ns = duration_var.uhVal.QuadPart;
        }
        PropVariantClear(&duration_var);
        if (duration_100ns > 0 && out_sr > 0) {
            const uint64_t est_frames = static_cast<uint64_t>(
                (duration_100ns * static_cast<UINT64>(out_sr)) / 10000000ULL
            );
            const uint64_t pcm_est = zlaf_decoder_estimated_pcm_bytes(out_ch, out_sw, est_frames);
            if (zlaf_decoder_check_ram_budget(pcm_est) != ZLAF_OK) {
                reader->Release();
                char mbuf[320];
                zlaf_decoder_format_budget_exceeded(mbuf, sizeof(mbuf), pcm_est, zlaf_decoder_ram_cap_bytes());
                err_msg = mbuf;
                return false;
            }
            if (pcm_est > 0 && pcm_est != UINT64_MAX) {
                // Pre-allocate once with slight headroom for encoder priming/rounding samples
                // to eliminate repeated vector reallocations during ReadSample.
                const uint64_t headroom = static_cast<uint64_t>(frame_bytes) * static_cast<uint64_t>(out_sr / 10u + 4096u);
                const uint64_t desired = (pcm_est <= UINT64_MAX - headroom) ? (pcm_est + headroom) : pcm_est;
                if (zlaf_decoder_check_ram_budget(desired) == ZLAF_OK) {
                    cap = static_cast<size_t>(desired);
                } else {
                    cap = static_cast<size_t>(pcm_est);
                }
            }
        }
    }

    uint8_t *pcm_buf = static_cast<uint8_t *>(std::malloc(cap));
    if (pcm_buf == nullptr) {
        reader->Release();
        err_msg = "Out of memory allocating decoded PCM buffer.";
        return false;
    }
    size_t used = 0;

    while (true) {
        if (cancel_flag != nullptr && *cancel_flag != 0) {
            std::free(pcm_buf);
            reader->Release();
            err_msg = "Audio decode cancelled.";
            return false;
        }
        DWORD flags = 0;
        IMFSample *sample = nullptr;
        hr = reader->ReadSample(
            static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM),
            0, nullptr, &flags, nullptr, &sample
        );
        if (FAILED(hr)) {
            if (sample) sample->Release();
            std::free(pcm_buf);
            reader->Release();
            err_msg = "Error reading PCM frames from Media Foundation decoder.";
            return false;
        }
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
            if (sample) sample->Release();
            break;
        }
        if (sample != nullptr) {
            IMFMediaBuffer *buf = nullptr;
            if (SUCCEEDED(sample->ConvertToContiguousBuffer(&buf)) && buf != nullptr) {
                BYTE *ptr = nullptr;
                DWORD cur_len = 0;
                if (SUCCEEDED(buf->Lock(&ptr, nullptr, &cur_len)) && ptr != nullptr && cur_len > 0) {
                    const uint64_t next_bytes = static_cast<uint64_t>(used) + static_cast<uint64_t>(cur_len);
                    if (zlaf_decoder_check_ram_budget(next_bytes) != ZLAF_OK) {
                        buf->Unlock();
                        buf->Release();
                        sample->Release();
                        std::free(pcm_buf);
                        reader->Release();
                        char mbuf[320];
                        zlaf_decoder_format_budget_exceeded(mbuf, sizeof(mbuf), next_bytes, zlaf_decoder_ram_cap_bytes());
                        err_msg = mbuf;
                        return false;
                    }
                    if (next_bytes > cap) {
                        uint64_t new_cap = std::max<uint64_t>(static_cast<uint64_t>(cap) * 2ULL, next_bytes);
                        if (zlaf_decoder_check_ram_budget(new_cap) != ZLAF_OK) {
                            new_cap = next_bytes;
                        }
                        uint8_t *grown = static_cast<uint8_t *>(std::realloc(pcm_buf, static_cast<size_t>(new_cap)));
                        if (grown == nullptr) {
                            buf->Unlock();
                            buf->Release();
                            sample->Release();
                            std::free(pcm_buf);
                            reader->Release();
                            err_msg = "Out of memory growing decoded PCM buffer.";
                            return false;
                        }
                        pcm_buf = grown;
                        cap = static_cast<size_t>(new_cap);
                    }
                    if (out_sw == 1) {
                        // Convert unsigned 8-bit PCM to signed 8-bit internal convention
                        for (DWORD i = 0; i < cur_len; ++i) {
                            pcm_buf[used + i] = static_cast<uint8_t>(static_cast<int>(ptr[i]) - 128);
                        }
                    } else {
                        std::memcpy(pcm_buf + used, ptr, cur_len);
                    }
                    used += cur_len;
                    buf->Unlock();
                }
                buf->Release();
            }
            sample->Release();
        }
    }

    reader->Release();
    used = (used / frame_bytes) * frame_bytes;
    if (used == 0) {
        std::free(pcm_buf);
        err_msg = "Decoded audio stream contained zero PCM frames.";
        return false;
    }
    *out_pcm = pcm_buf;
    out_pcm_len = used;
    return true;
}

#endif

} // namespace

extern "C" {

ZLAF_API int zlaf_decode_any_audio_file(
    const char *utf8_path,
    int32_t n_threads,
    volatile int *cancel_flag,
    zlaf_decoded_audio_t *out_decoded,
    char *err_out,
    size_t err_cap
) {
    if (utf8_path == nullptr || utf8_path[0] == '\0' || out_decoded == nullptr) {
        set_err(err_out, err_cap, "Invalid audio file decode arguments.");
        return ZLAF_ERR_INVALID_ARG;
    }
    std::memset(out_decoded, 0, sizeof(*out_decoded));

    const std::filesystem::path fpath = zlaf::path_from_utf8(utf8_path);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(fpath, ec)) {
        set_err(err_out, err_cap, std::string("Audio file not found: ") + utf8_path);
        return ZLAF_ERR_IO;
    }

    const std::string ext = lower_ext(fpath);
    if (ext == ".7zlaf") {
        const int rc = zlaf_decode_file_to_pcm(utf8_path, n_threads, cancel_flag, out_decoded);
        if (rc != ZLAF_OK) {
            if (rc == ZLAF_ERR_OOM) {
                zlaf_probe_info_t pi{};
                if (zlaf_probe_file(utf8_path, 0, &pi) == ZLAF_OK) {
                    const uint64_t pcm_est = zlaf_decoder_estimated_pcm_bytes(
                        pi.channels, pi.sample_width, pi.num_frames);
                    zlaf_decoder_format_budget_exceeded(err_out, err_cap, pcm_est, zlaf_decoder_ram_cap_bytes());
                    zlaf_free_probe_info(&pi);
                } else {
                    set_err(err_out, err_cap, "Out of memory: decoder RAM budget exceeded.");
                }
            } else {
                set_err(err_out, err_cap, std::string(".7ZLAF decode failed: ") + zlaf_status_message(rc));
            }
            return rc;
        }
        // Normalize raw .7ZLAF 1-byte unsigned [0..255] PCM to signed int8_t [-128..127] matching WAV & MediaFoundation
        if (out_decoded->info.sample_width == 1 && out_decoded->pcm_data != nullptr) {
            for (size_t i = 0; i < out_decoded->pcm_len; ++i) {
                out_decoded->pcm_data[i] = static_cast<uint8_t>(static_cast<int>(out_decoded->pcm_data[i]) - 128);
            }
            const std::string sha = zlaf::Sha256::hex_of(out_decoded->pcm_data, out_decoded->pcm_len);
            copy_cstr(out_decoded->pcm_sha256, sizeof(out_decoded->pcm_sha256), sha.c_str());
        }
        attach_folder_cover_if_missing(fpath, out_decoded->info);
        return ZLAF_OK;
    }

    if (ext == ".wav" || ext == ".wave") {
        zlaf::WavPcmData probe{};
        int rc = zlaf::probe_riff_wav_pcm(fpath, probe);
        if (rc != ZLAF_OK) {
            set_err(err_out, err_cap, std::string("RIFF WAV probe failed: ") + zlaf_status_message(rc));
            return rc;
        }
        const uint64_t pcm_est = zlaf_decoder_estimated_pcm_bytes(probe.channels, probe.sample_width, probe.num_frames);
        rc = zlaf_decoder_check_ram_budget(pcm_est);
        if (rc != ZLAF_OK) {
            const uint64_t cap = zlaf_decoder_ram_cap_bytes();
            zlaf_decoder_format_budget_exceeded(err_out, err_cap, pcm_est, cap);
            return rc;
        }
        zlaf::WavPcmData wav;
        rc = zlaf::read_riff_wav_pcm(fpath, wav);
        if (rc != ZLAF_OK) {
            set_err(err_out, err_cap, std::string("RIFF WAV decode failed: ") + zlaf_status_message(rc));
            return rc;
        }
        // Note: wav_io stores 1-byte WAV samples as unsigned [0..255]; normalize to signed int8 for playback engine consistency
        if (wav.sample_width == 1) {
            for (uint8_t& b : wav.pcm) {
                b = static_cast<uint8_t>(static_cast<int>(b) - 128);
            }
        }
        uint8_t *buf = static_cast<uint8_t*>(std::malloc(std::max<size_t>(1, wav.pcm.size())));
        if (buf == nullptr) {
            set_err(err_out, err_cap, "Out of memory allocating WAV PCM buffer.");
            return ZLAF_ERR_OOM;
        }
        if (!wav.pcm.empty()) {
            std::memcpy(buf, wav.pcm.data(), wav.pcm.size());
        }
        out_decoded->pcm_data = buf;
        out_decoded->pcm_len = wav.pcm.size();
        out_decoded->info.channels = wav.channels;
        out_decoded->info.sample_width = wav.sample_width;
        out_decoded->info.sample_rate = wav.sample_rate;
        out_decoded->info.num_frames = wav.num_frames;
        out_decoded->info.duration_sec = (wav.sample_rate > 0)
            ? (static_cast<double>(wav.num_frames) / static_cast<double>(wav.sample_rate))
            : 0.0;
        {
            char mbuf[64];
            std::snprintf(mbuf, sizeof(mbuf), "WAV PCM (%u-bit)", static_cast<unsigned>(wav.sample_width * 8));
            copy_cstr(out_decoded->info.mode_label, sizeof(out_decoded->info.mode_label), mbuf);
        }
        const std::string sha = zlaf::Sha256::hex_of(out_decoded->pcm_data, out_decoded->pcm_len);
        copy_cstr(out_decoded->pcm_sha256, sizeof(out_decoded->pcm_sha256), sha.c_str());
        populate_tags_from_tagger(utf8_path, out_decoded->info);
        attach_folder_cover_if_missing(fpath, out_decoded->info);
        return ZLAF_OK;
    }

    // Native AIFF / AIFC decoder (zero Media Foundation dependency)
    if (ext == ".aiff" || ext == ".aif" || ext == ".aifc" || zlaf::aiff::is_aiff_file(fpath)) {
        zlaf::aiff::AiffInfo ai{};
        uint8_t *buf = nullptr;
        size_t buf_len = 0;
        std::string aerr;
        const int arc = zlaf::aiff::decode_file(fpath, cancel_flag, ai, &buf, &buf_len, &aerr);
        if (arc != ZLAF_OK) {
            set_err(err_out, err_cap, aerr.empty() ? std::string(zlaf_status_message(arc)) : aerr);
            return arc;
        }
        out_decoded->pcm_data = buf;
        out_decoded->pcm_len = buf_len;
        out_decoded->info.channels = ai.channels;
        out_decoded->info.sample_width = ai.sample_width;
        out_decoded->info.sample_rate = ai.sample_rate;
        out_decoded->info.num_frames = ai.num_frames;
        out_decoded->info.duration_sec = ai.duration_sec;
        {
            char mbuf[64];
            if (std::memcmp(ai.compression, "fl32", 4) == 0 || std::memcmp(ai.compression, "FL32", 4) == 0) {
                std::snprintf(mbuf, sizeof(mbuf), "AIFC float32 -> PCM (32-bit)");
            } else if (std::memcmp(ai.compression, "fl64", 4) == 0 || std::memcmp(ai.compression, "FL64", 4) == 0) {
                std::snprintf(mbuf, sizeof(mbuf), "AIFC float64 -> PCM (32-bit)");
            } else {
                std::snprintf(mbuf, sizeof(mbuf), "%s PCM (%u-bit)", ai.is_aifc ? "AIFC" : "AIFF", static_cast<unsigned>(ai.sample_width * 8));
            }
            copy_cstr(out_decoded->info.mode_label, sizeof(out_decoded->info.mode_label), mbuf);
        }
        const std::string sha = zlaf::Sha256::hex_of(buf, buf_len);
        copy_cstr(out_decoded->pcm_sha256, sizeof(out_decoded->pcm_sha256), sha.c_str());
        populate_tags_from_tagger(utf8_path, out_decoded->info);
        attach_folder_cover_if_missing(fpath, out_decoded->info);
        return ZLAF_OK;
    }

    // Native Ogg Vorbis (stb_vorbis, MIT/Unlicense) & Ogg Opus (libopus, BSD-3-Clause)
    const zlaf::ogg::Codec ogg_codec = zlaf::ogg::sniff_codec(fpath);
    if (ogg_codec == zlaf::ogg::Codec::Vorbis || ogg_codec == zlaf::ogg::Codec::Opus) {
        zlaf::ogg::OggInfo oi{};
        uint8_t *buf = nullptr;
        size_t buf_len = 0;
        std::string oerr;
        const int orc = zlaf::ogg::decode_file(fpath, cancel_flag, oi, &buf, &buf_len, &oerr);
        if (orc != ZLAF_OK) {
            set_err(err_out, err_cap, oerr.empty() ? std::string(zlaf_status_message(orc)) : oerr);
            return orc;
        }
        out_decoded->pcm_data = buf;
        out_decoded->pcm_len = buf_len;
        out_decoded->info.channels = oi.channels;
        out_decoded->info.sample_width = oi.sample_width;
        out_decoded->info.sample_rate = oi.sample_rate;
        out_decoded->info.num_frames = oi.num_frames;
        out_decoded->info.duration_sec = oi.duration_sec;
        copy_cstr(out_decoded->info.mode_label, sizeof(out_decoded->info.mode_label),
                  oi.codec == zlaf::ogg::Codec::Opus ? "Ogg Opus (16-bit)" : "Ogg Vorbis (16-bit)");
        const std::string sha = zlaf::Sha256::hex_of(buf, buf_len);
        copy_cstr(out_decoded->pcm_sha256, sizeof(out_decoded->pcm_sha256), sha.c_str());
        populate_tags_from_tagger(utf8_path, out_decoded->info);
        attach_folder_cover_if_missing(fpath, out_decoded->info);
        return ZLAF_OK;
    }

#ifdef _WIN32
    uint8_t *mf_buf = nullptr;
    size_t mf_len = 0;
    uint16_t ch = 0, sw = 0;
    uint32_t sr = 0;
    std::string mf_err;
    if (decode_with_media_foundation(utf8_path, cancel_flag, &mf_buf, mf_len, ch, sw, sr, mf_err)) {
        const uint64_t frames = mf_len / (static_cast<size_t>(ch) * sw);
        out_decoded->pcm_data = mf_buf;
        out_decoded->pcm_len = mf_len;
        out_decoded->info.channels = ch;
        out_decoded->info.sample_width = sw;
        out_decoded->info.sample_rate = sr;
        out_decoded->info.num_frames = frames;
        out_decoded->info.duration_sec = static_cast<double>(frames) / static_cast<double>(sr);
        {
            std::string cname = ext.size() > 1 ? ext.substr(1) : std::string("AUDIO");
            for (char &c : cname) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            char mbuf[64];
            std::snprintf(mbuf, sizeof(mbuf), "%s (%u-bit)", cname.c_str(), static_cast<unsigned>(sw * 8));
            copy_cstr(out_decoded->info.mode_label, sizeof(out_decoded->info.mode_label), mbuf);
        }
        const std::string sha = zlaf::Sha256::hex_of(mf_buf, mf_len);
        copy_cstr(out_decoded->pcm_sha256, sizeof(out_decoded->pcm_sha256), sha.c_str());
        populate_tags_from_tagger(utf8_path, out_decoded->info);
        attach_folder_cover_if_missing(fpath, out_decoded->info);
        return ZLAF_OK;
    }
    if (cancel_flag != nullptr && *cancel_flag != 0) {
        set_err(err_out, err_cap, "Audio decode cancelled.");
        return ZLAF_ERR_CANCELLED;
    }
    if (mf_err.rfind("Decoder RAM budget exceeded", 0) == 0) {
        set_err(err_out, err_cap, mf_err);
        return ZLAF_ERR_OOM;
    }
    if (ext == ".flac") {
        const int frc = zlaf_flac_decode_file_to_pcm(utf8_path, 0, 0, cancel_flag, out_decoded, err_out, err_cap);
        if (frc == ZLAF_OK) {
            attach_folder_cover_if_missing(fpath, out_decoded->info);
            return ZLAF_OK;
        }
    }
    set_err(err_out, err_cap, mf_err);
    return ZLAF_ERR_UNSUPPORTED;
#else
    if (ext == ".flac") {
        const int frc = zlaf_flac_decode_file_to_pcm(utf8_path, 0, 0, cancel_flag, out_decoded, err_out, err_cap);
        if (frc == ZLAF_OK) {
            attach_folder_cover_if_missing(fpath, out_decoded->info);
            return ZLAF_OK;
        }
        return frc;
    }
    set_err(err_out, err_cap, std::string("Native container decoding for '") + ext + "' requires WAV/.7ZLAF/.flac or OS codec backend.");
    return ZLAF_ERR_UNSUPPORTED;
#endif
}

ZLAF_API int zlaf_convert_any_audio_to_v5_file(
    const char *utf8_in_path,
    const char *utf8_out_7zlaf_path,
    int overwrite,
    const zlaf_encode_options_t *options,
    zlaf_encode_stats_t *out_stats,
    char *err_out,
    size_t err_cap
) {
    if (utf8_in_path == nullptr || utf8_out_7zlaf_path == nullptr) {
        set_err(err_out, err_cap, "Invalid input or output conversion path.");
        return ZLAF_ERR_INVALID_ARG;
    }
    const std::filesystem::path dst_p = zlaf::path_from_utf8(utf8_out_7zlaf_path);
    std::error_code ec;
    if (!overwrite && std::filesystem::exists(dst_p, ec)) {
        set_err(err_out, err_cap, std::string("Destination file already exists: ") + utf8_out_7zlaf_path);
        return ZLAF_ERR_FILE_EXISTS;
    }

    const std::filesystem::path src_p = zlaf::path_from_utf8(utf8_in_path);
    if (lower_ext(src_p) == ".wav" || lower_ext(src_p) == ".wave") {
        zlaf::WavPcmData wav_probe{};
        int probe_rc = zlaf::probe_riff_wav_pcm(src_p, wav_probe);
        if (probe_rc != ZLAF_OK) {
            set_err(err_out, err_cap, zlaf_status_message(probe_rc));
            return probe_rc;
        }
        const uint64_t pcm_est = zlaf_decoder_estimated_pcm_bytes(
            wav_probe.channels, wav_probe.sample_width, wav_probe.num_frames);
        probe_rc = zlaf_decoder_check_ram_budget(pcm_est);
        if (probe_rc != ZLAF_OK) {
            zlaf_decoder_format_budget_exceeded(err_out, err_cap, pcm_est, zlaf_decoder_ram_cap_bytes());
            return probe_rc;
        }
        // Fast direct WAV -> .7ZLAF path (auto-inheriting WAV tags/artwork if caller did not supply overrides)
        zlaf_encode_options_t merged = options ? *options : zlaf_encode_options_t{};
        std::string auto_tags_json;
        zlaf_media_tags_t src_tags{};
        bool have_src_tags = (zlaf_read_media_tags(utf8_in_path, &src_tags) == ZLAF_OK);
        if (have_src_tags) {
            if (merged.tags_json == nullptr || merged.tags_json[0] == '\0') {
                zlaf::TagMap tm;
                if (src_tags.title[0]) tm["title"] = src_tags.title;
                if (src_tags.artist[0]) tm["artist"] = src_tags.artist;
                if (src_tags.album[0]) tm["album"] = src_tags.album;
                if (src_tags.year[0]) tm["year"] = src_tags.year;
                if (src_tags.genre[0]) tm["genre"] = src_tags.genre;
                if (src_tags.track_number[0]) tm["tracknumber"] = src_tags.track_number;
                if (!tm.empty()) {
                    auto_tags_json = zlaf::serialize_flat_json_object(tm);
                    merged.tags_json = auto_tags_json.c_str();
                }
            }
            if (merged.artwork_data == nullptr && src_tags.artwork_data != nullptr && src_tags.artwork_len > 0) {
                merged.artwork_data = src_tags.artwork_data;
                merged.artwork_len = src_tags.artwork_len;
            }
        }
        const int rc = zlaf_encode_wav_to_v5_file(utf8_in_path, utf8_out_7zlaf_path, overwrite, &merged, out_stats);
        if (have_src_tags) zlaf_free_media_tags(&src_tags);
        if (rc != ZLAF_OK) {
            set_err(err_out, err_cap, zlaf_status_message(rc));
        }
        return rc;
    }

    zlaf_decoded_audio_t dec{};
    int rc = zlaf_decode_any_audio_file(
        utf8_in_path,
        0,
        options ? options->cancel_flag : nullptr,
        &dec,
        err_out,
        err_cap
    );
    if (rc != ZLAF_OK) {
        return rc;
    }

    // For sample_width == 1, zlaf_encode_pcm_to_v5_buffer expects unsigned [0..255] WAV convention
    if (dec.info.sample_width == 1) {
        for (size_t i = 0; i < dec.pcm_len; ++i) {
            dec.pcm_data[i] = static_cast<uint8_t>(static_cast<int>(static_cast<int8_t>(dec.pcm_data[i])) + 128);
        }
    }

    zlaf_encode_options_t merged = options ? *options : zlaf_encode_options_t{};
    if ((merged.tags_json == nullptr || merged.tags_json[0] == '\0') && dec.info.tags_json != nullptr) {
        merged.tags_json = dec.info.tags_json;
    }
    if (merged.artwork_data == nullptr && dec.info.artwork_data != nullptr && dec.info.artwork_len > 0) {
        merged.artwork_data = dec.info.artwork_data;
        merged.artwork_len = dec.info.artwork_len;
    }

    uint8_t *out_bytes = nullptr;
    size_t out_len = 0;
    rc = zlaf_encode_pcm_to_v5_buffer(
        dec.pcm_data,
        dec.pcm_len,
        dec.info.channels,
        dec.info.sample_width,
        dec.info.sample_rate,
        &merged,
        &out_bytes,
        &out_len,
        out_stats
    );
    zlaf_free_decoded_audio(&dec);
    if (rc != ZLAF_OK) {
        set_err(err_out, err_cap, zlaf_status_message(rc));
        return rc;
    }

    int werr = ZLAF_OK;
    const bool wok = zlaf::write_file_bytes_atomic(dst_p, out_bytes, out_len, overwrite != 0, werr);
    zlaf_free_buffer(out_bytes);
    if (!wok) {
        set_err(err_out, err_cap, zlaf_status_message(werr));
        return (werr != ZLAF_OK) ? werr : ZLAF_ERR_IO;
    }
    return ZLAF_OK;
}

} // extern "C"
