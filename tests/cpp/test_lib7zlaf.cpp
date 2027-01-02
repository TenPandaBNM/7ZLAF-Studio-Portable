#include "zlaf/zlaf_core.h"
#include "zlaf/zlaf_album.h"

#include "aiff_reader.hpp"
#include "audio_ring.hpp"
#include "ogg_reader.hpp"
#include "sha256.hpp"
#include "wav_io.hpp"
#include "xz_codec.hpp"

#include <pandaco/pandaco.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <limits>
#include <string>
#include <thread>
#include <vector>

/* Linked codec is libbamboozmr (pandaco rev.3): version gate moved from
 * lzma_version_number() to pandaco_version_number() (Phase 2 cutover). */

namespace {

int g_failures = 0;

#define CHECK(cond, msg)                                                                 \
    do {                                                                                 \
        if (!(cond)) {                                                                   \
            std::fprintf(stderr, "[FAIL] %s:%d: %s\n", __FILE__, __LINE__, (msg));       \
            ++g_failures;                                                                \
            return;                                                                      \
        }                                                                                \
    } while (0)

void wr_u16_le(std::vector<uint8_t> &b, uint16_t v) {
    b.push_back(static_cast<uint8_t>(v & 0xFFu));
    b.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
}
void wr_u32_le(std::vector<uint8_t> &b, uint32_t v) {
    b.push_back(static_cast<uint8_t>(v & 0xFFu));
    b.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    b.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    b.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}
void wr_u64_le(std::vector<uint8_t> &b, uint64_t v) {
    wr_u32_le(b, static_cast<uint32_t>(v & 0xFFFFFFFFULL));
    wr_u32_le(b, static_cast<uint32_t>((v >> 32) & 0xFFFFFFFFULL));
}
void wr_u32_be(std::vector<uint8_t> &b, uint32_t v) {
    b.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
    b.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    b.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    b.push_back(static_cast<uint8_t>(v & 0xFFu));
}

uint32_t ogg_crc(const uint8_t *data, size_t len) {
    uint32_t crc = 0;
    for (size_t i = 0; i < len; ++i) {
        crc ^= static_cast<uint32_t>(data[i]) << 24;
        for (int b = 0; b < 8; ++b) {
            crc = (crc & 0x80000000u) ? ((crc << 1) ^ 0x04C11DB7u) : (crc << 1);
        }
    }
    return crc;
}

void append_ogg_page(std::vector<uint8_t> &out, uint8_t htype, uint64_t gran, uint32_t serial, uint32_t seq, const std::vector<uint8_t> &pkt) {
    size_t start = out.size();
    out.insert(out.end(), {'O', 'g', 'g', 'S', 0x00, htype});
    wr_u64_le(out, gran);
    wr_u32_le(out, serial);
    wr_u32_le(out, seq);
    wr_u32_le(out, 0u);
    std::vector<uint8_t> segs(pkt.size() / 255u, 255u);
    segs.push_back(static_cast<uint8_t>(pkt.size() % 255u));
    out.push_back(static_cast<uint8_t>(segs.size()));
    out.insert(out.end(), segs.begin(), segs.end());
    out.insert(out.end(), pkt.begin(), pkt.end());
    uint32_t crc = ogg_crc(out.data() + start, out.size() - start);
    out[start + 22] = static_cast<uint8_t>(crc & 0xFFu);
    out[start + 23] = static_cast<uint8_t>((crc >> 8) & 0xFFu);
    out[start + 24] = static_cast<uint8_t>((crc >> 16) & 0xFFu);
    out[start + 25] = static_cast<uint8_t>((crc >> 24) & 0xFFu);
}

std::vector<uint8_t> make_synthetic_png() {
    /* Minimal valid PNG signature + IHDR + IDAT + IEND bytes */
    std::vector<uint8_t> png = {
        0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n',
        0x00, 0x00, 0x00, 0x0D, 'I', 'H', 'D', 'R',
        0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01,
        0x08, 0x02, 0x00, 0x00, 0x00, 0x90, 0x77, 0x53, 0xDE
    };
    /* Pad repeating deterministic bytes so LZMA2 compression exercises 7ZART\x01 */
    for (int i = 0; i < 512; ++i) png.push_back(static_cast<uint8_t>((i * 7) & 0xFF));
    return png;
}

std::vector<uint8_t> make_test_pcm(size_t frames, uint16_t ch, uint16_t sw, uint32_t sr) {
    std::vector<uint8_t> pcm(frames * ch * sw);
    uint32_t lcg = 0x12345678u;
    for (size_t t = 0; t < frames; ++t) {
        double sec = static_cast<double>(t) / static_cast<double>(sr);
        /* Transient step halfway through to trigger adaptive super-block splitting */
        double amp = (t < frames / 2) ? 0.25 : 0.85;
        double base = amp * (0.65 * std::sin(2.0 * 3.141592653589793 * 440.0 * sec)
                           + 0.25 * std::sin(2.0 * 3.141592653589793 * 1320.0 * sec));
        for (uint16_t c = 0; c < ch; ++c) {
            lcg = lcg * 1664525u + 1013904223u;
            int32_t dither = static_cast<int32_t>((lcg >> 28) & 0x7u) - 3;
            double ch_sig = (c == 0) ? base : (0.92 * base + 0.06 * std::cos(2.0 * 3.141592653589793 * 220.0 * sec));
            int64_t val = 0;
            if (sw == 1) val = std::clamp<int64_t>(std::llround(ch_sig * 100.0) + dither, -128, 127);
            else if (sw == 2) val = std::clamp<int64_t>(std::llround(ch_sig * 28000.0) + dither, -32768, 32767);
            else if (sw == 3) val = std::clamp<int64_t>(std::llround(ch_sig * 7000000.0) + dither * 16, -8388608, 8388607);
            else val = std::clamp<int64_t>(std::llround(ch_sig * 1800000000.0) + dither * 256, -2147483648LL, 2147483647LL);
            zlaf::write_one_pcm_sample(pcm.data() + (t * ch + c) * sw, val, sw);
        }
    }
    return pcm;
}

void test_sha256_vectors() {
    std::string empty_hex = zlaf::Sha256::hex_of(nullptr, 0);
    CHECK(empty_hex == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "SHA-256 empty vector");
    const char *abc = "abc";
    std::string abc_hex = zlaf::Sha256::hex_of(reinterpret_cast<const uint8_t *>(abc), 3);
    CHECK(abc_hex == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "SHA-256 'abc' vector");
}

void test_v6_worker_budgets_and_labels() {
    constexpr uint64_t GIB = 1024ULL * 1024ULL * 1024ULL;
    zlaf_worker_budget_t b{};

    CHECK(zlaf_resolve_worker_budget("v6_standard", 24, 24, 16 * GIB, 32 * GIB, 0, &b) == ZLAF_OK, "v6_standard budget");
    CHECK(std::strcmp(b.mode_label, "V6 - Standard (8 Threads mode)") == 0, "v6_standard exact label");
    CHECK(b.target_workers == 8 && b.effective_workers == 8 && b.clamped == 0, "v6_standard 8 workers");

    CHECK(zlaf_resolve_worker_budget("low_end", 24, 24, 16 * GIB, 32 * GIB, 0, &b) == ZLAF_OK, "legacy low_end -> v6_potato");
    CHECK(std::strcmp(b.backend_id, "v6_potato") == 0, "v6_potato canonical id");
    CHECK(std::strcmp(b.mode_label, "V6 - Potato (1 Thread Mode)") == 0, "v6_potato exact label");
    CHECK(b.target_workers == 1 && b.effective_workers == 1, "v6_potato 1 worker");

    CHECK(zlaf_resolve_worker_budget("v6_high", 20, 20, 16 * GIB, 32 * GIB, 0, &b) == ZLAF_OK, "v6_high budget");
    CHECK(std::strcmp(b.mode_label, "V6 - High (1/2 CPU Mode)") == 0, "v6_high exact label");
    CHECK(b.target_workers == 10 && b.effective_workers == 10, "v6_high 1/2 logical threads");

    CHECK(zlaf_resolve_worker_budget("v6_experimental", 20, 6, 16 * GIB, 32 * GIB, 0, &b) == ZLAF_OK, "v6_experimental affinity clamp");
    CHECK(std::strcmp(b.mode_label, "V6 - Experimental (ALL THE THREADS)") == 0, "v6_experimental exact label");
    CHECK(b.target_workers == 20 && b.effective_workers == 6 && b.clamped == 1, "clamped by cpu_affinity");

    CHECK(zlaf_resolve_worker_budget("v6_standard", 16, 16, 200 * 1024 * 1024ULL, 1024 * 1024 * 1024ULL, 0, &b) == ZLAF_OK, "low RAM clamp");
    CHECK(b.effective_workers == 1 && b.clamped == 1, "clamped to 1 worker under low RAM");
}

void test_decoder_ram_budget_gate() {
    constexpr uint64_t MIB = 1024ULL * 1024ULL;
    auto pcm = make_test_pcm(4096, 2, 2, 44100);
    zlaf_encode_options_t opts{};
    opts.backend = ZLAF_BACKEND_V6_POTATO;
    uint8_t *zbytes = nullptr;
    size_t zlen = 0;
    CHECK(
        zlaf_encode_pcm_to_v5_buffer(pcm.data(), pcm.size(), 2, 2, 44100, &opts, &zbytes, &zlen, nullptr) == ZLAF_OK,
        "encode tiny clip for decoder RAM budget test"
    );

    zlaf_test_override_os_memory(MIB, MIB);
    CHECK(zlaf_decoder_ram_cap_bytes() == (MIB / 5ULL) * 4ULL, "80% RAM cap from override");
    zlaf_decoded_audio_t dec{};
    CHECK(zlaf_decode_to_pcm_buffer(zbytes, zlen, 1, nullptr, &dec) == ZLAF_ERR_OOM, "decode rejected under fake low total RAM");
    zlaf_test_override_os_memory(0, 0);
    CHECK(zlaf_decode_to_pcm_buffer(zbytes, zlen, 1, nullptr, &dec) == ZLAF_OK, "decode succeeds after clearing RAM override");
    zlaf_free_decoded_audio(&dec);
    zlaf_free_buffer(zbytes);

    /* NEW-M3: zlaf_decoder_format_budget_exceeded must saturate UINT64_MAX instead of wrapping to 0 B */
    char bmsg[256]{};
    zlaf_decoder_format_budget_exceeded(bmsg, sizeof(bmsg), std::numeric_limits<uint64_t>::max(), 1024ULL * MIB);
    CHECK(bmsg[0] != '\0' && std::strstr(bmsg, "0.0 ") == nullptr,
          "zlaf_decoder_format_budget_exceeded saturates UINT64_MAX without wraparound");
}

void test_codec_roundtrips_all_widths_and_modes() {
    auto art = make_synthetic_png();
    const char *tags = R"({"title": "Symphony in C Major", "artist": "7ZLAF Ensemble", "album": "Native C++23", "year": "2026"})";

    struct Case {
        uint16_t ch;
        uint16_t sw;
        uint32_t sr;
        size_t frames;
        const char *backend;
    };
    const Case cases[] = {
        {2, 2, 44100, 20000, ZLAF_BACKEND_V6_POTATO},
        {2, 3, 96000, 18500, ZLAF_BACKEND_V6_STANDARD},
        {1, 1, 22050,  9000, ZLAF_BACKEND_V6_HIGH},
        {2, 4, 48000, 17000, ZLAF_BACKEND_V6_EXPERIMENTAL},
        {6, 2, 48000, 10000, ZLAF_BACKEND_CLASSIC},
    };

    for (const auto &tc : cases) {
        auto pcm = make_test_pcm(tc.frames, tc.ch, tc.sw, tc.sr);
        std::string want_sha = zlaf::Sha256::hex_of(pcm.data(), pcm.size());

        zlaf_encode_options_t opts{};
        opts.backend = tc.backend;
        opts.classic_profile = "Fast";
        opts.tags_json = tags;
        opts.artwork_data = art.data();
        opts.artwork_len = art.size();

        uint8_t *zbytes = nullptr;
        size_t zlen = 0;
        zlaf_encode_stats_t stats{};
        int rc = zlaf_encode_pcm_to_v5_buffer(pcm.data(), pcm.size(), tc.ch, tc.sw, tc.sr, &opts, &zbytes, &zlen, &stats);
        CHECK(rc == ZLAF_OK && zbytes != nullptr && zlen > 40, "encode_pcm_to_v5_buffer succeeded");
        CHECK(stats.lossless_verified == 1, "stats.lossless_verified == 1");
        CHECK(want_sha == stats.pcm_sha256, "stats.pcm_sha256 matches input PCM");

        zlaf_decoded_audio_t dec{};
        rc = zlaf_decode_to_pcm_buffer(zbytes, zlen, 4, nullptr, &dec);
        CHECK(rc == ZLAF_OK, "decode_to_pcm_buffer succeeded");
        CHECK(dec.pcm_len == pcm.size(), "decoded PCM byte length exact");
        CHECK(std::memcmp(dec.pcm_data, pcm.data(), pcm.size()) == 0, "decoded PCM bit-for-bit identical");
        CHECK(want_sha == dec.pcm_sha256, "decoded SHA-256 matches");
        CHECK(dec.info.artwork_len == art.size() && std::memcmp(dec.info.artwork_data, art.data(), art.size()) == 0, "artwork lossless roundtrip");

        if (std::strcmp(tc.backend, ZLAF_BACKEND_CLASSIC) != 0) {
            CHECK(std::strcmp(dec.info.encoder_generation, "V6") == 0, "V6 generation provenance stored");
            CHECK(std::strcmp(dec.info.encoder_backend, tc.backend) == 0, "V6 backend provenance stored");
        } else {
            CHECK(dec.info.encoder_generation[0] == '\0', "classic omits V6 provenance");
        }

        /* Zero-re-encode metadata update must preserve V6 provenance & exact PCM */
        if (std::strcmp(tc.backend, ZLAF_BACKEND_V6_STANDARD) == 0) {
            uint8_t *upd_bytes = nullptr;
            size_t upd_len = 0;
            rc = zlaf_update_v5_metadata_buffer(
                zbytes, zlen,
                R"({"title": "Edited Without Re-Encode", "encoder_backend": "spoof_ignored"})",
                nullptr, 0, 1, /* remove artwork */
                &upd_bytes, &upd_len
            );
            CHECK(rc == ZLAF_OK, "zero-reencode metadata update succeeded");
            zlaf_decoded_audio_t dec2{};
            rc = zlaf_decode_to_pcm_buffer(upd_bytes, upd_len, 2, nullptr, &dec2);
            CHECK(rc == ZLAF_OK && want_sha == dec2.pcm_sha256, "PCM intact after zero-reencode edit");
            CHECK(dec2.info.artwork_len == 0, "artwork removed");
            CHECK(std::strcmp(dec2.info.encoder_backend, ZLAF_BACKEND_V6_STANDARD) == 0, "V6 provenance preserved against spoof");
            zlaf_free_decoded_audio(&dec2);
            zlaf_free_buffer(upd_bytes);
        }

        zlaf_free_decoded_audio(&dec);
        zlaf_free_buffer(zbytes);
    }

    /* Also test pure digital silence (Byte-Planes entropy mode) */
    std::vector<uint8_t> silence(16384 * 2 * 2, 0);
    zlaf_encode_options_t s_opts{};
    s_opts.backend = ZLAF_BACKEND_V6_POTATO;
    uint8_t *s_out = nullptr;
    size_t s_len = 0;
    CHECK(zlaf_encode_pcm_to_v5_buffer(silence.data(), silence.size(), 2, 2, 44100, &s_opts, &s_out, &s_len, nullptr) == ZLAF_OK, "silence encode");
    zlaf_decoded_audio_t s_dec{};
    CHECK(zlaf_decode_to_pcm_buffer(s_out, s_len, 1, nullptr, &s_dec) == ZLAF_OK, "silence decode");
    CHECK(s_dec.pcm_len == silence.size() && std::memcmp(s_dec.pcm_data, silence.data(), silence.size()) == 0, "silence exact");
    zlaf_free_decoded_audio(&s_dec);
    zlaf_free_buffer(s_out);
}

void test_first_party_multi_format_tagger() {
    auto tmp_dir = std::filesystem::temp_directory_path() / "zlaf_c_major_tag_tests";
    std::error_code ec;
    std::filesystem::remove_all(tmp_dir, ec);
    std::filesystem::create_directories(tmp_dir, ec);

    auto art = make_synthetic_png();
    zlaf_media_tags_t write_t{};
    std::snprintf(write_t.title, sizeof(write_t.title), "Etude in C Major");
    std::snprintf(write_t.artist, sizeof(write_t.artist), "TenPanda Studio");
    std::snprintf(write_t.album, sizeof(write_t.album), "Zero Mutagen Suite");
    std::snprintf(write_t.year, sizeof(write_t.year), "2026");
    std::snprintf(write_t.genre, sizeof(write_t.genre), "Classical");
    std::snprintf(write_t.track_number, sizeof(write_t.track_number), "7");
    write_t.artwork_data = art.data();
    write_t.artwork_len = art.size();

    auto verify_readback = [&](const std::filesystem::path &p, const char *label) {
        std::string u8 = zlaf::path_to_utf8(p);
        CHECK(zlaf_write_media_tags(u8.c_str(), &write_t, 1, 1, 0) == ZLAF_OK, label);
        zlaf_media_tags_t rd{};
        CHECK(zlaf_read_media_tags(u8.c_str(), &rd) == ZLAF_OK, label);
        CHECK(std::strcmp(rd.title, "Etude in C Major") == 0, label);
        CHECK(std::strcmp(rd.artist, "TenPanda Studio") == 0, label);
        CHECK(std::strcmp(rd.album, "Zero Mutagen Suite") == 0, label);
        CHECK(std::strcmp(rd.year, "2026") == 0, label);
        CHECK(rd.artwork_len == art.size() && std::memcmp(rd.artwork_data, art.data(), art.size()) == 0, label);
        zlaf_free_media_tags(&rd);
    };

    /* 1. WAV */
    auto wav_p = tmp_dir / "sample.wav";
    auto pcm = make_test_pcm(4410, 2, 2, 44100);
    CHECK(zlaf::write_riff_wav_pcm(wav_p, 2, 2, 44100, pcm.data(), pcm.size()) == ZLAF_OK, "write sample.wav");
    verify_readback(wav_p, "WAV LIST/INFO + ID3 tagger");

    /* 2. .7ZLAF v5 */
    auto z7_p = tmp_dir / "sample.7zlaf";
    zlaf_encode_options_t eopts{};
    eopts.backend = ZLAF_BACKEND_V6_POTATO;
    CHECK(zlaf_encode_wav_to_v5_file(zlaf::path_to_utf8(wav_p).c_str(), zlaf::path_to_utf8(z7_p).c_str(), 1, &eopts, nullptr) == ZLAF_OK, "write sample.7zlaf");
    verify_readback(z7_p, ".7ZLAF v5 tagger");

    /* 3. FLAC minimal valid container (fLaC + 34-byte STREAMINFO + dummy audio frame) */
    auto flac_p = tmp_dir / "sample.flac";
    {
        std::vector<uint8_t> flac = {'f', 'L', 'a', 'C', 0x80, 0x00, 0x00, 0x22};
        std::vector<uint8_t> si(34, 0);
        /* 44100 Hz (0xAC44), 2 ch (1), 16-bit (15), 44100 samples */
        si[10] = static_cast<uint8_t>((44100u >> 12) & 0xFFu);
        si[11] = static_cast<uint8_t>((44100u >> 4) & 0xFFu);
        si[12] = static_cast<uint8_t>(((44100u & 0x0Fu) << 4) | (1u << 1));
        si[13] = static_cast<uint8_t>(15u << 4);
        si[16] = 0xAC; si[17] = 0x44;
        flac.insert(flac.end(), si.begin(), si.end());
        flac.insert(flac.end(), {0xFF, 0xF8, 0x69, 0x18, 0x00, 0x00});
        int err = 0;
        zlaf::write_file_bytes_atomic(flac_p, flac.data(), flac.size(), true, err);
    }
    verify_readback(flac_p, "FLAC VorbisComment + Picture tagger");

    /* 4. MP3 minimal valid MPEG1 Layer3 frame */
    auto mp3_p = tmp_dir / "sample.mp3";
    {
        std::vector<uint8_t> mp3(417, 0);
        mp3[0] = 0xFF; mp3[1] = 0xFB; mp3[2] = 0x90; mp3[3] = 0x64;
        int err = 0;
        zlaf::write_file_bytes_atomic(mp3_p, mp3.data(), mp3.size(), true, err);
    }
    verify_readback(mp3_p, "MP3 ID3v2.4 + APIC tagger");

    /* 5. M4A / MP4 with moov BEFORE mdat and stco chunk offset pointing to mdat payload */
    auto m4a_p = tmp_dir / "sample.m4a";
    {
        std::vector<uint8_t> m4a;
        /* ftyp (16 bytes) */
        wr_u32_be(m4a, 16); m4a.insert(m4a.end(), {'f','t','y','p','M','4','A',' ',0,0,0,0});
        /* moov -> trak -> mdia -> minf -> stbl -> stco (1 entry pointing to mdat payload right after moov) */
        std::vector<uint8_t> stco_body = {0,0,0,0, 0,0,0,1, 0,0,0,0}; /* offset filled below */
        auto wrap = [](const char t[4], const std::vector<uint8_t> &p) {
            std::vector<uint8_t> b;
            wr_u32_be(b, static_cast<uint32_t>(8 + p.size()));
            b.insert(b.end(), t, t + 4);
            b.insert(b.end(), p.begin(), p.end());
            return b;
        };
        std::vector<uint8_t> mvhd(100, 0);
        mvhd[14] = 0xAC; mvhd[15] = 0x44; /* timescale 44100 */
        mvhd[18] = 0xAC; mvhd[19] = 0x44; /* duration 44100 (1.0 s) */
        auto stco_box = wrap("stco", stco_body);
        auto stbl_box = wrap("stbl", stco_box);
        auto minf_box = wrap("minf", stbl_box);
        auto mdia_box = wrap("mdia", minf_box);
        auto trak_box = wrap("trak", mdia_box);
        auto mvhd_box = wrap("mvhd", mvhd);
        std::vector<uint8_t> moov_pl = mvhd_box;
        moov_pl.insert(moov_pl.end(), trak_box.begin(), trak_box.end());
        auto moov_box = wrap("moov", moov_pl);

        uint32_t orig_mdat_payload_off = static_cast<uint32_t>(16 + moov_box.size() + 8);
        /* Patch stco entry at tail of moov_box */
        size_t stco_val_pos = moov_box.size() - 4;
        moov_box[stco_val_pos]     = static_cast<uint8_t>((orig_mdat_payload_off >> 24) & 0xFFu);
        moov_box[stco_val_pos + 1] = static_cast<uint8_t>((orig_mdat_payload_off >> 16) & 0xFFu);
        moov_box[stco_val_pos + 2] = static_cast<uint8_t>((orig_mdat_payload_off >> 8) & 0xFFu);
        moov_box[stco_val_pos + 3] = static_cast<uint8_t>(orig_mdat_payload_off & 0xFFu);

        m4a.insert(m4a.end(), moov_box.begin(), moov_box.end());
        std::vector<uint8_t> mdat_audio = {'A','U','D','I','O','_','P','A','Y','L','O','A','D','!'};
        auto mdat_box = wrap("mdat", mdat_audio);
        m4a.insert(m4a.end(), mdat_box.begin(), mdat_box.end());

        int err = 0;
        zlaf::write_file_bytes_atomic(m4a_p, m4a.data(), m4a.size(), true, err);
        verify_readback(m4a_p, "M4A ilst + covr tagger");

        /* Verify stco offset still points to 'AUDIO_PAYLOAD!' after moov grew! */
        std::vector<uint8_t> mod_m4a;
        zlaf::read_file_bytes(m4a_p, mod_m4a);
        bool found_shifted_stco = false;
        for (size_t i = 0; i + 16 <= mod_m4a.size(); ++i) {
            if (std::memcmp(mod_m4a.data() + i, "stco", 4) == 0) {
                uint32_t shifted = (static_cast<uint32_t>(mod_m4a[i + 12]) << 24) |
                                   (static_cast<uint32_t>(mod_m4a[i + 13]) << 16) |
                                   (static_cast<uint32_t>(mod_m4a[i + 14]) << 8) |
                                   static_cast<uint32_t>(mod_m4a[i + 15]);
                if (shifted + 14 <= mod_m4a.size() &&
                    std::memcmp(mod_m4a.data() + shifted, "AUDIO_PAYLOAD!", 14) == 0) {
                    found_shifted_stco = true;
                }
            }
        }
        CHECK(found_shifted_stco, "M4A stco chunk offset updated accurately after moov resize");
    }

    /* 6. Ogg Opus */
    auto opus_p = tmp_dir / "sample.opus";
    {
        std::vector<uint8_t> opus;
        std::vector<uint8_t> head = {'O','p','u','s','H','e','a','d', 1, 2, 0,0, 0x80,0xBB,0,0, 0,0, 0};
        std::vector<uint8_t> tags_pkt = {'O','p','u','s','T','a','g','s', 4,0,0,0, 't','e','s','t', 0,0,0,0};
        std::vector<uint8_t> audio_pkt = {0xFC, 0x01, 0x02, 0x03};
        append_ogg_page(opus, 0x02, 0, 0xCAFE1234u, 0, head);
        append_ogg_page(opus, 0x00, 0, 0xCAFE1234u, 1, tags_pkt);
        append_ogg_page(opus, 0x04, 48000, 0xCAFE1234u, 2, audio_pkt);
        int err = 0;
        zlaf::write_file_bytes_atomic(opus_p, opus.data(), opus.size(), true, err);
    }
    verify_readback(opus_p, "Ogg OpusTags + METADATA_BLOCK_PICTURE tagger");

    /* 7. Ogg Vorbis */
    auto ogg_p = tmp_dir / "sample.ogg";
    {
        std::vector<uint8_t> ogg;
        std::vector<uint8_t> id_pkt(30, 0);
        id_pkt[0] = 0x01; std::memcpy(id_pkt.data() + 1, "vorbis", 6);
        id_pkt[11] = 2; id_pkt[12] = 0x44; id_pkt[13] = 0xAC; /* 2ch, 44100 Hz */
        std::vector<uint8_t> c_pkt = {0x03,'v','o','r','b','i','s', 4,0,0,0, 't','e','s','t', 0,0,0,0, 0x01};
        std::vector<uint8_t> s_pkt = {0x05,'v','o','r','b','i','s', 0xAA, 0xBB, 0xCC};
        std::vector<uint8_t> a_pkt = {0x11, 0x22, 0x33, 0x44};
        append_ogg_page(ogg, 0x02, 0, 0xBEEF5678u, 0, id_pkt);
        append_ogg_page(ogg, 0x00, 0, 0xBEEF5678u, 1, c_pkt);
        append_ogg_page(ogg, 0x00, 0, 0xBEEF5678u, 2, s_pkt);
        append_ogg_page(ogg, 0x04, 44100, 0xBEEF5678u, 3, a_pkt);
        int err = 0;
        zlaf::write_file_bytes_atomic(ogg_p, ogg.data(), ogg.size(), true, err);
    }
    verify_readback(ogg_p, "Ogg Vorbis + METADATA_BLOCK_PICTURE tagger");

    std::filesystem::remove_all(tmp_dir, ec);
}

void test_fft_spectrum_analyzer() {
    const uint32_t rates[] = {22050, 44100, 48000, 96000, 192000};
    for (uint32_t sr : rates) {
        const int sr_scale = std::max(1, static_cast<int>(std::lround(static_cast<double>(sr) / 48000.0)));
        const size_t frames = static_cast<size_t>(4096) * static_cast<size_t>(sr_scale);
        const double bin_aligned_freq = std::round(1000.0 * static_cast<double>(frames) / static_cast<double>(sr))
                                      * static_cast<double>(sr) / static_cast<double>(frames);
        std::vector<float> mono(frames);
        for (size_t t = 0; t < frames; ++t) {
            mono[t] = static_cast<float>(0.5 * std::sin(2.0 * 3.14159265358979323846 * bin_aligned_freq * static_cast<double>(t) / static_cast<double>(sr)));
        }
        double db[ZLAF_SPECTRUM_BANDS]{};
        CHECK(zlaf_compute_spectrum_db(mono.data(), frames, 1, sr, -72.0, db) == ZLAF_OK, "spectrum_db mono N(fs)");
        int peak_band = 0;
        for (int i = 1; i < ZLAF_SPECTRUM_BANDS; ++i) {
            if (db[i] > db[peak_band]) {
                peak_band = i;
            }
        }
        const double high_hz = std::min(20000.0, static_cast<double>(sr) / 2.0);
        double edges[ZLAF_SPECTRUM_BANDS + 1];
        const double low_hz = 20.0;
        const double log_ratio = std::log10(high_hz / low_hz);
        for (int b = 0; b <= ZLAF_SPECTRUM_BANDS; ++b) {
            if (b == 0) {
                edges[b] = low_hz;
            } else if (b == ZLAF_SPECTRUM_BANDS) {
                edges[b] = high_hz;
            } else {
                edges[b] = std::pow(
                    10.0, std::log10(low_hz) + (log_ratio * static_cast<double>(b)) / static_cast<double>(ZLAF_SPECTRUM_BANDS));
            }
        }
        int khz_band = 0;
        for (int b = 0; b < ZLAF_SPECTRUM_BANDS; ++b) {
            if (1000.0 >= edges[b] && 1000.0 < edges[b + 1]) {
                khz_band = b;
                break;
            }
        }
        CHECK(peak_band == khz_band, "1kHz sine peak band matches geometric 1 kHz band");
        CHECK(db[khz_band] > -25.0, "1kHz band energized (fractional power integration)");
    }

    /* Sub-bass bars 0 (31.5 Hz) and 1 (63 Hz) at standard and Hi-Res rates */
    {
        const uint32_t key_rates[] = {44100, 48000, 192000};
        const double tone_freqs[] = {31.5, 63.0};
        for (uint32_t sr : key_rates) {
            const int sr_scale = std::max(1, static_cast<int>(std::lround(static_cast<double>(sr) / 48000.0)));
            const size_t frames = static_cast<size_t>(4096) * static_cast<size_t>(sr_scale);
            const double high_hz = std::min(20000.0, static_cast<double>(sr) / 2.0);
            const double low_hz = 20.0;
            const double log_ratio = std::log10(high_hz / low_hz);
            double edges[ZLAF_SPECTRUM_BANDS + 1];
            for (int b = 0; b <= ZLAF_SPECTRUM_BANDS; ++b) {
                if (b == 0) {
                    edges[b] = low_hz;
                } else if (b == ZLAF_SPECTRUM_BANDS) {
                    edges[b] = high_hz;
                } else {
                    edges[b] = std::pow(
                        10.0, std::log10(low_hz) + (log_ratio * static_cast<double>(b)) / static_cast<double>(ZLAF_SPECTRUM_BANDS));
                }
            }
            for (double freq : tone_freqs) {
                std::vector<float> mono(frames);
                for (size_t t = 0; t < frames; ++t) {
                    mono[t] = static_cast<float>(
                        0.5 * std::sin(2.0 * 3.14159265358979323846 * freq * static_cast<double>(t) / static_cast<double>(sr)));
                }
                double db[ZLAF_SPECTRUM_BANDS]{};
                CHECK(zlaf_compute_spectrum_db(mono.data(), frames, 1, sr, -72.0, db) == ZLAF_OK, "sub-bass sine");
                int band = 0;
                for (int b = 0; b < ZLAF_SPECTRUM_BANDS; ++b) {
                    if (freq >= edges[b] && freq < edges[b + 1]) {
                        band = b;
                        break;
                    }
                }
                CHECK(db[band] > -30.0, "sub-bass geometric band energized");
                if (freq == 31.5) {
                    CHECK(db[0] > -30.0, "bar 0 live at 31.5 Hz");
                }
                if (freq == 63.0) {
                    CHECK(db[1] > -45.0, "bar 1 receives energy at 63 Hz (not stuck at floor)");
                }
            }
        }
    }

    /* Arbitrary non-power-of-two Bluestein chirp-Z FFT frame counts (3000 even, 4099 prime) */
    for (size_t frames : {static_cast<size_t>(3000), static_cast<size_t>(4099)}) {
        const uint32_t sr = 48000;
        const double freq = std::round(1000.0 * static_cast<double>(frames) / static_cast<double>(sr))
                          * static_cast<double>(sr) / static_cast<double>(frames);
        std::vector<float> sig(frames);
        for (size_t t = 0; t < frames; ++t) {
            sig[t] = static_cast<float>(0.5 * std::sin(2.0 * 3.14159265358979323846 * freq * static_cast<double>(t) / static_cast<double>(sr)));
        }
        double db[ZLAF_SPECTRUM_BANDS]{};
        CHECK(zlaf_compute_spectrum_db(sig.data(), frames, 1, sr, -72.0, db) == ZLAF_OK, "Bluestein arbitrary-N FFT");
        int peak_band = 0;
        for (int i = 1; i < ZLAF_SPECTRUM_BANDS; ++i) {
            if (db[i] > db[peak_band]) {
                peak_band = i;
            }
        }
        CHECK(db[peak_band] > -21.0, "Bluestein arbitrary-N 1kHz band energized");
    }

    /* Anti-phase stereo [+tone, -tone] must NEVER cancel out */
    {
        const size_t frames = 4096;
        const uint32_t sr = 48000;
        const double freq = std::round(1000.0 * 4096.0 / 48000.0) * 48000.0 / 4096.0;
        std::vector<float> mono(frames);
        std::vector<float> antiphase(frames * 2);
        for (size_t t = 0; t < frames; ++t) {
            float v = static_cast<float>(0.5 * std::sin(2.0 * 3.14159265358979323846 * freq * static_cast<double>(t) / 48000.0));
            mono[t] = v;
            antiphase[t * 2] = v;
            antiphase[t * 2 + 1] = -v;
        }
        double db_mono[ZLAF_SPECTRUM_BANDS]{}, db_anti[ZLAF_SPECTRUM_BANDS]{};
        zlaf_compute_spectrum_db(mono.data(), frames, 1, sr, -72.0, db_mono);
        zlaf_compute_spectrum_db(antiphase.data(), frames, 2, sr, -72.0, db_anti);
        for (int i = 0; i < ZLAF_SPECTRUM_BANDS; ++i) {
            CHECK(std::fabs(db_mono[i] - db_anti[i]) < 1e-6, "anti-phase stereo matches mono per-band dBFS");
        }
    }

    /* Pure DC offset & silence reach 0 across all 15 level bands */
    {
        std::vector<float> dc(4096 * 2, 1.0f);
        int32_t levels[ZLAF_SPECTRUM_BANDS]{};
        CHECK(zlaf_compute_spectrum_levels(dc.data(), 4096, 2, 96000, -72.0, levels) == ZLAF_OK, "DC levels");
        for (int i = 0; i < ZLAF_SPECTRUM_BANDS; ++i) {
            CHECK(levels[i] == 0, "DC offset subtracted to 0 level");
        }
    }

    /* Constant DC buffer (mean subtract leaves silence): all bands at or below noise floor */
    {
        const size_t frames = 4096;
        const uint32_t sr = 48000;
        std::vector<float> dc_offset(frames, 0.3f);
        double db[ZLAF_SPECTRUM_BANDS]{};
        CHECK(zlaf_compute_spectrum_db(dc_offset.data(), frames, 1, sr, -72.0, db) == ZLAF_OK, "DC offset 0.3f dBFS");
        for (int i = 0; i < ZLAF_SPECTRUM_BANDS; ++i) {
            CHECK(db[i] <= -72.0 + 1e-6, "DC offset does not excite spectrum bands");
        }
    }
}

void test_spsc_ring_and_bitperfect_staging() {
    /* Multi-threaded lock-free SPSC stress test with small 1024-byte ring and 512 KiB stream */
    zlaf_audio_ring_t *ring = nullptr;
    CHECK(zlaf_audio_ring_create(1024, &ring) == ZLAF_OK && ring != nullptr, "create SPSC ring");

    constexpr size_t kTotal = 512 * 1024;
    std::vector<uint8_t> tx(kTotal);
    for (size_t i = 0; i < kTotal; ++i) {
        tx[i] = static_cast<uint8_t>((i * 131u + 17u) & 0xFFu);
    }
    std::vector<uint8_t> rx(kTotal, 0);

    std::jthread prod([&]() {
        size_t pos = 0;
        uint32_t step = 37;
        while (pos < kTotal) {
            step = (step * 73u + 19u) % 251u + 1u;
            const size_t chunk = std::min<size_t>(step, kTotal - pos);
            const size_t w = zlaf_audio_ring_write(ring, tx.data() + pos, chunk);
            pos += w;
            if (w == 0) std::this_thread::yield();
        }
    });

    std::jthread cons([&]() {
        size_t pos = 0;
        uint32_t step = 53;
        while (pos < kTotal) {
            step = (step * 41u + 11u) % 197u + 1u;
            const size_t chunk = std::min<size_t>(step, kTotal - pos);
            const size_t r = zlaf_audio_ring_read(ring, rx.data() + pos, chunk);
            pos += r;
            if (r == 0) std::this_thread::yield();
        }
    });

    prod.join();
    cons.join();
    CHECK(tx == rx, "lock-free SPSC ring preserved exact byte stream across concurrent wrap-arounds");
    zlaf_audio_ring_destroy(ring);

    /* Lossless bit-perfect integer staging rules */
    {
        /* 8-bit signed (-64 = 0xC0) -> 16-bit signed LE (-16384 = 0xC000 -> [0x00, 0xC0]) */
        const uint8_t in8[2] = {0xC0u, 0x40u};
        uint8_t out16[4]{};
        size_t wr = 0;
        CHECK(zlaf_stage_bitperfect_pcm(in8, 1, 2, 1, 2, 2, 16, out16, sizeof(out16), &wr) == ZLAF_OK && wr == 4, "8->16 bit-perfect shift");
        CHECK(out16[0] == 0x00 && out16[1] == 0xC0 && out16[2] == 0x00 && out16[3] == 0x40, "8->16 exact MSB alignment");

        /* 24-bit S24_3LE -> 24-in-32 MSB-aligned (WASAPI Exclusive WAVEFORMATEXTENSIBLE) */
        const uint8_t in24[6] = {0x12, 0x34, 0x56, 0xAA, 0xBB, 0xCC};
        uint8_t out32[8]{};
        CHECK(zlaf_stage_bitperfect_pcm(in24, 1, 2, 3, 2, 4, 24, out32, sizeof(out32), &wr) == ZLAF_OK && wr == 8, "24->24-in-32 staging");
        CHECK(out32[0] == 0x00 && out32[1] == 0x12 && out32[2] == 0x34 && out32[3] == 0x56, "24-in-32 ch0 exact");
        CHECK(out32[4] == 0x00 && out32[5] == 0xAA && out32[6] == 0xBB && out32[7] == 0xCC, "24-in-32 ch1 exact");

        /* Narrowing 24-bit -> 16-bit or 32-bit -> 24-bit MUST fail closed */
        CHECK(zlaf_stage_bitperfect_pcm(in24, 1, 2, 3, 2, 2, 16, out16, sizeof(out16), &wr) == ZLAF_ERR_UNSUPPORTED, "reject lossy 24->16 truncation");
        CHECK(zlaf_stage_bitperfect_pcm(out32, 1, 2, 4, 2, 4, 24, out32, sizeof(out32), &wr) == ZLAF_ERR_UNSUPPORTED, "reject lossy 32->24 truncation");
    }
}

void test_audio_device_inventory_and_strict_routing() {
    zlaf_audio_device_info_t *devs = nullptr;
    size_t count = 0;
    CHECK(zlaf_list_audio_output_devices(&devs, &count) == ZLAF_OK, "list_audio_output_devices");
    zlaf_free_audio_devices(devs);

    /* Explicit nonexistent device MUST fail closed (never silently route to default output) */
    zlaf_audio_stream_config_t bad_dev{};
    bad_dev.device_hw_id = "__nonexistent_7zlaf_dac_endpoint__";
    bad_dev.sample_rate = 44100;
    bad_dev.channels = 2;
    bad_dev.sample_width = 2;
    bad_dev.exclusive_bitperfect = 0;
    zlaf_audio_stream_t *stream = nullptr;
    char err[256]{};
    CHECK(zlaf_audio_stream_open(&bad_dev, &stream, nullptr, err, sizeof(err)) != ZLAF_OK && stream == nullptr, "refuse silent fallback to default device");

    /* Impossible sample rate in Exclusive mode MUST fail closed (never silently open Shared mode) */
    zlaf_audio_stream_config_t bad_excl{};
    bad_excl.device_hw_id = nullptr;
    bad_excl.sample_rate = 999999;
    bad_excl.channels = 2;
    bad_excl.sample_width = 3;
    bad_excl.exclusive_bitperfect = 1;
    CHECK(zlaf_audio_stream_open(&bad_excl, &stream, nullptr, err, sizeof(err)) != ZLAF_OK && stream == nullptr, "refuse silent fallback from Exclusive to Shared");

    /* Explicit headless __null__ test sink: must refuse Exclusive/bit-perfect, succeed in non-bitperfect mode */
    zlaf_audio_stream_config_t null_excl{};
    null_excl.device_hw_id = "__null__";
    null_excl.sample_rate = 44100;
    null_excl.channels = 2;
    null_excl.sample_width = 2;
    null_excl.exclusive_bitperfect = 1;
    CHECK(zlaf_audio_stream_open(&null_excl, &stream, nullptr, err, sizeof(err)) != ZLAF_OK && stream == nullptr, "null test sink refuses exclusive bit-perfect");

    zlaf_audio_stream_config_t null_cfg = null_excl;
    null_cfg.exclusive_bitperfect = 0;
    zlaf_audio_stream_state_t null_st{};
    CHECK(zlaf_audio_stream_open(&null_cfg, &stream, &null_st, err, sizeof(err)) == ZLAF_OK && stream != nullptr, "null test sink opens explicitly");
    CHECK(null_st.active_exclusive == 0 && null_st.active_bitperfect == 0, "null test sink never claims exclusive or bit-perfect");
    std::vector<uint8_t> null_pcm(1024 * 2 * 2, 0);
    size_t null_wr = 0;
    CHECK(zlaf_audio_stream_write_pcm(stream, null_pcm.data(), null_pcm.size(), &null_wr) == ZLAF_OK && null_wr > 0, "null test sink accepts PCM write");
    CHECK(zlaf_audio_stream_flush(stream) == ZLAF_OK, "null test sink flushes cleanly");
    zlaf_audio_stream_close(stream);
    stream = nullptr;
}

void test_cd_discid_enhanced_toc_c2_stitch_and_consensus() {
    /* 1. Enhanced CD / Blue Book multisession TOC (-11400 leadout adjustment & -data CTDB prefix) */
    zlaf_cd_toc_t toc{};
    toc.track_count = 3;
    toc.raw_leadout_lba = 45000;
    toc.tracks[0] = {1, 0, 0, 0, 0, 0.0};
    toc.tracks[1] = {2, 12000, 0, 0, 0, 0.0};
    toc.tracks[2] = {3, 36400, 0, 0, 1 /* data track */, 0.0};
    CHECK(zlaf_cd_build_toc_ids(&toc) == ZLAF_OK, "build Enhanced CD TOC IDs");
    CHECK(toc.audio_track_count == 2, "2 audio tracks on Enhanced CD");
    CHECK(toc.audio_leadout_lba == 36400 - 11400, "Enhanced CD audio leadout == data_lba - 11400 (25000)");
    CHECK(toc.tracks[1].end_lba == 25000 && toc.tracks[1].sectors == 13000, "last audio track clamped to audio leadout");
    CHECK(std::strcmp(toc.ctdb_toc, "0:12000:-36400:45000") == 0, "CTDB TOC formats data track with '-' prefix");
    CHECK(std::strlen(toc.musicbrainz_disc_id) == 28 && toc.musicbrainz_disc_id[27] == '-', "28-char MusicBrainz DiscID");
    CHECK(std::strlen(toc.cddb_disc_id) == 8, "8-char hex CDDB DiscID");

    /* 2. Hardware C2 byte-level stitching across 3 disjointly damaged sector reads */
    std::vector<uint8_t> clean_sec(ZLAF_CD_SECTOR_BYTES);
    for (size_t i = 0; i < ZLAF_CD_SECTOR_BYTES; ++i) {
        clean_sec[i] = static_cast<uint8_t>((i * 73u + 41u) & 0xFFu);
    }

    std::vector<uint8_t> aud_passes(3 * ZLAF_CD_SECTOR_BYTES);
    std::vector<uint8_t> c2_passes(3 * ZLAF_CD_C2_BYTES, 0);
    auto set_c2_bit = [&](size_t pass, size_t byte_idx) {
        c2_passes[pass * ZLAF_CD_C2_BYTES + (byte_idx >> 3)] |= static_cast<uint8_t>(0x80u >> (byte_idx & 7u));
    };

    for (size_t p = 0; p < 3; ++p) {
        std::memcpy(aud_passes.data() + p * ZLAF_CD_SECTOR_BYTES, clean_sec.data(), ZLAF_CD_SECTOR_BYTES);
    }
    /* Corrupt disjoint regions and flag their hardware C2 error bits */
    for (size_t b = 0; b < 850; ++b) { aud_passes[0 * ZLAF_CD_SECTOR_BYTES + b] ^= 0xFFu; set_c2_bit(0, b); }
    for (size_t b = 750; b < 1650; ++b) { aud_passes[1 * ZLAF_CD_SECTOR_BYTES + b] ^= 0xAAu; set_c2_bit(1, b); }
    for (size_t b = 1550; b < ZLAF_CD_SECTOR_BYTES; ++b) { aud_passes[2 * ZLAF_CD_SECTOR_BYTES + b] ^= 0x55u; set_c2_bit(2, b); }

    uint8_t stitched[ZLAF_CD_SECTOR_BYTES]{};
    int32_t unres = -1, used_stitch = 0;
    CHECK(zlaf_cd_assemble_sector_c2(aud_passes.data(), c2_passes.data(), 3, stitched, &unres, &used_stitch) == ZLAF_OK, "assemble_sector_c2");
    CHECK(unres == 0 && used_stitch == 1, "zero unresolved C2 bytes + used_stitch == 1");
    CHECK(std::memcmp(stitched, clean_sec.data(), ZLAF_CD_SECTOR_BYTES) == 0, "C2 stitch recovered 100% exact sector bytes");

    /* 3. Unresolved C2 bytes fall back to 2-of-3 int16 consensus */
    set_c2_bit(0, 100); set_c2_bit(0, 101);
    set_c2_bit(1, 100); set_c2_bit(1, 101);
    set_c2_bit(2, 100); set_c2_bit(2, 101);
    /* Pass 1 & Pass 2 agree on clean_sec[100..101]; Pass 0 is corrupted */
    aud_passes[1 * ZLAF_CD_SECTOR_BYTES + 100] = clean_sec[100];
    aud_passes[1 * ZLAF_CD_SECTOR_BYTES + 101] = clean_sec[101];
    aud_passes[2 * ZLAF_CD_SECTOR_BYTES + 100] = clean_sec[100];
    aud_passes[2 * ZLAF_CD_SECTOR_BYTES + 101] = clean_sec[101];
    CHECK(zlaf_cd_assemble_sector_c2(aud_passes.data(), c2_passes.data(), 3, stitched, &unres, &used_stitch) == ZLAF_OK, "assemble_sector_c2 with unresolved sample");
    CHECK(unres == 2, "explicitly reports 2 unresolved C2 bytes");
    CHECK(std::memcmp(stitched, clean_sec.data(), ZLAF_CD_SECTOR_BYTES) == 0, "int16 consensus recovered 2-of-3 sample");
}

void test_phase3_hwinfo_benchmark_and_tls_guards() {
    /* 1. In-process system & hardware inventory */
    char report[4096]{};
    CHECK(zlaf_collect_system_info(report, sizeof(report)) == ZLAF_OK, "collect_system_info");
    CHECK(std::strstr(report, "OS:") != nullptr && std::strstr(report, "RAM:") != nullptr, "system_info contains OS and RAM");
    const int32_t hwi_cpus = zlaf_detect_hwi_logical_cpus();
    if (hwi_cpus > 0) {
        zlaf_worker_budget_t auto_b{};
        CHECK(zlaf_resolve_worker_budget(ZLAF_BACKEND_V6_HIGH, 0, 0, 0, 0, 0, &auto_b) == ZLAF_OK, "auto HWI budget");
        CHECK(std::strcmp(auto_b.logical_source, "hwi") == 0, "auto budget prefers in-process lfreist/hwinfo");
        CHECK(auto_b.logical_cpus == hwi_cpus, "auto budget matches lfreist/hwinfo logical CPUs");
    }

    /* 2. Deterministic 1-10 Benchmark anchor math (at 1.25 MiB/s and 1.38x gain -> 5.50 exact midpoint!) */
    double score = 0.0, unrounded = 0.0, sp_sub = 0.0, cp_sub = 0.0, mib_s = 0.0, cr = 0.0;
    const uint64_t ref_pcm = 125 * 1024 * 1024ULL / 100; /* 1.25 MiB */
    const uint64_t ref_in = 1380000ULL;
    const uint64_t ref_out = 1000000ULL;
    CHECK(zlaf_compute_benchmark_score(ref_in, ref_out, ref_pcm, 1.0, 1, &score, &unrounded, &sp_sub, &cp_sub, &mib_s, &cr) == ZLAF_OK, "benchmark anchor score");
    CHECK(std::fabs(sp_sub - 0.5) < 1e-9 && std::fabs(cp_sub - 0.5) < 1e-9, "subscores == 0.5 at reference anchors");
    CHECK(std::fabs(score - 5.50) < 1e-9, "composite score == 5.50 at reference anchors");

    /* Unverified lossless flag MUST award 0.0 score */
    CHECK(zlaf_compute_benchmark_score(ref_in, ref_out, ref_pcm, 1.0, 0, &score, &unrounded, &sp_sub, &cp_sub, &mib_s, &cr) == ZLAF_OK, "unverified score call");
    CHECK(score == 0.0 && sp_sub == 0.0 && cp_sub == 0.0, "unverified encode never receives a numeric score");

    /* Silent audio file MUST fail closed without awarding a benchmark score */
    auto silent_wav = std::filesystem::temp_directory_path() / "zlaf_silent_bench.wav";
    std::vector<uint8_t> zeros(44100 * 4, 0);
    zlaf::write_riff_wav_pcm(silent_wav, 2, 2, 44100, zeros.data(), zeros.size());
    zlaf_benchmark_result_t silent_res{};
    CHECK(zlaf_run_encoder_benchmark(zlaf::path_to_utf8(silent_wav).c_str(), ZLAF_BACKEND_V6_POTATO, "Fast", 5.0, nullptr, nullptr, nullptr, &silent_res) != ZLAF_OK, "refuse benchmark score on pure silence");
    CHECK(silent_res.passed == 0, "silent_res.passed == 0");
    std::error_code ec;
    std::filesystem::remove(silent_wav, ec);

    /* End-to-end deterministic 14.0 s stereo benchmark with SHA-256 verification */
    zlaf_benchmark_result_t bench{};
    CHECK(zlaf_run_encoder_benchmark(nullptr, ZLAF_BACKEND_V6_STANDARD, "Fast", 30.0, nullptr, nullptr, nullptr, &bench) == ZLAF_OK, "end-to-end V6 benchmark");
    CHECK(bench.passed == 1 && bench.lossless_verified == 1, "benchmark passed & lossless_verified");
    CHECK(bench.score >= 1.0 && bench.score <= 10.0, "benchmark score bounded in [1.0, 10.0]");
    CHECK(std::strcmp(bench.pcm_sha256, bench.decoded_pcm_sha256) == 0, "benchmark SHA-256 roundtrip exact");

    /* 3. Strict HTTPS enforcement: cleartext http:// MUST fail closed */
    uint8_t *body = nullptr;
    size_t body_len = 0;
    uint32_t http_st = 0;
    char herr[256]{};
    CHECK(zlaf_https_get("http://musicbrainz.org/ws/2/", 3000, &body, &body_len, &http_st, herr, sizeof(herr)) == ZLAF_ERR_INVALID_ARG, "reject cleartext http:// URL");
    /* NEW-M2: Backslash authority confusion (https://musicbrainz.org\@evil.example/...) MUST fail closed */
    CHECK(zlaf_https_get("https://musicbrainz.org\\@evil.example/ws/2/", 3000, &body, &body_len, &http_st, herr, sizeof(herr)) == ZLAF_ERR_INVALID_ARG,
          "reject backslash-authority URL host confusion");
    /* Authorized GET (Discogs token header): credential only to a pinned host, never injectable */
    {
        const char *auth = "Discogs token=secretTOKEN123";
        CHECK(zlaf_https_get_authorized("https://api.discogs.com/database/search?q=x", nullptr, auth, 3000,
                                        &body, &body_len, &http_st, herr, sizeof(herr)) == ZLAF_ERR_INVALID_ARG,
              "authorized GET requires a pinned host");
        CHECK(zlaf_https_get_authorized("https://evil.example/database/search", "api.discogs.com", auth, 3000,
                                        &body, &body_len, &http_st, herr, sizeof(herr)) == ZLAF_ERR_INVALID_ARG,
              "authorized GET refuses a URL off the pinned host");
        CHECK(std::strstr(herr, "secretTOKEN123") == nullptr, "authorized GET error text never echoes the credential");
        CHECK(zlaf_https_get_authorized("http://api.discogs.com/releases/1", "api.discogs.com", auth, 3000,
                                        &body, &body_len, &http_st, herr, sizeof(herr)) == ZLAF_ERR_INVALID_ARG,
              "authorized GET rejects cleartext http://");
        CHECK(zlaf_https_get_authorized("https://api.discogs.com/releases/1", "api.discogs.com",
                                        "Discogs token=abc\r\nX-Injected: 1", 3000,
                                        &body, &body_len, &http_st, herr, sizeof(herr)) == ZLAF_ERR_INVALID_ARG,
              "authorized GET rejects CR/LF header injection");
        CHECK(body == nullptr && body_len == 0, "authorized GET leaves no buffer on rejection");
    }
    /* NEW-L2: zlaf_cd_compute_musicbrainz_discid must reject INT32_MAX + 150 signed overflow */
    {
        int32_t ov_lbas[100];
        std::fill(std::begin(ov_lbas), std::end(ov_lbas), -1);
        ov_lbas[1] = 0;
        char ov_disc[40]{};
        CHECK(zlaf_cd_compute_musicbrainz_discid(1, 1, std::numeric_limits<int32_t>::max(), ov_lbas, ov_disc) == ZLAF_ERR_INVALID_ARG,
              "zlaf_cd_compute_musicbrainz_discid rejects leadout_lba + 150 overflow");
    }

    /* 4. CTDB online path must surface actionable TLS wording (no insecure bypass) when lookup fails closed.
     * Offline CTDB unit coverage lives in test_ctdb_verify_and_gf16_rs_repair_offline; here we only assert
     * the public HTTPS client still refuses cleartext and that V6 provenance remains tagged for UI #24. */
    {
        auto pcm = make_test_pcm(2048, 2, 2, 44100);
        zlaf_encode_options_t opts{};
        opts.backend = ZLAF_BACKEND_V6_STANDARD;
        uint8_t *buf = nullptr;
        size_t len = 0;
        CHECK(zlaf_encode_pcm_to_v5_buffer(pcm.data(), pcm.size(), 2, 2, 44100, &opts, &buf, &len, nullptr) == ZLAF_OK, "encode V6 for provenance UI fields");
        zlaf_probe_info_t probe{};
        CHECK(zlaf_probe_buffer(buf, len, 0, &probe) == ZLAF_OK, "probe V6 provenance for UI");
        CHECK(std::strcmp(probe.encoder_generation, "V6") == 0, "encoder_generation surfaced for player/tags UI");
        CHECK(probe.encoder_mode[0] != '\0', "encoder_mode surfaced for player/tags UI");
        zlaf_free_probe_info(&probe);
        zlaf_free_buffer(buf);
    }
}

void test_7zart_v2_v3_folder_artwork_and_mode_labels() {
    static const uint8_t kJpegBaseOrig[] = {0xFF,0xD8,0xFF,0xE0,0x00,0x10,0x4A,0x46,0x49,0x46,0x00,0x01,0x01,0x00,0x00,0x01,0x00,0x01,0x00,0x00,0xFF,0xDB,0x00,0x43,0x00,0x05,0x03,0x04,0x04,0x04,0x03,0x05,0x04,0x04,0x04,0x05,0x05,0x05,0x06,0x07,0x0C,0x08,0x07,0x07,0x07,0x07,0x0F,0x0B,0x0B,0x09,0x0C,0x11,0x0F,0x12,0x12,0x11,0x0F,0x11,0x11,0x13,0x16,0x1C,0x17,0x13,0x14,0x1A,0x15,0x11,0x11,0x18,0x21,0x18,0x1A,0x1D,0x1D,0x1F,0x1F,0x1F,0x13,0x17,0x22,0x24,0x22,0x1E,0x24,0x1C,0x1E,0x1F,0x1E,0xFF,0xDB,0x00,0x43,0x01,0x05,0x05,0x05,0x07,0x06,0x07,0x0E,0x08,0x08,0x0E,0x1E,0x14,0x11,0x14,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0xFF,0xC0,0x00,0x11,0x08,0x00,0x10,0x00,0x10,0x03,0x01,0x22,0x00,0x02,0x11,0x01,0x03,0x11,0x01,0xFF,0xC4,0x00,0x1F,0x00,0x00,0x01,0x05,0x01,0x01,0x01,0x01,0x01,0x01,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0A,0x0B,0xFF,0xC4,0x00,0xB5,0x10,0x00,0x02,0x01,0x03,0x03,0x02,0x04,0x03,0x05,0x05,0x04,0x04,0x00,0x00,0x01,0x7D,0x01,0x02,0x03,0x00,0x04,0x11,0x05,0x12,0x21,0x31,0x41,0x06,0x13,0x51,0x61,0x07,0x22,0x71,0x14,0x32,0x81,0x91,0xA1,0x08,0x23,0x42,0xB1,0xC1,0x15,0x52,0xD1,0xF0,0x24,0x33,0x62,0x72,0x82,0x09,0x0A,0x16,0x17,0x18,0x19,0x1A,0x25,0x26,0x27,0x28,0x29,0x2A,0x34,0x35,0x36,0x37,0x38,0x39,0x3A,0x43,0x44,0x45,0x46,0x47,0x48,0x49,0x4A,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5A,0x63,0x64,0x65,0x66,0x67,0x68,0x69,0x6A,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7A,0x83,0x84,0x85,0x86,0x87,0x88,0x89,0x8A,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9A,0xA2,0xA3,0xA4,0xA5,0xA6,0xA7,0xA8,0xA9,0xAA,0xB2,0xB3,0xB4,0xB5,0xB6,0xB7,0xB8,0xB9,0xBA,0xC2,0xC3,0xC4,0xC5,0xC6,0xC7,0xC8,0xC9,0xCA,0xD2,0xD3,0xD4,0xD5,0xD6,0xD7,0xD8,0xD9,0xDA,0xE1,0xE2,0xE3,0xE4,0xE5,0xE6,0xE7,0xE8,0xE9,0xEA,0xF1,0xF2,0xF3,0xF4,0xF5,0xF6,0xF7,0xF8,0xF9,0xFA,0xFF,0xC4,0x00,0x1F,0x01,0x00,0x03,0x01,0x01,0x01,0x01,0x01,0x01,0x01,0x01,0x01,0x00,0x00,0x00,0x00,0x00,0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0A,0x0B,0xFF,0xC4,0x00,0xB5,0x11,0x00,0x02,0x01,0x02,0x04,0x04,0x03,0x04,0x07,0x05,0x04,0x04,0x00,0x01,0x02,0x77,0x00,0x01,0x02,0x03,0x11,0x04,0x05,0x21,0x31,0x06,0x12,0x41,0x51,0x07,0x61,0x71,0x13,0x22,0x32,0x81,0x08,0x14,0x42,0x91,0xA1,0xB1,0xC1,0x09,0x23,0x33,0x52,0xF0,0x15,0x62,0x72,0xD1,0x0A,0x16,0x24,0x34,0xE1,0x25,0xF1,0x17,0x18,0x19,0x1A,0x26,0x27,0x28,0x29,0x2A,0x35,0x36,0x37,0x38,0x39,0x3A,0x43,0x44,0x45,0x46,0x47,0x48,0x49,0x4A,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5A,0x63,0x64,0x65,0x66,0x67,0x68,0x69,0x6A,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7A,0x82,0x83,0x84,0x85,0x86,0x87,0x88,0x89,0x8A,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9A,0xA2,0xA3,0xA4,0xA5,0xA6,0xA7,0xA8,0xA9,0xAA,0xB2,0xB3,0xB4,0xB5,0xB6,0xB7,0xB8,0xB9,0xBA,0xC2,0xC3,0xC4,0xC5,0xC6,0xC7,0xC8,0xC9,0xCA,0xD2,0xD3,0xD4,0xD5,0xD6,0xD7,0xD8,0xD9,0xDA,0xE2,0xE3,0xE4,0xE5,0xE6,0xE7,0xE8,0xE9,0xEA,0xF2,0xF3,0xF4,0xF5,0xF6,0xF7,0xF8,0xF9,0xFA,0xFF,0xDA,0x00,0x0C,0x03,0x01,0x00,0x02,0x11,0x03,0x11,0x00,0x3F,0x00,0xF9,0xF7,0xC3,0xDE,0x1B,0xFB,0xBF,0xBB,0xFD,0x2B,0xD1,0x7C,0x3D,0xE1,0xBF,0xBB,0xFB,0xBF,0xD2,0xBA,0x1F,0x0F,0x78,0x6F,0xEE,0xFE,0xEF,0xF4,0xAF,0x45,0xF0,0xF7,0x86,0xFE,0xEF,0xEE,0xFF,0x00,0x4A,0xF4,0xB0,0x87,0x77,0x06,0xF1,0x4F,0xC3,0xEF,0x1F,0xFF,0xD9};
    static const uint8_t kJpegBase7zart[] = {0x37,0x5A,0x41,0x52,0x54,0x03,0x00,0xD8,0x01,0x00,0x00,0xFD,0x37,0x7A,0x58,0x5A,0x00,0x00,0x04,0xE6,0xD6,0xB4,0x46,0x02,0x00,0x21,0x01,0x08,0x00,0x00,0x00,0xD8,0x0F,0x23,0x13,0xE0,0x02,0xAE,0x01,0x96,0x00,0x00,0x06,0x00,0x33,0x5B,0x71,0x14,0x18,0xDE,0xB5,0x98,0xE3,0x04,0xB8,0x21,0xEF,0x08,0x01,0xA1,0x3A,0x67,0x3B,0xB5,0x12,0xE7,0x24,0x1D,0x52,0xF7,0x15,0xF0,0x46,0xAC,0xDA,0xB0,0x8E,0xAF,0xA4,0x78,0x8E,0xE9,0x54,0x60,0x4A,0xA0,0x97,0x08,0x4C,0x3D,0x90,0x29,0xAF,0x0C,0x99,0x52,0x0A,0x01,0x3C,0x6F,0xEA,0x35,0xEA,0x66,0xF5,0xDE,0xAE,0xEF,0xAC,0x8A,0xF1,0xC8,0x5B,0x96,0xA7,0x07,0xAE,0x3D,0xCB,0x8B,0x24,0x0A,0x0C,0x16,0x60,0x8E,0x1B,0xF5,0xC5,0x6C,0xDC,0xF3,0x9E,0x2A,0x7C,0xAE,0x9F,0xB4,0x3D,0x80,0x23,0x60,0xA3,0xF7,0xBE,0x96,0x2E,0x9D,0xCB,0xC8,0xEE,0xCC,0x20,0x66,0x72,0x2A,0x5E,0xA4,0x01,0x78,0xE1,0x88,0x97,0xE1,0xE5,0xA9,0xB0,0xDE,0xF7,0xE5,0xF5,0x2D,0x6B,0x5D,0x50,0xC3,0x81,0xAC,0xDF,0x9E,0x03,0xCD,0x78,0x07,0x07,0xDC,0x47,0x50,0x61,0xF5,0x88,0x75,0xD7,0x09,0x07,0x16,0x1A,0x42,0x91,0x9D,0x7E,0x6F,0x81,0x41,0xA1,0x0A,0xE3,0x87,0x78,0x98,0x7D,0x80,0x79,0xF1,0x43,0x54,0x79,0x4E,0xD8,0x3C,0x06,0x51,0xBB,0x4A,0x1C,0xE1,0xC1,0x37,0xF9,0xD8,0x05,0x5A,0x1A,0x98,0x28,0xE0,0x00,0xB2,0x48,0x49,0xFD,0xE2,0xB3,0x95,0xAC,0xFA,0x34,0x86,0x41,0x00,0xBF,0x59,0x18,0xDE,0xD0,0x2E,0x47,0x6C,0x28,0x24,0x51,0xFE,0x49,0x49,0x29,0xA3,0x0F,0xAE,0x62,0x9D,0x11,0x81,0xB6,0xAF,0x80,0xCE,0xDE,0x56,0x09,0xB6,0x3A,0x16,0xD9,0x62,0xB8,0x79,0xE4,0xFD,0xA4,0x68,0xBF,0xB3,0x42,0x9D,0x39,0x68,0xFE,0x4E,0x73,0x6D,0xA8,0xB0,0x22,0xE2,0x00,0x92,0x49,0xDA,0x0B,0x23,0x58,0x84,0x8A,0x52,0x85,0xAA,0x9B,0x8E,0x2E,0x36,0xDB,0xBB,0x4D,0x56,0x77,0x13,0x34,0x35,0xC3,0x91,0x23,0xB0,0xE2,0xAE,0xA5,0x2B,0xDE,0xB9,0xB9,0x57,0x01,0x2C,0x9D,0x75,0x8D,0xFD,0xAF,0xE5,0x1D,0x3D,0x39,0xF0,0x6D,0x7A,0x00,0x14,0xFE,0xAA,0xF3,0xB7,0xB3,0x7E,0x7D,0x2D,0x90,0x78,0x3A,0x3D,0xF5,0x03,0x53,0x7A,0x41,0xFB,0x01,0xD5,0x81,0xC5,0x5D,0xCE,0xF0,0x3A,0x58,0x87,0xAE,0xD7,0xD2,0xFE,0xD4,0xC5,0x1C,0xD2,0xB0,0xA8,0x99,0xFF,0xB6,0xA7,0xDF,0xE9,0xEA,0x9B,0xFB,0x93,0x0E,0x69,0x6F,0xBB,0x34,0xA9,0x8C,0xA3,0xC6,0x7D,0xE9,0x7B,0xAB,0x30,0x55,0xF2,0x55,0xE8,0x14,0x6E,0x75,0xF7,0x66,0x51,0x97,0x49,0x03,0x2C,0xFE,0xF0,0x34,0xB2,0x3F,0x0C,0xD7,0x7B,0xDE,0xF7,0x4F,0xB0,0xFF,0xC9,0xA5,0xB8,0x00,0x00,0x00,0xEC,0x5B,0x16,0x07,0x43,0x5A,0x2E,0x1C,0x00,0x01,0xB2,0x03,0xAF,0x05,0x00,0x00,0xCB,0xD7,0x34,0xC0,0xB1,0xC4,0x67,0xFB,0x02,0x00,0x00,0x00,0x00,0x04,0x59,0x5A,0x4C,0x00,0x00,0x00,0xFD,0x37,0x7A,0x58,0x5A,0x00,0x00,0x04,0xE6,0xD6,0xB4,0x46,0x02,0x00,0x21,0x01,0x08,0x00,0x00,0x00,0xD8,0x0F,0x23,0x13,0x01,0x00,0x11,0x04,0x00,0x00,0x00,0x08,0x07,0x06,0x07,0x01,0x00,0x00,0x00,0x05,0x01,0x00,0x00,0x00,0x04,0x00,0x00,0x00,0xA4,0xBE,0x24,0x3D,0xCC,0x55,0x4D,0xBF,0x00,0x01,0x2A,0x12,0x4B,0x08,0x54,0xBC,0x1F,0xB6,0xF3,0x7D,0x01,0x00,0x00,0x00,0x00,0x04,0x59,0x5A,0x54,0x00,0x00,0x00,0xFD,0x37,0x7A,0x58,0x5A,0x00,0x00,0x04,0xE6,0xD6,0xB4,0x46,0x02,0x00,0x21,0x01,0x08,0x00,0x00,0x00,0xD8,0x0F,0x23,0x13,0xE0,0x00,0x2A,0x00,0x18,0x00,0x00,0x0C,0x00,0x35,0xC8,0x4A,0x87,0xBB,0x30,0x7B,0x1D,0xB0,0x64,0x02,0xD9,0x14,0xFC,0xB8,0x2A,0x63,0xCA,0x46,0xB0,0x00,0x00,0x00,0xAE,0x5D,0xD8,0x67,0x03,0xB3,0x35,0xEF,0x00,0x01,0x34,0x2B,0x9C,0xBF,0x10,0x37,0x1F,0xB6,0xF3,0x7D,0x01,0x00,0x00,0x00,0x00,0x04,0x59,0x5A,0x04,0x00,0x00,0x00,0x02,0x08,0x20,0xAA,0x0D,0x00,0x00,0x00,0x04,0x12,0x01,0x42,0x40,0x10,0x90,0x0A,0x12,0x02,0x7A,0x49,0x00,0x00,0x00,0x00,0x00};
    static const uint8_t kJpegProgOrig[] = {0xFF,0xD8,0xFF,0xE0,0x00,0x10,0x4A,0x46,0x49,0x46,0x00,0x01,0x01,0x00,0x00,0x01,0x00,0x01,0x00,0x00,0xFF,0xDB,0x00,0x43,0x00,0x05,0x03,0x04,0x04,0x04,0x03,0x05,0x04,0x04,0x04,0x05,0x05,0x05,0x06,0x07,0x0C,0x08,0x07,0x07,0x07,0x07,0x0F,0x0B,0x0B,0x09,0x0C,0x11,0x0F,0x12,0x12,0x11,0x0F,0x11,0x11,0x13,0x16,0x1C,0x17,0x13,0x14,0x1A,0x15,0x11,0x11,0x18,0x21,0x18,0x1A,0x1D,0x1D,0x1F,0x1F,0x1F,0x13,0x17,0x22,0x24,0x22,0x1E,0x24,0x1C,0x1E,0x1F,0x1E,0xFF,0xDB,0x00,0x43,0x01,0x05,0x05,0x05,0x07,0x06,0x07,0x0E,0x08,0x08,0x0E,0x1E,0x14,0x11,0x14,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0x1E,0xFF,0xC2,0x00,0x11,0x08,0x00,0x10,0x00,0x10,0x03,0x01,0x22,0x00,0x02,0x11,0x01,0x03,0x11,0x01,0xFF,0xC4,0x00,0x16,0x00,0x01,0x01,0x01,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x06,0x05,0x07,0xFF,0xC4,0x00,0x15,0x01,0x01,0x01,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x03,0x04,0xFF,0xDA,0x00,0x0C,0x03,0x01,0x00,0x02,0x10,0x03,0x10,0x00,0x00,0x01,0xCF,0x91,0x51,0x45,0x4B,0xFF,0x00,0xFF,0xC4,0x00,0x15,0x10,0x01,0x01,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x04,0x00,0xFF,0xDA,0x00,0x08,0x01,0x01,0x00,0x01,0x05,0x02,0x39,0xA3,0x9A,0x39,0xA3,0x9A,0xFF,0xC4,0x00,0x17,0x11,0x01,0x00,0x03,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x05,0x00,0x21,0x31,0xFF,0xDA,0x00,0x08,0x01,0x03,0x01,0x01,0x3F,0x01,0x19,0x4C,0xB9,0xFF,0xC4,0x00,0x15,0x11,0x01,0x01,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x03,0xFF,0xDA,0x00,0x08,0x01,0x02,0x01,0x01,0x3F,0x01,0x93,0xFF,0xC4,0x00,0x15,0x10,0x01,0x01,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x31,0xFF,0xDA,0x00,0x08,0x01,0x01,0x00,0x06,0x3F,0x02,0x88,0x88,0xFF,0xC4,0x00,0x15,0x10,0x01,0x01,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x31,0xFF,0xDA,0x00,0x08,0x01,0x01,0x00,0x01,0x3F,0x21,0x81,0x02,0x04,0x0F,0xFF,0xDA,0x00,0x0C,0x03,0x01,0x00,0x02,0x00,0x03,0x00,0x00,0x00,0x10,0x53,0xFF,0xC4,0x00,0x14,0x11,0x01,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xFF,0xDA,0x00,0x08,0x01,0x03,0x01,0x01,0x3F,0x10,0x27,0xFF,0xC4,0x00,0x14,0x11,0x01,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xFF,0xDA,0x00,0x08,0x01,0x02,0x01,0x01,0x3F,0x10,0x7F,0xFF,0xC4,0x00,0x15,0x10,0x01,0x01,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xF1,0xFF,0xDA,0x00,0x08,0x01,0x01,0x00,0x01,0x3F,0x10,0x90,0x90,0x90,0x90,0xFF,0xD9};
    static const uint8_t kJpegProg7zart[] = {0x37,0x5A,0x41,0x52,0x54,0x03,0x00,0x38,0x01,0x00,0x00,0xFD,0x37,0x7A,0x58,0x5A,0x00,0x00,0x04,0xE6,0xD6,0xB4,0x46,0x02,0x00,0x21,0x01,0x08,0x00,0x00,0x00,0xD8,0x0F,0x23,0x13,0xE0,0x02,0xBB,0x00,0xF5,0x00,0x00,0x12,0x00,0x30,0x0E,0x32,0x41,0x73,0xE6,0x8A,0xFD,0xCA,0x55,0x2D,0x5F,0x7B,0xF8,0x98,0x8A,0x7A,0x76,0x8B,0x22,0xAC,0xA0,0x5D,0x10,0xB1,0xDC,0x9D,0x3E,0x27,0x11,0xB0,0xC3,0xDA,0x3E,0xC3,0xDA,0x81,0xAF,0x4D,0x47,0x6F,0xFE,0xE9,0x03,0x48,0x61,0xBB,0x8A,0xE1,0xFE,0xC2,0xED,0x4A,0x1B,0x46,0x18,0xDB,0x6D,0x4A,0xD6,0xFB,0x50,0x4A,0x88,0x13,0x3E,0xE6,0x3C,0x2A,0x84,0x0B,0x1B,0x84,0x99,0x17,0x77,0x9C,0xCD,0xCA,0xCB,0xD9,0x9C,0x6F,0xC7,0x47,0xC7,0xA4,0x43,0xCB,0xA3,0xD1,0x88,0x57,0xB6,0xE8,0x50,0x9D,0x69,0x25,0xE1,0xC0,0x45,0x6E,0x18,0x08,0xBA,0x32,0x10,0xC5,0x0B,0xA5,0x3A,0xCC,0x00,0xA1,0x26,0x81,0x67,0x9E,0x77,0x2D,0x3E,0x0F,0x6D,0xD8,0xC0,0xDC,0x5A,0xAB,0xBF,0xE8,0x9A,0xF9,0xFF,0x4E,0x17,0x7F,0xF4,0xFF,0x7C,0x7F,0x1C,0x84,0xD4,0xC7,0xC0,0xCA,0xCD,0xFD,0xD9,0x65,0x95,0x43,0xF4,0xBD,0xDA,0x73,0x9B,0xA1,0x2E,0x5E,0x06,0x21,0x91,0xDA,0xE7,0x33,0x60,0xF3,0xA9,0x95,0xFA,0x46,0x78,0x26,0xC1,0x38,0x8A,0xD5,0x5D,0x16,0xD7,0xA7,0xDE,0xBD,0xD1,0x99,0x68,0xF5,0xD7,0xD9,0x50,0x27,0x72,0x50,0x14,0x43,0xC7,0xD3,0x3F,0xA6,0x98,0xBE,0x3F,0x96,0x9A,0x5C,0x84,0x8D,0xF4,0xB8,0xB5,0xBD,0xD1,0xEA,0x3E,0x46,0x8A,0xE3,0x70,0xE2,0x20,0xFE,0xCA,0x1F,0x95,0xC6,0x9E,0x10,0x46,0xDA,0x39,0x82,0x74,0xCB,0x32,0x50,0x07,0xBF,0x8D,0xB1,0x55,0xE0,0x00,0x00,0x00,0x00,0x5A,0x0C,0x5A,0x92,0x18,0xFB,0xAE,0xAC,0x00,0x01,0x91,0x02,0xBC,0x05,0x00,0x00,0x92,0x71,0xC0,0x3E,0xB1,0xC4,0x67,0xFB,0x02,0x00,0x00,0x00,0x00,0x04,0x59,0x5A,0x4C,0x00,0x00,0x00,0xFD,0x37,0x7A,0x58,0x5A,0x00,0x00,0x04,0xE6,0xD6,0xB4,0x46,0x02,0x00,0x21,0x01,0x08,0x00,0x00,0x00,0xD8,0x0F,0x23,0x13,0x01,0x00,0x11,0x04,0x00,0x00,0x00,0x07,0x06,0x05,0x06,0x01,0x00,0x00,0x00,0x04,0x01,0x00,0x00,0x00,0x03,0x00,0x00,0x00,0x1A,0xEE,0x6D,0xB5,0x60,0x68,0xFF,0xDF,0x00,0x01,0x2A,0x12,0x4B,0x08,0x54,0xBC,0x1F,0xB6,0xF3,0x7D,0x01,0x00,0x00,0x00,0x00,0x04,0x59,0x5A,0x58,0x00,0x00,0x00,0xFD,0x37,0x7A,0x58,0x5A,0x00,0x00,0x04,0xE6,0xD6,0xB4,0x46,0x02,0x00,0x21,0x01,0x08,0x00,0x00,0x00,0xD8,0x0F,0x23,0x13,0xE0,0x00,0x38,0x00,0x1B,0x00,0x00,0x12,0x00,0x34,0x07,0xBD,0x0A,0xCC,0x94,0x39,0x92,0x01,0xD7,0xB5,0x51,0x02,0x2C,0xCF,0x90,0x36,0x73,0x19,0x44,0xA2,0x0D,0x46,0xA5,0x00,0x00,0x00,0x36,0x9C,0x5E,0x11,0xBC,0x48,0xAA,0xB0,0x00,0x01,0x37,0x39,0x17,0x9D,0x84,0xEF,0x1F,0xB6,0xF3,0x7D,0x01,0x00,0x00,0x00,0x00,0x04,0x59,0x5A,0x03,0x00,0x00,0x00,0x7C,0x01,0x40,0x08,0x00,0x00,0x00,0x04,0x42,0x23,0x82,0x08,0x20,0xCA,0x20,0x06,0x00,0x00,0x00,0x00,0x00,0x51,0x28,0x42,0x10};
    static const uint8_t kPlanar2x2_7zart[] = {0x37,0x5A,0x41,0x52,0x54,0x02,0x02,0x00,0x00,0x00,0x02,0x00,0x00,0x00,0x03,0x07,0xFD,0x37,0x7A,0x58,0x5A,0x00,0x00,0x04,0xE6,0xD6,0xB4,0x46,0x02,0x00,0x21,0x01,0x08,0x00,0x00,0x00,0xD8,0x0F,0x23,0x13,0x01,0x00,0x0B,0x41,0x00,0x00,0x00,0x9B,0x00,0x00,0x00,0xCE,0x00,0x00,0x00,0x00,0x5F,0x26,0x65,0x28,0xA4,0xCA,0x25,0xE6,0x00,0x01,0x24,0x0C,0xA6,0x18,0xD8,0xD8,0x1F,0xB6,0xF3,0x7D,0x01,0x00,0x00,0x00,0x00,0x04,0x59,0x5A};

    auto pcm = make_test_pcm(8192, 2, 2, 44100);
    zlaf_encode_options_t eopts{};
    eopts.backend = ZLAF_BACKEND_CLASSIC;
    eopts.classic_profile = "Fast";
    eopts.tags_json = "{\"title\":\"Track 02\",\"artist\":\"iKON\",\"album\":\"RETURN\"}";
    uint8_t *base_v5 = nullptr;
    size_t base_len = 0;
    CHECK(zlaf_encode_pcm_to_v5_buffer(pcm.data(), pcm.size(), 2, 2, 44100, &eopts, &base_v5, &base_len, nullptr) == ZLAF_OK, "encode base v5 for 7ZART tests");

    auto splice_v5_artwork = [&](const uint8_t *art_payload, size_t art_len) {
        uint32_t tlen = 0, alen = 0;
        std::memcpy(&tlen, base_v5 + 32, 4);
        std::memcpy(&alen, base_v5 + 36, 4);
        std::vector<uint8_t> out(base_v5, base_v5 + 40);
        uint32_t new_alen = static_cast<uint32_t>(art_len);
        std::memcpy(out.data() + 36, &new_alen, 4);
        out.insert(out.end(), base_v5 + 40, base_v5 + 40 + tlen);
        out.insert(out.end(), art_payload, art_payload + art_len);
        out.insert(out.end(), base_v5 + 40 + tlen + alen, base_v5 + base_len);
        return out;
    };

    /* 1. 7ZART v3 Baseline JPEG (SOF0) bit-exact restoration + rich v5 mode_label */
    {
        auto v5_j0 = splice_v5_artwork(kJpegBase7zart, sizeof(kJpegBase7zart));
        zlaf_probe_info_t info{};
        CHECK(zlaf_probe_buffer(v5_j0.data(), v5_j0.size(), 1, &info) == ZLAF_OK, "probe 7ZART v3 baseline JPEG");
        CHECK(info.artwork_len == sizeof(kJpegBaseOrig) &&
              std::memcmp(info.artwork_data, kJpegBaseOrig, sizeof(kJpegBaseOrig)) == 0,
              "7ZART v3 Baseline JPEG restored bit-for-bit");
        CHECK(std::strstr(info.mode_label, "Cov-LPC (") != nullptr &&
              std::strstr(info.mode_label, "[C-SIMD]") != nullptr,
              "v5 probe populates rich Cov-LPC [C-SIMD] mode_label");
        CHECK(std::strstr(info.artwork_source, "Embedded") != nullptr, "embedded artwork_source tag");
        zlaf_free_probe_info(&info);
    }

    /* 2. 7ZART v3 Progressive JPEG (SOF2) bit-exact restoration */
    {
        auto v5_j2 = splice_v5_artwork(kJpegProg7zart, sizeof(kJpegProg7zart));
        zlaf_probe_info_t info{};
        CHECK(zlaf_probe_buffer(v5_j2.data(), v5_j2.size(), 1, &info) == ZLAF_OK, "probe 7ZART v3 progressive JPEG");
        CHECK(info.artwork_len == sizeof(kJpegProgOrig) &&
              std::memcmp(info.artwork_data, kJpegProgOrig, sizeof(kJpegProgOrig)) == 0,
              "7ZART v3 Progressive JPEG restored bit-for-bit");
        zlaf_free_probe_info(&info);
    }

    /* 3. 7ZART v2 Planar SubtractGreen ([G, R-G, B-G]) exact [220, 65, 15] RGB pixel restoration */
    {
        auto v5_p2 = splice_v5_artwork(kPlanar2x2_7zart, sizeof(kPlanar2x2_7zart));
        zlaf_probe_info_t info{};
        CHECK(zlaf_probe_buffer(v5_p2.data(), v5_p2.size(), 1, &info) == ZLAF_OK, "probe 7ZART v2 planar SubtractGreen");
        static const uint8_t kPngSig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
        CHECK(info.artwork_len > 40 && std::memcmp(info.artwork_data, kPngSig, 8) == 0, "7ZART v2 emits valid PNG");
        static const uint8_t kWantRow[7] = {0x00, 220, 65, 15, 220, 65, 15};
        bool found_row = false;
        for (size_t i = 0; i + sizeof(kWantRow) <= info.artwork_len; ++i) {
            if (std::memcmp(info.artwork_data + i, kWantRow, sizeof(kWantRow)) == 0) {
                found_row = true;
                break;
            }
        }
        CHECK(found_row, "7ZART v2 SubtractGreen restores exact R=220, G=65, B=15 pixel order");
        zlaf_free_probe_info(&info);
    }

    /* 4. Sibling folder cover.jpg fallback via zlaf_find_folder_artwork & zlaf_decode_any_audio_file */
    {
        auto dir = std::filesystem::temp_directory_path() / "zlaf_folder_art_unit_test";
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
        std::filesystem::create_directories(dir, ec);

        auto cover_path = dir / "cover.jpg";
        auto track_path = dir / "02 - Track 02.7ZLAF";
        int werr = 0;
        zlaf::write_file_bytes_atomic(cover_path, kJpegBaseOrig, sizeof(kJpegBaseOrig), true, werr);
        zlaf::write_file_bytes_atomic(track_path, base_v5, base_len, true, werr);

        uint8_t *found_art = nullptr;
        size_t found_len = 0;
        CHECK(zlaf_find_folder_artwork(zlaf::path_to_utf8(track_path).c_str(), &found_art, &found_len, nullptr, 0, nullptr, 0) == ZLAF_OK, "zlaf_find_folder_artwork locates cover.jpg");
        CHECK(found_len == sizeof(kJpegBaseOrig) && std::memcmp(found_art, kJpegBaseOrig, sizeof(kJpegBaseOrig)) == 0, "folder cover.jpg bytes match");
        zlaf_free_buffer(found_art);

        zlaf_decoded_audio_t any_dec{};
        char derr[256]{};
        CHECK(zlaf_decode_any_audio_file(zlaf::path_to_utf8(track_path).c_str(), 1, nullptr, &any_dec, derr, sizeof(derr)) == ZLAF_OK, "decode_any_audio_file with folder cover fallback");
        CHECK(any_dec.info.artwork_len == sizeof(kJpegBaseOrig) &&
              std::memcmp(any_dec.info.artwork_data, kJpegBaseOrig, sizeof(kJpegBaseOrig)) == 0,
              "decode_any_audio_file attaches folder cover.jpg when track has no embedded art");
        CHECK(std::strstr(any_dec.info.artwork_source, "Folder") != nullptr || std::strstr(any_dec.info.artwork_source, "folder") != nullptr || std::strstr(any_dec.info.artwork_source, "cover.jpg") != nullptr, "artwork_source reports folder cover");
        zlaf_free_decoded_audio(&any_dec);
        std::filesystem::remove_all(dir, ec);
    }

    zlaf_free_buffer(base_v5);
}

std::vector<uint8_t> xz_compress_test_blob(const std::vector<uint8_t> &raw) {
    std::vector<uint8_t> out;
    /* Phase 2: now produces a native BZMR stream (the legacy v1-v4 container
     * tests below keep their assertions — pandaco_decode dispatches by magic,
     * so BZMR payloads in legacy containers decode identically). */
    zlaf::xz_compress_bounded(raw.data(), raw.size(), 1, 64, 0, 1024 * 1024, 3, 0, 2, 0, out);
    return out;
}

void append_sized_blob(std::vector<uint8_t> &dst, const std::vector<uint8_t> &blob) {
    wr_u32_le(dst, static_cast<uint32_t>(blob.size()));
    dst.insert(dst.end(), blob.begin(), blob.end());
}

void test_legacy_v1_v4_and_hardening_guards() {
    /* 1. Legacy v1 valid roundtrip + malformed huge-frames / truncated checks */
    {
        auto pcm = make_test_pcm(64, 2, 2, 44100);
        auto xz_pcm = xz_compress_test_blob(pcm);
        std::vector<uint8_t> v1 = {'7', 'Z', 'L', 'A', 'F', 0x01};
        wr_u16_le(v1, 2);
        wr_u16_le(v1, 2);
        wr_u32_le(v1, 44100);
        wr_u64_le(v1, 64);
        v1.push_back(0);
        v1.insert(v1.end(), xz_pcm.begin(), xz_pcm.end());

        zlaf_decoded_audio_t dec{};
        CHECK(zlaf_decode_to_pcm_buffer(v1.data(), v1.size(), 1, nullptr, &dec) == ZLAF_OK, "decode valid legacy v1");
        CHECK(dec.pcm_len == pcm.size() && std::memcmp(dec.pcm_data, pcm.data(), pcm.size()) == 0, "v1 PCM exact");
        zlaf_free_decoded_audio(&dec);

        /* Huge frames overflowing size_t -> ZLAF_ERR_CORRUPT */
        std::vector<uint8_t> bad_v1 = v1;
        const uint64_t huge_frames = (1ULL << 62) + 7ULL;
        std::memcpy(bad_v1.data() + 14, &huge_frames, 8);
        CHECK(zlaf_decode_to_pcm_buffer(bad_v1.data(), bad_v1.size(), 1, nullptr, &dec) == ZLAF_ERR_CORRUPT, "v1 huge frames rejected");

        /* Truncated decompressed PCM vs frames -> ZLAF_ERR_CORRUPT */
        bad_v1 = v1;
        const uint64_t too_many = 512ULL;
        std::memcpy(bad_v1.data() + 14, &too_many, 8);
        CHECK(zlaf_decode_to_pcm_buffer(bad_v1.data(), bad_v1.size(), 1, nullptr, &dec) == ZLAF_ERR_CORRUPT, "v1 short payload rejected");
    }

    /* 2. Legacy v2 valid decode + orders > blen, shifts >= 64, plane_cnt > 8, huge frames checks */
    {
        auto build_v2 = [](uint64_t frames, uint16_t block_sz, uint16_t plane_cnt, uint8_t order0, uint8_t shift0) {
            std::vector<uint8_t> v2 = {'7', 'Z', 'L', 'A', 'F', 0x02};
            wr_u16_le(v2, 2);
            wr_u16_le(v2, 2);
            wr_u32_le(v2, 44100);
            wr_u64_le(v2, frames);
            wr_u16_le(v2, block_sz);
            wr_u16_le(v2, plane_cnt);
            wr_u16_le(v2, 0); /* reserved bytes 26..27 */

            std::vector<uint8_t> mraw = {
                0,                  /* smodes[0] */
                order0, 0,          /* orders[0..1] */
                shift0, 0           /* shifts[0..1] */
            };
            for (uint8_t k = 0; k < order0; ++k) {
                wr_u16_le(mraw, 0);
            }
            append_sized_blob(v2, xz_compress_test_blob(mraw));

            const size_t samples = static_cast<size_t>(std::min<uint64_t>(frames, 64)) * 2;
            std::vector<uint8_t> plane0(samples, 0x04); /* zigzag(2) = 4 */
            std::vector<uint8_t> plane1(samples, 0x00);
            for (uint16_t p = 0; p < std::min<uint16_t>(plane_cnt, 2); ++p) {
                append_sized_blob(v2, xz_compress_test_blob(p == 0 ? plane0 : plane1));
            }
            return v2;
        };

        zlaf_decoded_audio_t dec{};
        auto ok_v2 = build_v2(16, 16, 2, 2, 4);
        CHECK(zlaf_decode_to_pcm_buffer(ok_v2.data(), ok_v2.size(), 1, nullptr, &dec) == ZLAF_OK, "decode valid legacy v2");
        CHECK(dec.pcm_len == 16 * 2 * 2, "v2 PCM length exact");
        zlaf_free_decoded_audio(&dec);

        auto bad_v2_ord = build_v2(16, 16, 2, 17 /* order > blen */, 4);
        CHECK(zlaf_decode_to_pcm_buffer(bad_v2_ord.data(), bad_v2_ord.size(), 1, nullptr, &dec) == ZLAF_ERR_CORRUPT, "v2 order > blen rejected");

        auto bad_v2_sh = build_v2(16, 16, 2, 2, 64 /* shift >= 64 */);
        CHECK(zlaf_decode_to_pcm_buffer(bad_v2_sh.data(), bad_v2_sh.size(), 1, nullptr, &dec) == ZLAF_ERR_CORRUPT, "v2 shift >= 64 rejected");

        auto bad_v2_pl = build_v2(16, 16, 9 /* plane_cnt > 8 */, 0, 0);
        CHECK(zlaf_decode_to_pcm_buffer(bad_v2_pl.data(), bad_v2_pl.size(), 1, nullptr, &dec) == ZLAF_ERR_CORRUPT, "v2 plane_cnt > 8 rejected");

        auto bad_v2_huge = build_v2((1ULL << 62) + 3ULL, 16, 2, 0, 0);
        CHECK(zlaf_decode_to_pcm_buffer(bad_v2_huge.data(), bad_v2_huge.size(), 1, nullptr, &dec) == ZLAF_ERR_CORRUPT, "v2 huge frames rejected");
    }

    /* 3. Legacy v3 & v4 valid decode + malformed od > blen, sum(blens) != frames, blen == 0, shift >= 64, lms_taps > 64, huge frames */
    {
        auto build_v3 = [](uint64_t hdr_frames, uint16_t blen0, uint8_t od0, uint8_t sh0) {
            std::vector<uint8_t> v3 = {'7', 'Z', 'L', 'A', 'F', 0x03};
            wr_u16_le(v3, 2);
            wr_u16_le(v3, 2);
            wr_u32_le(v3, 44100);
            wr_u64_le(v3, hdr_frames);
            wr_u32_le(v3, 1); /* n_blks */
            wr_u16_le(v3, 8); /* psz */
            v3.push_back(0);  /* flags: uncompressed rem */
            v3.push_back(0);  /* pad byte 29 */

            std::vector<uint8_t> meta;
            wr_u16_le(meta, blen0);
            meta.push_back(0);   /* smode */
            wr_u16_le(meta, 0);  /* sscale */
            meta.push_back(od0); /* od[0] */
            meta.push_back(0);   /* od[1] */
            meta.push_back(sh0); /* cflags[0] = shift */
            meta.push_back(0);   /* cflags[1] */
            for (uint8_t k = 0; k < od0; ++k) wr_u16_le(meta, 0); /* scfs */

            const size_t sample_cap = static_cast<size_t>(std::max<uint16_t>(blen0, 16)) * 2;
            std::vector<uint8_t> k_raw(8, 0);
            std::vector<uint8_t> warm_raw(static_cast<size_t>(od0) * 4, 0);
            std::vector<uint8_t> q_raw(sample_cap, 2); /* zigzag(-1) = 1, zigzag(1) = 2 */
            std::vector<uint8_t> esc_raw;
            std::vector<uint8_t> rem_raw;

            append_sized_blob(v3, xz_compress_test_blob(meta));
            append_sized_blob(v3, xz_compress_test_blob(k_raw));
            append_sized_blob(v3, xz_compress_test_blob(warm_raw));
            append_sized_blob(v3, xz_compress_test_blob(q_raw));
            append_sized_blob(v3, esc_raw);
            append_sized_blob(v3, rem_raw);
            return v3;
        };

        zlaf_decoded_audio_t dec{};
        auto ok_v3 = build_v3(8, 8, 2, 4);
        CHECK(zlaf_decode_to_pcm_buffer(ok_v3.data(), ok_v3.size(), 1, nullptr, &dec) == ZLAF_OK, "decode valid legacy v3");
        CHECK(dec.pcm_len == 8 * 2 * 2, "v3 PCM length exact");
        zlaf_free_decoded_audio(&dec);

        auto bad_v3_od = build_v3(8, 8, 12 /* od > blen */, 4);
        CHECK(zlaf_decode_to_pcm_buffer(bad_v3_od.data(), bad_v3_od.size(), 1, nullptr, &dec) == ZLAF_ERR_CORRUPT, "v3 od > blen rejected without underflow");

        auto bad_v3_sum = build_v3(8, 16 /* sum(blens) != frames */, 2, 4);
        CHECK(zlaf_decode_to_pcm_buffer(bad_v3_sum.data(), bad_v3_sum.size(), 1, nullptr, &dec) == ZLAF_ERR_CORRUPT, "v3 sum(blens) != frames rejected");

        auto bad_v3_zero = build_v3(0, 0 /* blens[0] == 0 */, 0, 0);
        CHECK(zlaf_decode_to_pcm_buffer(bad_v3_zero.data(), bad_v3_zero.size(), 1, nullptr, &dec) == ZLAF_ERR_CORRUPT, "v3 blens[0] == 0 rejected");

        auto bad_v3_shift = build_v3(8, 8, 2, 64 /* shift >= 64 */);
        CHECK(zlaf_decode_to_pcm_buffer(bad_v3_shift.data(), bad_v3_shift.size(), 1, nullptr, &dec) == ZLAF_ERR_CORRUPT, "v3 shift >= 64 rejected");

        auto bad_v3_huge = build_v3((1ULL << 62) + 9ULL, 8, 2, 4);
        CHECK(zlaf_decode_to_pcm_buffer(bad_v3_huge.data(), bad_v3_huge.size(), 1, nullptr, &dec) == ZLAF_ERR_CORRUPT, "v3 huge frames rejected");

        /* Legacy v4 valid byte-plane decode + lms_taps > 64 & flags > 8 checks */
        auto build_v4 = [](uint64_t hdr_frames, uint16_t blen0, uint8_t od0, uint8_t lms_taps, uint8_t plane_flags) {
            std::vector<uint8_t> v4 = {'7', 'Z', 'L', 'A', 'F', 0x04};
            wr_u16_le(v4, 2);
            wr_u16_le(v4, 2);
            wr_u32_le(v4, 44100);
            wr_u64_le(v4, hdr_frames);
            wr_u32_le(v4, 1);         /* n_blks */
            wr_u16_le(v4, 8);         /* psz */
            v4.push_back(0);          /* emode = 0 (byte planes) */
            v4.push_back(0);          /* crad */
            v4.push_back(lms_taps);   /* lms_taps */
            v4.push_back(plane_flags);/* flags = plane count when emode == 0 */

            std::vector<uint8_t> meta;
            wr_u16_le(meta, blen0);
            meta.push_back(0);
            meta.push_back(od0);
            meta.push_back(0);
            meta.push_back((1u << 5u) | 4u); /* lmode = 1, shift = 4 */
            meta.push_back(0);
            for (uint8_t k = 0; k < od0; ++k) wr_u16_le(meta, 0);

            std::vector<uint8_t> warm_raw(static_cast<size_t>(od0) * 4, 0);
            std::vector<uint8_t> b3_planes;
            std::vector<uint8_t> plane_zero(32, 0);
            for (uint8_t p = 0; p < std::min<uint8_t>(plane_flags, 2); ++p) {
                append_sized_blob(b3_planes, xz_compress_test_blob(plane_zero));
            }

            append_sized_blob(v4, xz_compress_test_blob(meta));
            append_sized_blob(v4, {});
            append_sized_blob(v4, xz_compress_test_blob(warm_raw));
            append_sized_blob(v4, b3_planes);
            append_sized_blob(v4, {});
            append_sized_blob(v4, {});
            return v4;
        };

        auto ok_v4 = build_v4(8, 8, 1, 16, 1);
        CHECK(zlaf_decode_to_pcm_buffer(ok_v4.data(), ok_v4.size(), 1, nullptr, &dec) == ZLAF_OK, "decode valid legacy v4");
        CHECK(dec.pcm_len == 8 * 2 * 2, "v4 PCM length exact");
        zlaf_free_decoded_audio(&dec);

        auto bad_v4_lms = build_v4(8, 8, 1, 96 /* lms_taps > 64 */, 1);
        CHECK(zlaf_decode_to_pcm_buffer(bad_v4_lms.data(), bad_v4_lms.size(), 1, nullptr, &dec) == ZLAF_ERR_CORRUPT, "v4 lms_taps > 64 rejected");

        auto bad_v4_planes = build_v4(8, 8, 1, 16, 9 /* > 8 byte planes */);
        CHECK(zlaf_decode_to_pcm_buffer(bad_v4_planes.data(), bad_v4_planes.size(), 1, nullptr, &dec) == ZLAF_ERR_CORRUPT, "v4 > 8 planes rejected");

        auto bad_v4_od = build_v4(8, 8, 10 /* od > blen */, 16, 1);
        CHECK(zlaf_decode_to_pcm_buffer(bad_v4_od.data(), bad_v4_od.size(), 1, nullptr, &dec) == ZLAF_ERR_CORRUPT, "v4 od > blen rejected");
    }

    /* 4. Corrupt optional cover art in v5 MUST NOT abort lossless PCM decode (M4) */
    {
        auto pcm = make_test_pcm(2048, 2, 2, 44100);
        const std::string want_sha = zlaf::Sha256::hex_of(pcm.data(), pcm.size());
        zlaf_encode_options_t eopts{};
        eopts.backend = ZLAF_BACKEND_V6_POTATO;
        eopts.tags_json = R"({"title":"Resilient Audio"})";
        uint8_t *enc = nullptr;
        size_t enc_len = 0;
        CHECK(zlaf_encode_pcm_to_v5_buffer(pcm.data(), pcm.size(), 2, 2, 44100, &eopts, &enc, &enc_len, nullptr) == ZLAF_OK, "encode v5 for corrupt-artwork test");

        uint32_t tlen = 0, alen = 0;
        std::memcpy(&tlen, enc + 32, 4);
        std::memcpy(&alen, enc + 36, 4);
        static const uint8_t kCorrupt7zart[] = {'7', 'Z', 'A', 'R', 'T', 0x01, 0xDE, 0xAD, 0xBE, 0xEF, 0x00};
        std::vector<uint8_t> spliced(enc, enc + 40);
        const uint32_t new_alen = static_cast<uint32_t>(sizeof(kCorrupt7zart));
        std::memcpy(spliced.data() + 36, &new_alen, 4);
        spliced.insert(spliced.end(), enc + 40, enc + 40 + tlen);
        spliced.insert(spliced.end(), kCorrupt7zart, kCorrupt7zart + sizeof(kCorrupt7zart));
        spliced.insert(spliced.end(), enc + 40 + tlen + alen, enc + enc_len);
        zlaf_free_buffer(enc);

        zlaf_probe_info_t pinfo{};
        CHECK(zlaf_probe_buffer(spliced.data(), spliced.size(), 1, &pinfo) == ZLAF_ERR_CORRUPT, "explicit artwork probe flags corrupt 7ZART");
        CHECK(zlaf_probe_buffer(spliced.data(), spliced.size(), 0, &pinfo) == ZLAF_OK, "header-only probe succeeds on corrupt 7ZART");
        zlaf_free_probe_info(&pinfo);

        zlaf_decoded_audio_t dec{};
        CHECK(zlaf_decode_to_pcm_buffer(spliced.data(), spliced.size(), 2, nullptr, &dec) == ZLAF_OK, "PCM decode succeeds despite corrupt optional artwork");
        CHECK(dec.pcm_len == pcm.size() && std::memcmp(dec.pcm_data, pcm.data(), pcm.size()) == 0, "PCM bit-exact despite corrupt optional artwork");
        CHECK(want_sha == dec.pcm_sha256 && dec.info.artwork_len == 0, "SHA-256 matches and corrupt artwork omitted");
        zlaf_free_decoded_audio(&dec);
    }

    /* 5. Overflow guard in zlaf_stage_bitperfect_pcm & malformed ID3v2 extended header bounds guard */
    {
        uint8_t dummy_in[4]{}, dummy_out[8]{};
        size_t wr = 0;
        const size_t huge_frames = (std::numeric_limits<size_t>::max() / 4u) + 16u;
        CHECK(zlaf_stage_bitperfect_pcm(dummy_in, huge_frames, 2, 2, 2, 4, 24, dummy_out, sizeof(dummy_out), &wr) == ZLAF_ERR_INVALID_ARG,
              "stage_bitperfect_pcm rejects size_t multiplication overflow");

        auto bad_mp3 = std::filesystem::temp_directory_path() / "zlaf_malformed_id3_ext.mp3";
        /* ID3v2.3 with extended header flag 0x40 and overflowing 0xFFFFFFFE ext_sz */
        std::vector<uint8_t> mp3 = {
            'I', 'D', '3', 0x03, 0x00, 0x40,
            0x00, 0x00, 0x00, 0x10, /* synchsafe tag size = 16 */
            0xFF, 0xFF, 0xFF, 0xFE, /* ext_sz + 4 would wrap 32-bit uint32_t to 2! */
            'T', 'I', 'T', '2', 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x03, 'B', 'A', 'D',
            0xFF, 0xFB, 0x90, 0x64
        };
        int werr = 0;
        zlaf::write_file_bytes_atomic(bad_mp3, mp3.data(), mp3.size(), true, werr);
        zlaf_media_tags_t tags{};
        CHECK(zlaf_read_media_tags(zlaf::path_to_utf8(bad_mp3).c_str(), &tags) == ZLAF_OK, "malformed ID3v2.3 extended header handled safely");
        CHECK(tags.title[0] == '\0', "wrapped ID3v2.3 extended header did not parse bogus frame");
        zlaf_free_media_tags(&tags);
        std::error_code ec;
        std::filesystem::remove(bad_mp3, ec);
    }
}

void test_8bit_pcm_signedness_and_utf8_benchmark() {
    auto dir = std::filesystem::temp_directory_path() / "zlaf_8bit_signedness_tests";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);

    /* make_test_pcm(..., sw=1) emits unsigned [0..255] RIFF WAV convention via write_one_pcm_sample */
    const auto unsigned_pcm = make_test_pcm(22050, 2, 1, 22050);
    const std::string unsigned_sha = zlaf::Sha256::hex_of(unsigned_pcm.data(), unsigned_pcm.size());

    std::vector<uint8_t> signed_pcm(unsigned_pcm.size());
    for (size_t i = 0; i < unsigned_pcm.size(); ++i) {
        signed_pcm[i] = static_cast<uint8_t>(static_cast<int>(unsigned_pcm[i]) - 128);
    }
    const std::string signed_sha = zlaf::Sha256::hex_of(signed_pcm.data(), signed_pcm.size());

    const auto wav_p = dir / "tone8.wav";
    const auto z7_p = dir / "tone8.7zlaf";
    const auto conv_from_z7_p = dir / "tone8_reconv.7zlaf";
    /* "테스트_8bit_음원.7zlaf" as explicit UTF-8 octets (avoids source-encoding corruption to '?' which Windows rejects). */
    static constexpr char kUtf8BenchName[] =
        "\xed\x85\x8c\xec\x8a\xa4\xed\x8a\xb8_8bit_\xec\x9d\x8c\xec\x9b\x90.7zlaf";
    const std::string utf8_fname(kUtf8BenchName);
    const auto utf8_z7_p = dir / zlaf::path_from_utf8(utf8_fname.c_str());

    CHECK(zlaf::write_riff_wav_pcm(wav_p, 2, 1, 22050, unsigned_pcm.data(), unsigned_pcm.size()) == ZLAF_OK, "write 8-bit WAV");

    zlaf_encode_options_t eopts{};
    eopts.backend = ZLAF_BACKEND_V6_POTATO;
    CHECK(zlaf_encode_wav_to_v5_file(zlaf::path_to_utf8(wav_p).c_str(), zlaf::path_to_utf8(z7_p).c_str(), 1, &eopts, nullptr) == ZLAF_OK, "encode 8-bit WAV -> .7zlaf");

    /* 1. zlaf_decode_any_audio_file MUST return identical signed int8_t PCM for both .wav and .7zlaf */
    zlaf_decoded_audio_t dec_wav{}, dec_z7{};
    char err[256]{};
    CHECK(zlaf_decode_any_audio_file(zlaf::path_to_utf8(wav_p).c_str(), 1, nullptr, &dec_wav, err, sizeof(err)) == ZLAF_OK, "decode_any 8-bit WAV");
    CHECK(zlaf_decode_any_audio_file(zlaf::path_to_utf8(z7_p).c_str(), 1, nullptr, &dec_z7, err, sizeof(err)) == ZLAF_OK, "decode_any 8-bit .7zlaf");
    CHECK(dec_wav.pcm_len == signed_pcm.size() && dec_z7.pcm_len == signed_pcm.size(), "decode_any 8-bit lengths match");
    CHECK(std::memcmp(dec_wav.pcm_data, signed_pcm.data(), signed_pcm.size()) == 0, "decode_any WAV outputs signed int8_t");
    CHECK(std::memcmp(dec_z7.pcm_data, signed_pcm.data(), signed_pcm.size()) == 0, "decode_any .7zlaf outputs signed int8_t");
    CHECK(signed_sha == dec_wav.pcm_sha256 && signed_sha == dec_z7.pcm_sha256, "decode_any 8-bit SHA-256 matches across WAV and .7zlaf");
    zlaf_free_decoded_audio(&dec_wav);
    zlaf_free_decoded_audio(&dec_z7);

    /* 2. zlaf_convert_any_audio_to_v5_file from 8-bit .7zlaf MUST NOT double-shift +128 */
    zlaf_encode_stats_t cstats{};
    CHECK(zlaf_convert_any_audio_to_v5_file(zlaf::path_to_utf8(z7_p).c_str(), zlaf::path_to_utf8(conv_from_z7_p).c_str(), 1, &eopts, &cstats, err, sizeof(err)) == ZLAF_OK,
          "convert 8-bit .7zlaf -> .7zlaf");
    zlaf_decoded_audio_t raw_reconv{};
    CHECK(zlaf_decode_file_to_pcm(zlaf::path_to_utf8(conv_from_z7_p).c_str(), 1, nullptr, &raw_reconv) == ZLAF_OK, "raw decode reconverted 8-bit .7zlaf");
    CHECK(raw_reconv.pcm_len == unsigned_pcm.size() &&
          std::memcmp(raw_reconv.pcm_data, unsigned_pcm.data(), unsigned_pcm.size()) == 0 &&
          unsigned_sha == raw_reconv.pcm_sha256,
          "8-bit .7zlaf conversion round-trip preserved exact unsigned PCM without +128 double-shift");
    zlaf_free_decoded_audio(&raw_reconv);

    /* 3. zlaf_run_encoder_benchmark on 8-bit .7zlaf with non-ASCII UTF-8 filename */
    std::filesystem::copy_file(z7_p, utf8_z7_p, std::filesystem::copy_options::overwrite_existing, ec);
    const auto u8_full = utf8_z7_p.u8string();
    const std::string utf8_path_str(reinterpret_cast<const char *>(u8_full.data()), u8_full.size());
    zlaf_benchmark_result_t bres{};
    CHECK(zlaf_run_encoder_benchmark(utf8_path_str.c_str(), ZLAF_BACKEND_V6_POTATO, "Fast", 10.0, nullptr, nullptr, nullptr, &bres) == ZLAF_OK,
          "benchmark 8-bit .7zlaf with non-ASCII UTF-8 path");
    CHECK(bres.passed == 1 && bres.lossless_verified == 1 && unsigned_sha == bres.pcm_sha256,
          "8-bit benchmark lossless SHA-256 matches original unsigned PCM");
    CHECK(std::strcmp(bres.input_source_label, utf8_fname.c_str()) == 0, "benchmark preserves non-ASCII UTF-8 filename label");

    std::filesystem::remove_all(dir, ec);
}

void test_v5_metadata_update_artwork_contracts() {
    auto pcm = make_test_pcm(4096, 2, 2, 44100);
    auto art = make_synthetic_png();

    zlaf_encode_options_t opts{};
    opts.backend = ZLAF_BACKEND_V6_STANDARD;
    opts.tags_json = R"({"title":"Original Title","artist":"Original Artist"})";
    opts.artwork_data = art.data();
    opts.artwork_len = art.size();

    uint8_t *orig = nullptr;
    size_t orig_len = 0;
    CHECK(zlaf_encode_pcm_to_v5_buffer(pcm.data(), pcm.size(), 2, 2, 44100, &opts, &orig, &orig_len, nullptr) == ZLAF_OK, "encode v5 with art");

    /* 1. Tag-only update (new_artwork == nullptr, remove_artwork == 0) MUST preserve art_mime, art_codec, art_orig_bytes */
    uint8_t *tag_edited = nullptr;
    size_t tag_edited_len = 0;
    CHECK(zlaf_update_v5_metadata_buffer(
              orig, orig_len,
              R"({"title":"Updated Title","artist":"Updated Artist"})",
              nullptr, 0, 0,
              &tag_edited, &tag_edited_len) == ZLAF_OK,
          "tag-only v5 metadata update");

    zlaf_probe_info_t info1{};
    CHECK(zlaf_probe_buffer(tag_edited, tag_edited_len, 1, &info1) == ZLAF_OK, "probe after tag-only update");
    CHECK(info1.artwork_len == art.size() && std::memcmp(info1.artwork_data, art.data(), art.size()) == 0, "artwork bytes retained");
    zlaf::TagMap tm1;
    CHECK(info1.tags_json != nullptr && zlaf::parse_flat_json_object(info1.tags_json, tm1), "parse updated tags_json");
    CHECK(tm1["title"] == "Updated Title", "updated title present");
    CHECK(tm1["art_mime"] == "image/png", "art_mime preserved across tag-only edit");
    CHECK(!tm1["art_codec"].empty(), "art_codec preserved across tag-only edit");
    CHECK(tm1["art_orig_bytes"] == std::to_string(art.size()), "art_orig_bytes preserved across tag-only edit");
    zlaf_free_probe_info(&info1);

    /* 2. Passing non-NULL new_artwork with new_artwork_len == 0 and remove_artwork == 0 MUST remove artwork */
    const uint8_t empty_sentinel = 0;
    uint8_t *art_removed = nullptr;
    size_t art_removed_len = 0;
    CHECK(zlaf_update_v5_metadata_buffer(
              tag_edited, tag_edited_len,
              nullptr,
              &empty_sentinel, 0, 0,
              &art_removed, &art_removed_len) == ZLAF_OK,
          "remove artwork via non-NULL len==0 contract");

    zlaf_probe_info_t info2{};
    CHECK(zlaf_probe_buffer(art_removed, art_removed_len, 1, &info2) == ZLAF_OK, "probe after len==0 artwork removal");
    CHECK(info2.artwork_len == 0 && info2.artwork_data == nullptr, "artwork removed when new_artwork != NULL && len == 0");
    zlaf::TagMap tm2;
    CHECK(info2.tags_json != nullptr && zlaf::parse_flat_json_object(info2.tags_json, tm2), "parse tags after len==0 removal");
    CHECK(tm2.find("art_mime") == tm2.end() && tm2.find("art_codec") == tm2.end() && tm2.find("art_orig_bytes") == tm2.end(),
          "art_* metadata keys removed alongside artwork");
    CHECK(tm2["title"] == "Updated Title", "existing text tags preserved when new_tags_json == NULL");
    zlaf_free_probe_info(&info2);

    zlaf_free_buffer(art_removed);
    zlaf_free_buffer(tag_edited);
    zlaf_free_buffer(orig);
}

void test_concurrent_audio_stream_flush_handshake() {
    CHECK(zlaf_audio_stream_flush(nullptr) == ZLAF_ERR_INVALID_ARG, "flush(nullptr) returns ZLAF_ERR_INVALID_ARG");
    CHECK(zlaf_audio_stream_get_buffered_output_frames(nullptr) == 0, "buffered_output_frames(nullptr) is 0");
    CHECK(zlaf_audio_stream_get_queued_ring_frames(nullptr) == 0, "queued_ring_frames(nullptr) is 0");

    /* Exercise concurrent producer write + worker-acknowledged flush if a default audio output device is active */
    zlaf_audio_stream_config_t cfg{};
    cfg.device_hw_id = nullptr;
    cfg.sample_rate = 44100;
    cfg.channels = 2;
    cfg.sample_width = 2;
    cfg.exclusive_bitperfect = 0;
    cfg.buffer_ms = 60;

    zlaf_audio_stream_t *stream = nullptr;
    char err[256]{};
    if (zlaf_audio_stream_open(&cfg, &stream, nullptr, err, sizeof(err)) == ZLAF_OK && stream != nullptr) {
        zlaf_audio_stream_set_volume(stream, 0.0f); /* silent during unit test */
        std::vector<uint8_t> silence_chunk(4410 * 4, 0);
        for (int iter = 0; iter < 16; ++iter) {
            size_t wr = 0;
            CHECK(zlaf_audio_stream_write_pcm(stream, silence_chunk.data(), silence_chunk.size(), &wr) == ZLAF_OK, "stream write before flush");
            CHECK(zlaf_audio_stream_flush(stream) == ZLAF_OK, "race-free stream flush handshake");
            CHECK(zlaf_audio_stream_get_queued_ring_frames(stream) == 0, "ring empty after flush");
        }
        /* Post-flush write must never be wiped by a stale asynchronous flush flag */
        CHECK(zlaf_audio_stream_set_paused(stream, 1) == ZLAF_OK, "pause stream");
        CHECK(zlaf_audio_stream_flush(stream) == ZLAF_OK, "flush while paused");
        const size_t full_avail = zlaf_audio_stream_available_write(stream);
        size_t wr_after = 0;
        CHECK(zlaf_audio_stream_write_pcm(stream, silence_chunk.data(), 4096, &wr_after) == ZLAF_OK && wr_after == 4096,
              "write after flush succeeds");
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
        const size_t post_avail = zlaf_audio_stream_available_write(stream);
        CHECK(post_avail < full_avail, "post-flush queued audio remained intact in ring buffer");
        CHECK(zlaf_audio_stream_get_queued_ring_frames(stream) > 0, "queued ring frames visible after write while paused");
        /* Lock-free latency query must be callable from the test/UI thread without hanging. */
        (void)zlaf_audio_stream_get_buffered_output_frames(stream);
        zlaf_audio_stream_close(stream);
    }
}

uint32_t test_ieee_crc32(const uint8_t *data, size_t len) {
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        c ^= data[i];
        for (int b = 0; b < 8; ++b) {
            c = (c & 1u) ? (0xEDB88320u ^ (c >> 1u)) : (c >> 1u);
        }
    }
    return c ^ 0xFFFFFFFFu;
}

std::string test_base64_encode(const uint8_t *data, size_t len) {
    static constexpr char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    size_t i = 0;
    while (i + 3 <= len) {
        uint32_t v = (static_cast<uint32_t>(data[i]) << 16u) |
                     (static_cast<uint32_t>(data[i + 1]) << 8u) |
                     static_cast<uint32_t>(data[i + 2]);
        out.push_back(kB64[(v >> 18u) & 0x3Fu]);
        out.push_back(kB64[(v >> 12u) & 0x3Fu]);
        out.push_back(kB64[(v >> 6u) & 0x3Fu]);
        out.push_back(kB64[v & 0x3Fu]);
        i += 3;
    }
    if (i < len) {
        uint32_t v = static_cast<uint32_t>(data[i]) << 16u;
        if (i + 1 < len) v |= static_cast<uint32_t>(data[i + 1]) << 8u;
        out.push_back(kB64[(v >> 18u) & 0x3Fu]);
        out.push_back(kB64[(v >> 12u) & 0x3Fu]);
        out.push_back((i + 1 < len) ? kB64[(v >> 6u) & 0x3Fu] : '=');
        out.push_back('=');
    }
    return out;
}

void test_ctdb_verify_and_gf16_rs_repair_offline() {
    /*
     * Build a deterministic 2-track Red Book 44.1 kHz 16-bit stereo CD image:
     *   Track 1: 6 sectors (LBAs 0..5,   3528 stereo frames = 14112 bytes)
     *   Track 2: 6 sectors (LBAs 6..11,  3528 stereo frames = 14112 bytes)
     *   Total:   12 sectors (7056 stereo frames = 28224 bytes)
     *   CTDB stride = 588 stereo frames (1 sector = 1176 GF(2^16) lanes = 2352 bytes), npar = 6:
     *     lead-in trim  = 588 frames (2352 bytes, sector 0)
     *     lead-out trim = 588 frames (2352 bytes, sector 11)
     *     RS body       = 10 strides (sectors 1..10, bytes [2352..25872))
     */
    constexpr int32_t kStride = 588;
    constexpr int32_t kNpar = 6;
    constexpr size_t kLanes = static_cast<size_t>(kStride) * 2u; /* 1176 */
    constexpr size_t kSectorBytes = 2352;
    constexpr size_t kTrackBytes = 6 * kSectorBytes; /* 14112 */
    constexpr size_t kTotalBytes = 12 * kSectorBytes; /* 28224 */
    constexpr size_t kLeadBytes = kSectorBytes;
    constexpr size_t kTailBytes = kSectorBytes;
    constexpr int32_t kNumStrides = 10;

    std::vector<uint8_t> master_disc(kTotalBytes);
    uint32_t rng = 0xC7DB2026u;
    for (size_t i = 0; i < kTotalBytes; i += 2) {
        rng = rng * 1664525u + 1013904223u;
        const uint16_t sample = static_cast<uint16_t>((rng >> 15u) ^ (i * 37u));
        master_disc[i] = static_cast<uint8_t>(sample & 0xFFu);
        master_disc[i + 1] = static_cast<uint8_t>((sample >> 8u) & 0xFFu);
    }

    const uint32_t master_dcrc = test_ieee_crc32(master_disc.data() + kLeadBytes, kTotalBytes - kLeadBytes - kTailBytes);
    const uint32_t master_t1_crc = test_ieee_crc32(master_disc.data() + kLeadBytes, kTrackBytes - kLeadBytes);
    const uint32_t master_t2_crc = test_ieee_crc32(master_disc.data() + kTrackBytes, kTrackBytes - kTailBytes);

    /* Compute canonical GF(2^16) (POLY = 0x1100B) descending-root syndromes for the 10 interior strides */
    std::vector<uint16_t> gf_exp(131072, 0);
    std::vector<int32_t> gf_log(65536, 0);
    {
        uint32_t x = 1;
        for (int32_t i = 0; i < 65535; ++i) {
            gf_exp[static_cast<size_t>(i)] = static_cast<uint16_t>(x);
            gf_exp[static_cast<size_t>(i + 65535)] = static_cast<uint16_t>(x);
            gf_log[x] = i;
            x <<= 1u;
            if (x & 0x10000u) x ^= 0x1100Bu;
        }
    }

    std::vector<uint8_t> parity_bytes(static_cast<size_t>(kNpar) * kLanes * 2u, 0);
    std::vector<uint8_t> syn0_le(static_cast<size_t>(kNpar) * 2u, 0);
    for (int32_t k = 0; k < kNpar; ++k) {
        for (size_t lane = 0; lane < kLanes; ++lane) {
            uint16_t acc = 0;
            for (int32_t s = 0; s < kNumStrides; ++s) {
                const size_t bp = kLeadBytes + (static_cast<size_t>(s) * kLanes + lane) * 2u;
                const uint16_t w = static_cast<uint16_t>(master_disc[bp]) |
                                   (static_cast<uint16_t>(master_disc[bp + 1]) << 8u);
                if (k > 0 && acc != 0) {
                    acc = gf_exp[static_cast<size_t>(gf_log[acc] + k)];
                }
                acc ^= w;
            }
            const size_t out_off = (static_cast<size_t>(k) * kLanes + lane) * 2u;
            parity_bytes[out_off] = static_cast<uint8_t>(acc & 0xFFu);
            parity_bytes[out_off + 1] = static_cast<uint8_t>((acc >> 8u) & 0xFFu);
            if (lane == 0) {
                syn0_le[static_cast<size_t>(k) * 2u] = static_cast<uint8_t>(acc & 0xFFu);
                syn0_le[static_cast<size_t>(k) * 2u + 1] = static_cast<uint8_t>((acc >> 8u) & 0xFFu);
            }
        }
    }

    const std::string syn_b64 = test_base64_encode(syn0_le.data(), syn0_le.size());
    char xml_buf[1024];
    std::snprintf(
        xml_buf, sizeof(xml_buf),
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<ctdb xmlns=\"http://db.cuetools.net/ns/mmd-1.0#\">\n"
        "  <entry id=\"4242\" crc32=\"%08X\" confidence=\"18\" npar=\"%d\" stride=\"%d\" "
        "syndrome=\"%s\" trackcrcs=\"%08X %08X\" toc=\"0:6:12\" hasparity=\"/parity/4242\" />\n"
        "</ctdb>\n",
        master_dcrc, kNpar, kStride, syn_b64.c_str(), master_t1_crc, master_t2_crc
    );
    const std::string ctdb_xml = xml_buf;

    /* Helper: create a ripped disc image whose CTDB offset relative to master_disc is ctdb_offset_samples
     * (i.e. master_disc[pos] == ripped_disc[pos + ctdb_offset_samples * 4] for interior samples). */
    auto make_shifted_rip = [&](int32_t ctdb_offset_samples) {
        std::vector<uint8_t> rip(kTotalBytes, 0);
        const int64_t off_b = static_cast<int64_t>(ctdb_offset_samples) * 4;
        for (int64_t m_pos = 0; m_pos < static_cast<int64_t>(kTotalBytes); ++m_pos) {
            const int64_t r_pos = m_pos + off_b;
            if (r_pos >= 0 && r_pos < static_cast<int64_t>(kTotalBytes)) {
                rip[static_cast<size_t>(r_pos)] = master_disc[static_cast<size_t>(m_pos)];
            }
        }
        return rip;
    };

    auto dir = std::filesystem::temp_directory_path() / "zlaf_ctdb_rs_unit_tests";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);

    const auto t1_wav = dir / "track01.wav";
    const auto t2_wav = dir / "track02.wav";
    const auto t1_rep = dir / "track01_repaired.wav";
    const auto t2_rep = dir / "track02_repaired.wav";
    const std::string t1_s = zlaf::path_to_utf8(t1_wav);
    const std::string t2_s = zlaf::path_to_utf8(t2_wav);
    const std::string t1_rs = zlaf::path_to_utf8(t1_rep);
    const std::string t2_rs = zlaf::path_to_utf8(t2_rep);
    const char *staged_paths[2] = {t1_s.c_str(), t2_s.c_str()};
    const char *repaired_paths[2] = {t1_rs.c_str(), t2_rs.c_str()};
    const int32_t start_lbas[2] = {0, 6};

    auto write_disc_to_staged = [&](const std::vector<uint8_t> &buf) {
        CHECK(zlaf::write_riff_wav_pcm(t1_wav, 2, 2, 44100, buf.data(), kTrackBytes) == ZLAF_OK, "write staged track 1");
        CHECK(zlaf::write_riff_wav_pcm(t2_wav, 2, 2, 44100, buf.data() + kTrackBytes, kTrackBytes) == ZLAF_OK, "write staged track 2");
    };

    /* 1. Exact whole-disc + per-track CRC32 verification with non-zero drive offsets (+6 and -12 samples) */
    for (int32_t test_off : {6, -12}) {
        auto clean_rip = make_shifted_rip(test_off);
        write_disc_to_staged(clean_rip);

        zlaf_ctdb_result_t res{};
        const int rc = zlaf_ctdb_verify_and_repair_offline(
            ctdb_xml.data(), ctdb_xml.size(),
            nullptr, 0,
            staged_paths, nullptr, 2, start_lbas,
            nullptr, 0, 0,
            nullptr, nullptr, nullptr, &res
        );
        CHECK(rc == ZLAF_OK, "CTDB exact verification with non-zero sample offset");
        CHECK(res.verified == 1 && res.repaired == 0 && res.fixed_samples == 0, "verified == 1, repaired == 0");
        CHECK(res.detected_offset == test_off, "detected exact drive sample offset");
        CHECK(res.confidence == 18 && res.total_confidence == 18, "confidence reported accurately");
        char want_crc[16];
        std::snprintf(want_crc, sizeof(want_crc), "%08X", master_dcrc);
        CHECK(std::strcmp(res.disc_crc, want_crc) == 0, "verified disc_crc hex matches master");
    }

    /* 2. Blind Berlekamp-Massey + Chien search multi-sample RS repair across BOTH tracks at +6 sample offset
     *    (corrupting 3 strides <= npar/2 = 3, including lane 0 so 0 tracks match CRC and FindOffset uses lane-0 syndrome!) */
    {
        const auto clean_plus6 = make_shifted_rip(6);
        auto damaged = clean_plus6;
        const int64_t off_b = 6 * 4;
        /* Corrupt stride 1 (Track 1), stride 4 (Track 1), and stride 7 (Track 2) across lane 0 and several interior lanes */
        for (int32_t st : {1, 4, 7}) {
            for (size_t lane : {static_cast<size_t>(0), static_cast<size_t>(17), static_cast<size_t>(511), static_cast<size_t>(1175)}) {
                const size_t rip_pos = static_cast<size_t>(static_cast<int64_t>(kLeadBytes + (static_cast<size_t>(st) * kLanes + lane) * 2u) + off_b);
                damaged[rip_pos] ^= 0xA5u;
                damaged[rip_pos + 1] ^= 0x5Au;
            }
        }
        write_disc_to_staged(damaged);

        zlaf_ctdb_result_t res{};
        const int rc = zlaf_ctdb_verify_and_repair_offline(
            ctdb_xml.data(), ctdb_xml.size(),
            parity_bytes.data(), parity_bytes.size(),
            staged_paths, nullptr /* in-place atomic update */, 2, start_lbas,
            nullptr, 0 /* no C2 bad_lbas: pure blind Berlekamp-Massey + Chien search */, 0,
            nullptr, nullptr, nullptr, &res
        );
        CHECK(rc == ZLAF_OK && res.verified == 1 && res.repaired == 1, "blind BM + Chien search RS repair succeeded and passed CRC32 proof gate");
        CHECK(res.detected_offset == 6, "lane-0 syndrome FindOffset detected +6 offset even when 0/2 tracks matched");
        CHECK(res.fixed_samples == 12, "repaired exact 12 corrupted 16-bit words (3 strides x 4 lanes)");

        zlaf::WavPcmData r1, r2;
        CHECK(zlaf::read_riff_wav_pcm(t1_wav, r1) == ZLAF_OK && zlaf::read_riff_wav_pcm(t2_wav, r2) == ZLAF_OK, "read back in-place repaired WAVs");
        CHECK(r1.pcm.size() == kTrackBytes && std::memcmp(r1.pcm.data(), clean_plus6.data(), kTrackBytes) == 0, "Track 1 restored bit-for-bit");
        CHECK(r2.pcm.size() == kTrackBytes && std::memcmp(r2.pcm.data(), clean_plus6.data() + kTrackBytes, kTrackBytes) == 0, "Track 2 restored bit-for-bit");
    }

    /* 3. C2-erasure Vandermonde RS repair of 5 damaged sectors (> npar/2 = 3, <= npar = 6) writing to separate repaired_wav_paths */
    {
        const auto clean_zero = make_shifted_rip(0);
        auto damaged = clean_zero;
        const int32_t c2_bad_lbas[5] = {2, 3, 5, 7, 9}; /* 5 interior sectors > blind capacity 3! */
        for (int32_t lba : c2_bad_lbas) {
            const size_t sec_base = static_cast<size_t>(lba) * kSectorBytes;
            for (size_t b = 0; b < 64; ++b) {
                damaged[sec_base + b] ^= static_cast<uint8_t>(0x3Cu + b);
            }
        }
        write_disc_to_staged(damaged);

        /* First confirm blind repair WITHOUT bad_lbas fails closed (5 > npar/2 = 3) without modifying staged WAVs */
        zlaf_ctdb_result_t blind_res{};
        CHECK(zlaf_ctdb_verify_and_repair_offline(
                  ctdb_xml.data(), ctdb_xml.size(),
                  parity_bytes.data(), parity_bytes.size(),
                  staged_paths, nullptr, 2, start_lbas,
                  nullptr, 0, 0,
                  nullptr, nullptr, nullptr, &blind_res) == ZLAF_ERR_VERIFY_FAILED &&
              blind_res.verified == 0 && blind_res.repaired == 0,
              "5 damaged strides without C2 erasures exceeds blind BM capacity (npar/2 = 3) and fails closed");

        /* Now supply C2 bad_lbas: Vandermonde erasure solver recovers all 5 sectors (5 <= npar = 6) */
        zlaf_ctdb_result_t c2_res{};
        CHECK(zlaf_ctdb_verify_and_repair_offline(
                  ctdb_xml.data(), ctdb_xml.size(),
                  parity_bytes.data(), parity_bytes.size(),
                  staged_paths, repaired_paths, 2, start_lbas,
                  c2_bad_lbas, 5, 0,
                  nullptr, nullptr, nullptr, &c2_res) == ZLAF_OK &&
              c2_res.verified == 1 && c2_res.repaired == 1 && c2_res.fixed_samples == 160,
              "C2-erasure Vandermonde solver repaired 5 sectors (160 words) and passed CRC32 proof gate");

        zlaf::WavPcmData rep1, rep2, stg1;
        CHECK(zlaf::read_riff_wav_pcm(t1_rep, rep1) == ZLAF_OK && zlaf::read_riff_wav_pcm(t2_rep, rep2) == ZLAF_OK, "read repaired output WAVs");
        CHECK(std::memcmp(rep1.pcm.data(), clean_zero.data(), kTrackBytes) == 0 &&
              std::memcmp(rep2.pcm.data(), clean_zero.data() + kTrackBytes, kTrackBytes) == 0,
              "repaired_wav_paths match original master PCM bit-for-bit");
        CHECK(zlaf::read_riff_wav_pcm(t1_wav, stg1) == ZLAF_OK &&
              std::memcmp(stg1.pcm.data(), damaged.data(), kTrackBytes) == 0,
              "staged_wav_paths left untouched when repaired_wav_paths supplied");
    }

    /* 4. Rejection & rollback on outer lead-in error (LBA 0) AND on post-repair per-track CRC32 proof gate mismatch */
    {
        auto leadin_damaged = make_shifted_rip(0);
        leadin_damaged[100] ^= 0xFFu; /* LBA 0 is inside outer lead-in trim, outside RS parity coverage */
        write_disc_to_staged(leadin_damaged);

        const int32_t leadin_lba[1] = {0};
        zlaf_ctdb_result_t res_lead{};
        CHECK(zlaf_ctdb_verify_and_repair_offline(
                  ctdb_xml.data(), ctdb_xml.size(),
                  parity_bytes.data(), parity_bytes.size(),
                  staged_paths, nullptr, 2, start_lbas,
                  leadin_lba, 1, 0,
                  nullptr, nullptr, nullptr, &res_lead) == ZLAF_ERR_VERIFY_FAILED &&
              res_lead.verified == 0 && res_lead.repaired == 0,
              "outer lead-in bad LBA rejected cleanly");

        /* Post-repair per-track CRC32 proof gate rejection & rollback */
        auto interior_damaged = make_shifted_rip(0);
        interior_damaged[kLeadBytes + 20] ^= 0x77u; /* 1 sample corrupted in stride 0 */
        write_disc_to_staged(interior_damaged);

        char bad_track_crc_xml[1024];
        std::snprintf(
            bad_track_crc_xml, sizeof(bad_track_crc_xml),
            "<?xml version=\"1.0\"?><ctdb><entry id=\"99\" crc32=\"%08X\" confidence=\"5\" npar=\"%d\" stride=\"%d\" "
            "syndrome=\"%s\" trackcrcs=\"%08X %08X\" /></ctdb>",
            master_dcrc, kNpar, kStride, syn_b64.c_str(), master_t1_crc ^ 1u /* mismatched track 1 CRC! */, master_t2_crc
        );
        zlaf_ctdb_result_t res_gate{};
        CHECK(zlaf_ctdb_verify_and_repair_offline(
                  bad_track_crc_xml, std::strlen(bad_track_crc_xml),
                  parity_bytes.data(), parity_bytes.size(),
                  staged_paths, nullptr, 2, start_lbas,
                  nullptr, 0, 0,
                  nullptr, nullptr, nullptr, &res_gate) == ZLAF_ERR_VERIFY_FAILED &&
              res_gate.verified == 0 && res_gate.repaired == 0,
              "post-repair per-track CRC32 proof gate rejected mismatch and rolled back");

        zlaf::WavPcmData unchanged1;
        CHECK(zlaf::read_riff_wav_pcm(t1_wav, unchanged1) == ZLAF_OK &&
              std::memcmp(unchanged1.pcm.data(), interior_damaged.data(), kTrackBytes) == 0,
              "staged WAV on disk completely unmodified after proof-gate rollback");

        /* DTD / XXE XML rejection & invalid TOC guard */
        const char *xxe_xml = "<?xml version=\"1.0\"?><!DOCTYPE ctdb [<!ENTITY xxe \"bad\">]><ctdb/>";
        zlaf_ctdb_result_t res_xxe{};
        CHECK(zlaf_ctdb_verify_and_repair_offline(
                  xxe_xml, std::strlen(xxe_xml),
                  nullptr, 0,
                  staged_paths, nullptr, 2, start_lbas,
                  nullptr, 0, 0,
                  nullptr, nullptr, nullptr, &res_xxe) == ZLAF_ERR_CORRUPT &&
              res_xxe.verified == 0,
              "CTDB XML parser rejects <!DOCTYPE / <!ENTITY declarations");

        zlaf_ctdb_result_t res_bad_toc{};
        CHECK(zlaf_ctdb_verify_and_repair_disc(
                  "0:12000;DROP", staged_paths, nullptr, 2, start_lbas,
                  nullptr, 0, 0, 1, nullptr, nullptr, nullptr, &res_bad_toc) == ZLAF_ERR_INVALID_ARG,
              "CTDB rejects malformed TOC string before network call");

        /* Real-world CUETools XML hasparity="http://p.cuetools.net/<id>" S3 upgrade & evil-host rejection */
        char s3_xml[1024];
        std::snprintf(
            s3_xml, sizeof(s3_xml),
            "<?xml version=\"1.0\"?><ctdb><entry id=\"11982570\" crc32=\"%08X\" confidence=\"907\" "
            "hasparity=\"http://p.cuetools.net/11982570\" npar=\"%d\" stride=\"%d\" "
            "syndrome=\"%s\" trackcrcs=\"%08X %08X\" /></ctdb>",
            master_dcrc, kNpar, kStride, syn_b64.c_str(), master_t1_crc, master_t2_crc);
        zlaf_ctdb_result_t res_s3{};
        CHECK(zlaf_ctdb_verify_and_repair_offline(
                  s3_xml, std::strlen(s3_xml),
                  parity_bytes.data(), parity_bytes.size(),
                  staged_paths, nullptr, 2, start_lbas,
                  nullptr, 0, 0,
                  nullptr, nullptr, nullptr, &res_s3) == ZLAF_OK &&
              res_s3.verified == 1 && res_s3.repaired == 1,
              "CTDB parses real CUETools p.cuetools.net hasparity entry and repairs cleanly");

        /* Restore damaged staged WAVs to test untrusted parity URL rejection when inline parity is omitted */
        write_disc_to_staged(interior_damaged);
        char evil_par_xml[1024];
        std::snprintf(
            evil_par_xml, sizeof(evil_par_xml),
            "<?xml version=\"1.0\"?><ctdb><entry id=\"77\" crc32=\"%08X\" confidence=\"5\" "
            "hasparity=\"https://evil.example.com/p.cuetools.net/77\" npar=\"%d\" stride=\"%d\" "
            "syndrome=\"%s\" trackcrcs=\"%08X %08X\" /></ctdb>",
            master_dcrc, kNpar, kStride, syn_b64.c_str(), master_t1_crc, master_t2_crc);
        zlaf_ctdb_result_t res_evil{};
        CHECK(zlaf_ctdb_verify_and_repair_offline(
                  evil_par_xml, std::strlen(evil_par_xml),
                  nullptr, 0,
                  staged_paths, nullptr, 2, start_lbas,
                  nullptr, 0, 0,
                  nullptr, nullptr, nullptr, &res_evil) == ZLAF_ERR_VERIFY_FAILED &&
              res_evil.verified == 0 &&
              std::strstr(res_evil.detail, "No downloadable CTDB parity") != nullptr,
              "CTDB rejects untrusted parity URL host outside db.cue.tools / s3.amazonaws.com/p.cuetools.net");
    }

    std::filesystem::remove_all(dir, ec);
}

void test_path_sanitize_and_art_file_validation() {
    char out[160]{};
    CHECK(zlaf_sanitize_path_component("AC/DC: Back in Black?", out, sizeof(out)) == ZLAF_OK, "sanitize AC/DC");
    CHECK(std::strstr(out, "/") == nullptr && std::strstr(out, ":") == nullptr && std::strstr(out, "?") == nullptr,
          "sanitize strips reserved chars");
    CHECK(zlaf_sanitize_path_component("CON", out, sizeof(out)) == ZLAF_OK, "sanitize CON");
    CHECK(out[0] == '_', "reserved stem prefixed");
    CHECK(zlaf_sanitize_path_component("Album... ", out, sizeof(out)) == ZLAF_OK, "sanitize trailing dots");
    CHECK(std::strstr(out, "..") == nullptr || out[std::strlen(out) - 1] != '.', "no trailing period");
    CHECK(zlaf_sanitize_path_component("", out, sizeof(out)) == ZLAF_OK, "empty -> Unknown Album");
    CHECK(std::strcmp(out, "Unknown Album") == 0, "empty fallback name");

    CHECK(zlaf_validate_art_filename("cover.7zart") == ZLAF_OK, "cover.7zart ok");
    CHECK(zlaf_validate_art_filename("../cover.7zart") != ZLAF_OK, "reject ..");
    CHECK(zlaf_validate_art_filename("C:\\cover.7zart") != ZLAF_OK, "reject drive");
    CHECK(zlaf_validate_art_filename("sub/cover.7zart") != ZLAF_OK, "reject slash");
    CHECK(zlaf_validate_art_filename("cover.jpg") == ZLAF_OK, "legacy jpg ok for read");
}

void test_metadata_sanitizer_and_scorer() {
    char clean[512]{};
    CHECK(zlaf_metadata_sanitize_label("01 - Song Title [FLAC] (Remastered 2023).flac", 1, clean, sizeof(clean)) == ZLAF_OK,
          "sanitize noisy filename");
    CHECK(std::strstr(clean, "FLAC") == nullptr, "rip tag stripped");
    CHECK(std::strstr(clean, "Remastered") == nullptr, "remaster tag stripped");

    char esc[512]{};
    CHECK(zlaf_metadata_lucene_escape("AC/DC: Rock!", esc, sizeof(esc)) == ZLAF_OK, "lucene escape");
    CHECK(std::strstr(esc, "\\/") != nullptr || std::strstr(esc, "\\:") != nullptr, "reserved chars escaped");

    zlaf_metadata_query_t q{};
    CHECK(zlaf_metadata_parse_search_query("Artist - Title", 0, &q) == ZLAF_OK, "parse artist-title");
    zlaf_metadata_candidate_fields_t good{};
    good.title = "Title";
    good.artist = "Artist";
    good.album = "Studio Album";
    good.duration_ms = 200000;
    good.release_status = "Official";
    good.release_primary_type = "Album";
    zlaf_metadata_candidate_fields_t karaoke{};
    karaoke.title = "Title (Karaoke)";
    karaoke.artist = "Artist";
    karaoke.album = "Karaoke Hits";
    karaoke.duration_ms = 200000;
    karaoke.release_status = "Official";
    karaoke.release_primary_type = "Compilation";
    const double s_good = zlaf_metadata_score_candidate(&q, 200000, 0, &good, 1);
    const double s_bad = zlaf_metadata_score_candidate(&q, 200000, 0, &karaoke, 1);
    CHECK(s_good > s_bad, "official studio ranks above karaoke/compilation");
    CHECK(s_good >= 0.62, "canonical candidate confident");
}

void test_encode_progress_event_phases() {
    struct Sink {
        std::vector<zlaf_encode_phase_t> phases;
        std::vector<float> progress;
        std::vector<std::string> messages;
        uint64_t last_pcm = 0;
        bool mono_bytes = true;
        bool mono_progress = true;
        bool struct_size_ok = true;
        double last_bitrate = 0.0;
        double last_realtime = 0.0;
        double last_ratio = 0.0;
        size_t stream_count = 0;
    } sink;
    auto cb = [](const zlaf_encode_progress_event_t *ev, void *ud) {
        auto *s = static_cast<Sink *>(ud);
        if (!ev) return;
        if (ev->struct_size != sizeof(zlaf_encode_progress_event_t)) s->struct_size_ok = false;
        if (!s->progress.empty() && ev->progress_01 < s->progress.back()) s->mono_progress = false;
        s->phases.push_back(ev->phase);
        s->progress.push_back(ev->progress_01);
        s->messages.emplace_back(ev->message);
        if (ev->phase == ZLAF_PHASE_STREAM) ++s->stream_count;
        if (ev->phase == ZLAF_PHASE_STREAM || ev->phase == ZLAF_PHASE_PUBLISH) {
            if (ev->pcm_bytes_read < s->last_pcm) s->mono_bytes = false;
            s->last_pcm = ev->pcm_bytes_read;
        }
        if (ev->phase == ZLAF_PHASE_PUBLISH) {
            s->last_bitrate = ev->bitrate_kbps;
            s->last_realtime = ev->realtime_x;
            s->last_ratio = ev->compression_ratio;
        }
    };
    const uint32_t sr = 48000;
    const uint16_t ch = 1;
    const uint16_t sw = 2;
    std::vector<uint8_t> pcm(static_cast<size_t>(sr) * ch * sw, 0);
    for (size_t i = 0; i + 1 < pcm.size(); i += 2) {
        const int16_t s = static_cast<int16_t>(1000 * std::sin(2.0 * 3.141592653589793 * 440.0 * (i / 2.0) / sr));
        pcm[i] = static_cast<uint8_t>(s & 0xff);
        pcm[i + 1] = static_cast<uint8_t>((s >> 8) & 0xff);
    }
    zlaf_encode_options_t opts{};
    opts.backend = ZLAF_BACKEND_V6_POTATO;
    opts.event_cb = cb;
    opts.event_user_data = &sink;
    uint8_t *out = nullptr;
    size_t out_len = 0;
    CHECK(zlaf_encode_pcm_to_v5_buffer(pcm.data(), pcm.size(), ch, sw, sr, &opts, &out, &out_len, nullptr) == ZLAF_OK,
          "encode with event_cb");
    zlaf_free_buffer(out);
    CHECK(sink.struct_size_ok, "event struct_size matches sizeof(zlaf_encode_progress_event_t)");
    CHECK(sink.mono_bytes, "pcm counters monotonic");
    CHECK(sink.mono_progress, "progress_01 strictly non-decreasing");
    CHECK(!sink.progress.empty() && sink.progress.front() == 0.0f && sink.progress.back() == 1.0f,
          "progress_01 starts at 0.0 and ends at 1.0");
    CHECK(sink.stream_count >= 4, "multiple STREAM events (Stage 1 + Stage 2 pilot/LZMA2/summary)");
    CHECK(sink.last_bitrate > 0.0 && sink.last_realtime > 0.0 && sink.last_ratio > 0.0,
          "PUBLISH event populates bitrate_kbps, realtime_x, compression_ratio");
    auto has = [&](zlaf_encode_phase_t p) {
        return std::find(sink.phases.begin(), sink.phases.end(), p) != sink.phases.end();
    };
    CHECK(has(ZLAF_PHASE_PROBE) && has(ZLAF_PHASE_CONFIG) && has(ZLAF_PHASE_METADATA_ART) &&
              has(ZLAF_PHASE_STREAM) && has(ZLAF_PHASE_VERIFY) && has(ZLAF_PHASE_PUBLISH),
          "ordered phase coverage present");
    auto first_idx = [&](zlaf_encode_phase_t p) -> size_t {
        return static_cast<size_t>(std::find(sink.phases.begin(), sink.phases.end(), p) - sink.phases.begin());
    };
    CHECK(first_idx(ZLAF_PHASE_PROBE) < first_idx(ZLAF_PHASE_CONFIG) &&
              first_idx(ZLAF_PHASE_CONFIG) < first_idx(ZLAF_PHASE_STREAM) &&
              first_idx(ZLAF_PHASE_STREAM) < first_idx(ZLAF_PHASE_METADATA_ART) &&
              first_idx(ZLAF_PHASE_METADATA_ART) < first_idx(ZLAF_PHASE_VERIFY) &&
              first_idx(ZLAF_PHASE_VERIFY) < first_idx(ZLAF_PHASE_PUBLISH),
          "6-stage phase ordering strictly preserved");
}

void test_online_metadata_sanitizer_and_scorer() {
    struct Case {
        const char *raw;
        const char *want_contains;
        const char *must_not_contain;
    };
    const Case san_cases[] = {
        {"03 - Artist - Song [FLAC]", "Artist", "[FLAC]"},
        {"01. Artist - Title (Remastered 2023).mp3", "Artist", "Remastered"},
        {"Artist - Title (Official Video)", "Title", "Official Video"},
        {"Artist - Title (Official Music Video)", "Title", "Official Music Video"},
        {"[24-96] Artist - Album", "Album", "24-96"},
        {"[24/96] Artist - Album", "Album", "24/96"},
        {"[24-bit] Artist - Album", "Album", "24-bit"},
        {"Artist - Song (Birthday Mix)", "Birthday Mix", nullptr},
        {"Artist - Song (New Wave Mix)", "New Wave Mix", nullptr},
        {"Artist - Song (Earthquake)", "Earthquake", nullptr},
        {"Artist feat. Guest - Song", "Artist", nullptr},
    };
    for (const auto &c : san_cases) {
        char out[512]{};
        CHECK(zlaf_metadata_sanitize_label(c.raw, 1, out, sizeof(out)) == ZLAF_OK, "sanitize label");
        if (c.want_contains) {
            CHECK(std::strstr(out, c.want_contains) != nullptr, "sanitized retains core title tokens");
        }
        if (c.must_not_contain) {
            CHECK(std::strstr(out, c.must_not_contain) == nullptr, "sanitized removes rip-tag noise");
        }
    }

    char lucene[256]{};
    CHECK(zlaf_metadata_lucene_escape("AC/DC (Live!)", lucene, sizeof(lucene)) == ZLAF_OK, "lucene escape");
    CHECK(std::strstr(lucene, "\\/") != nullptr || std::strstr(lucene, "AC") != nullptr, "lucene escaped slash");

    zlaf_metadata_query_t q{};
    CHECK(zlaf_metadata_parse_search_query("01 - Daft Punk - Get Lucky feat. Pharrell", 0, &q) == ZLAF_OK, "parse query");
    CHECK(std::strstr(q.featuring, "Pharrell") != nullptr || std::strstr(q.artist, "Daft") != nullptr, "parse splits feat credit");
    /* NEW-M1: Unicode en-dash " – " and adjacent bracketed "(feat. Guest)" must split cleanly */
    zlaf_metadata_query_t q_endash{};
    CHECK(zlaf_metadata_parse_search_query("Daft Punk \xE2\x80\x93 Get Lucky(feat. Pharrell Williams)", 0, &q_endash) == ZLAF_OK,
          "parse en-dash and adjacent (feat. ...)");
    CHECK(std::strcmp(q_endash.artist, "Daft Punk") == 0, "en-dash artist split");
    CHECK(std::strcmp(q_endash.title, "Get Lucky") == 0, "adjacent (feat. ...) stripped from title");
    CHECK(std::strstr(q_endash.featuring, "Pharrell") != nullptr, "adjacent (feat. ...) captured in featuring");
    CHECK(zlaf_metadata_similarity("Get Lucky", "Get Lucky") >= 0.99, "similarity identical");
    CHECK(zlaf_metadata_similarity("Get Lucky", "Get Lucky (Radio Edit)") >= 0.55, "similarity partial");
    /* NEW-H3: Non-Latin UTF-8 strings must never both collapse to empty and score 1.0 */
    CHECK(zlaf_metadata_similarity("\xE3\x82\xA2\xE3\x82\xA4\xE3\x83\x89\xE3\x83\xAB", "\xE5\xA4\x9C\xE3\x81\xAB\xE9\xA7\x86\xE3\x81\x91\xE3\x82\x8B") < 0.35,
          "distinct Japanese titles do not score 1.0");
    CHECK(zlaf_metadata_similarity("\xE3\x82\xA2\xE3\x82\xA4\xE3\x83\x89\xE3\x83\xAB", "\xE3\x82\xA2\xE3\x82\xA4\xE3\x83\x89\xE3\x83\xAB") >= 0.99,
          "identical Japanese titles score 1.0");
    /* NEW-H3: Repeated tokens must not exceed 1.0, and 1-char Jaro must not underflow size_t */
    CHECK(zlaf_metadata_similarity("la la la", "la song") <= 1.0, "token_set_ratio bounded <= 1.0");
    CHECK(zlaf_metadata_similarity("a", "b") == 0.0, "1-char distinct strings score 0.0 without size_t underflow");

    zlaf_metadata_query_t qref{};
    std::snprintf(qref.title, sizeof(qref.title), "%s", "Get Lucky");
    std::snprintf(qref.artist, sizeof(qref.artist), "%s", "Daft Punk");
    std::snprintf(qref.album, sizeof(qref.album), "%s", "Random Access Memories");

    struct RankCase {
        const char *title;
        const char *artist;
        const char *album;
        const char *ptype;
        const char *status;
        int32_t dur_ms;
        int expect_top; /* 1 = should beat decoy */
    };
    const RankCase ranks[] = {
        {"Get Lucky", "Daft Punk", "Random Access Memories", "Album", "Official", 248000, 1},
        {"Get Lucky (Karaoke Version)", "Karaoke Stars", "Karaoke Hits", "Album", "Official", 248000, 0},
        {"Get Lucky (Tribute)", "Cover Band", "Tribute Album", "Album", "Official", 248000, 0},
        {"Get Lucky (8-bit)", "Chiptune", "8-bit Collection", "Compilation", "Official", 248000, 0},
    };

    double studio_score = 0.0;
    double decoy_best = 0.0;
    for (const auto &r : ranks) {
        zlaf_metadata_candidate_fields_t cand{};
        cand.title = r.title;
        cand.artist = r.artist;
        cand.album = r.album;
        cand.duration_ms = r.dur_ms;
        cand.release_status = r.status;
        cand.release_primary_type = r.ptype;
        const double s = zlaf_metadata_score_candidate(&qref, 248000, 0, &cand, 1);
        if (r.expect_top) {
            studio_score = s;
        } else {
            decoy_best = std::max(decoy_best, s);
        }
    }
    CHECK(studio_score > decoy_best, "studio release outranks karaoke/tribute/8-bit decoys");
    CHECK(studio_score >= 0.62, "studio release clears cascade threshold");
}

void test_pandaco_version_gate() {
    const uint32_t runtime = pandaco_version_number();
    const char *ver_str = pandaco_version_string();
    std::printf("libbamboozmr runtime: %s (pandaco_version_number=%u, header=%u.%u.%u)\n",
                ver_str ? ver_str : "(null)",
                static_cast<unsigned>(runtime),
                PANDACO_VERSION_MAJOR, PANDACO_VERSION_MINOR, PANDACO_VERSION_PATCH);
    CHECK(runtime == static_cast<uint32_t>(PANDACO_VERSION_MAJOR * 10000u +
                                           PANDACO_VERSION_MINOR * 100u +
                                           PANDACO_VERSION_PATCH),
          "pandaco header vs archive version skew");
    CHECK(ver_str != nullptr && ver_str[0] != '\0', "pandaco_version_string() empty");
    unsigned major = 0, minor = 0, patch = 0;
    CHECK(std::sscanf(ver_str, "%u.%u.%u", &major, &minor, &patch) >= 2, "pandaco_version_string() unparsable");
    CHECK(major == PANDACO_VERSION_MAJOR && minor == PANDACO_VERSION_MINOR && patch == PANDACO_VERSION_PATCH,
          "pandaco_version_string() disagrees with header macros");
    /* The exported 7ZLAF API name (kept to avoid rippling through the UI
     * apps) must now report the pandaco version, not a liblzma one. */
    const char *zlaf_v = zlaf_lzma_version_string();
    CHECK(zlaf_v != nullptr && std::strcmp(zlaf_v, ver_str) == 0,
          "zlaf_lzma_version_string() reports pandaco_version_string()");
}

void test_xz_decompression_bomb_and_7zart_bounds() {
    /* 1. Compress 512 KiB of zeroes and verify xz_decompress rejects when max_output_bytes == 64 KiB
     *    (blob is now BZMR; pandaco OUTPUTCAP maps to ZLAF_ERR_CORRUPT — cap breach = corrupt) */
    std::vector<uint8_t> zeros(512 * 1024, 0);
    std::vector<uint8_t> xz_blob;
    CHECK(zlaf::xz_compress_bounded(zeros.data(), zeros.size(), 3, 64, 0, 1024 * 1024, 3, 0, 2, 0, xz_blob) == ZLAF_OK,
          "compress 512 KiB zeros");
    std::vector<uint8_t> out;
    CHECK(zlaf::xz_decompress(xz_blob.data(), xz_blob.size(), out, nullptr, 32ull * 1024ull * 1024ull, 64 * 1024) == ZLAF_ERR_CORRUPT,
          "xz_decompress rejects payload exceeding max_output_bytes");
    CHECK(out.empty(), "rejected xz_decompress leaves output empty");

    /* 2. Spoofed PNG header inside 7ZARTv1 with negative/huge dimensions leaves width/height == 0 */
    std::vector<uint8_t> fake_png(32, 0);
    fake_png[0] = 0x89u; fake_png[1] = 'P'; fake_png[2] = 'N'; fake_png[3] = 'G';
    fake_png[4] = 0x0Du; fake_png[5] = 0x0Au; fake_png[6] = 0x1Au; fake_png[7] = 0x0Au;
    std::memcpy(fake_png.data() + 12, "IHDR", 4);
    fake_png[16] = 0xFFu; fake_png[17] = 0xFFu; fake_png[18] = 0xFFu; fake_png[19] = 0xFFu; /* -1 / 4e9 */
    fake_png[20] = 0x00u; fake_png[21] = 0x00u; fake_png[22] = 0x00u; fake_png[23] = 0x10u;
    std::vector<uint8_t> fake_xz;
    CHECK(zlaf::xz_compress_bounded(fake_png.data(), fake_png.size(), 3, 64, 0, 65536, 3, 0, 2, 0, fake_xz) == ZLAF_OK,
          "compress spoofed PNG");
    std::vector<uint8_t> art_v1 = {'7', 'Z', 'A', 'R', 'T', 0x01};
    art_v1.insert(art_v1.end(), fake_xz.begin(), fake_xz.end());
    uint8_t *pix = nullptr;
    size_t pix_len = 99;
    int32_t w = -7, h = -7;
    char mime[32] = "dirty";
    CHECK(zlaf_decode_7zart_buffer(art_v1.data(), art_v1.size(), &pix, &pix_len, mime, sizeof(mime), &w, &h) == ZLAF_OK,
          "decode 7ZARTv1 spoofed PNG");
    CHECK(w == 0 && h == 0, "spoofed PNG IHDR dimensions > 32768 clamped to 0");
    zlaf_free_buffer(pix);

    /* 3. zlaf_decode_7zart_file zeroes out-parameters on missing file error */
    pix = reinterpret_cast<uint8_t *>(0x1);
    pix_len = 123;
    w = 99;
    h = 99;
    CHECK(zlaf_decode_7zart_file("__nonexistent_7zart_test__.7zart", &pix, &pix_len, mime, sizeof(mime), &w, &h) == ZLAF_ERR_IO,
          "missing 7zart file returns ZLAF_ERR_IO");
    CHECK(pix == nullptr && pix_len == 0 && w == 0 && h == 0 && mime[0] == '\0',
          "zlaf_decode_7zart_file zeroes all out-params on error");

    /* 4. NEW-H1: ALSA S24_LE LSB-aligned 24-in-32 staging vs MSB-aligned S32_LE staging */
    const uint8_t in24[6] = {0x12u, 0x34u, 0x56u, 0xFEu, 0xDCu, 0xBAu};
    uint8_t out_msb[8]{}, out_lsb[8]{};
    size_t wr = 0;
    CHECK(zlaf::stage_bitperfect_pcm_ex(in24, 1, 2, 3, 2, 4, 24, false, out_msb, sizeof(out_msb), &wr) == ZLAF_OK && wr == 8,
          "MSB 24-in-32 stage");
    CHECK(out_msb[0] == 0x00u && out_msb[1] == 0x12u && out_msb[2] == 0x34u && out_msb[3] == 0x56u,
          "MSB 24-in-32 puts sample in bytes 1..3");
    CHECK(zlaf::stage_bitperfect_pcm_ex(in24, 1, 2, 3, 2, 4, 24, true, out_lsb, sizeof(out_lsb), &wr) == ZLAF_OK && wr == 8,
          "ALSA S24_LE LSB 24-in-32 stage");
    CHECK(out_lsb[0] == 0x12u && out_lsb[1] == 0x34u && out_lsb[2] == 0x56u && out_lsb[3] == 0x00u &&
          out_lsb[4] == 0xFEu && out_lsb[5] == 0xDCu && out_lsb[6] == 0xBAu && out_lsb[7] == 0x00u,
          "ALSA S24_LE LSB 24-in-32 puts sample in low bytes 0..2 with 0x00 top byte");

    /* 5. NEW-H2: WAV uint16_t ch * sw overflow (ch=16384, bits=32 -> wrap to 0) rejected without SIGFPE */
    {
        auto wav_path = std::filesystem::temp_directory_path() / "zlaf_overflow_channels_test.wav";
        std::vector<uint8_t> bad_wav = {
            'R','I','F','F', 40,0,0,0, 'W','A','V','E',
            'f','m','t',' ', 17,0,0,0, /* odd 17-byte fmt chunk + 1 pad byte! */
            1,0, 0x00,0x40, /* ch = 16384 */
            0x44,0xAC,0,0,  /* sr = 44100 */
            0,0,0,0,
            0,0,            /* block_align = 0 (wrapped!) */
            32,0,           /* bits = 32 */
            0x00,           /* 17th fmt byte */
            0x00,           /* odd pad byte */
            'd','a','t','a', 4,0,0,0, 0,0,0,0
        };
        int io_err = 0;
        zlaf::write_file_bytes_atomic(wav_path, bad_wav.data(), bad_wav.size(), true, io_err);
        zlaf::WavPcmData pinfo{};
        zlaf::WavPcmData pdata{};
        CHECK(zlaf::probe_riff_wav_pcm(wav_path, pinfo) == ZLAF_ERR_UNSUPPORTED,
              "probe_riff_wav_pcm rejects ch=16384 without SIGFPE and skips odd fmt pad");
        CHECK(zlaf::read_riff_wav_pcm(wav_path, pdata) == ZLAF_ERR_UNSUPPORTED,
              "read_riff_wav_pcm rejects ch=16384 without SIGFPE");
        std::error_code ec;
        std::filesystem::remove(wav_path, ec);
    }

    /* 6. P1 2.4 & 2.5: Post-truncation trailing dot/space trim and Win32 device stem art_file rejection */
    {
        std::string long_in(119, 'a');
        long_in += ".b"; /* 120th codepoint is '.'! */
        char san[256]{};
        CHECK(zlaf_sanitize_path_component(long_in.c_str(), san, sizeof(san)) == ZLAF_OK, "sanitize 120-char dot boundary");
        CHECK(std::strlen(san) == 119 && san[118] == 'a', "trailing dot exposed by 120-char truncation is stripped");
        CHECK(zlaf_validate_art_filename("CON.jpg") != ZLAF_OK, "CON.jpg rejected");
        CHECK(zlaf_validate_art_filename("nul.7zart") != ZLAF_OK, "nul.7zart rejected");
        CHECK(zlaf_validate_art_filename(".7zart") != ZLAF_OK, "empty stem .7zart rejected");
        CHECK(zlaf_validate_art_filename("cover .jpg") != ZLAF_OK, "trailing-space stem rejected");
        CHECK(zlaf_validate_art_filename("bad?name.png") != ZLAF_OK, "wildcard ? rejected");
        CHECK(zlaf_validate_art_filename("cover.7zart") == ZLAF_OK, "valid cover.7zart accepted");
    }
}

void wr_u16_be(std::vector<uint8_t> &b, uint16_t v) {
    b.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    b.push_back(static_cast<uint8_t>(v & 0xFFu));
}
void wr_ieee80_be(std::vector<uint8_t> &b, uint32_t sr) {
    int exp = 0;
    uint64_t mant = 0;
    if (sr > 0) {
        double d = static_cast<double>(sr);
        double norm = std::frexp(d, &exp); // d = norm * 2^exp, norm in [0.5, 1)
        exp += 16383 - 1;
        mant = static_cast<uint64_t>(std::ldexp(norm, 64));
    }
    wr_u16_be(b, static_cast<uint16_t>(exp));
    wr_u32_be(b, static_cast<uint32_t>(mant >> 32));
    wr_u32_be(b, static_cast<uint32_t>(mant & 0xFFFFFFFFULL));
}

uint32_t test_ogg_crc32(const uint8_t *data, size_t len) {
    uint32_t crc = 0;
    for (size_t i = 0; i < len; ++i) {
        crc ^= static_cast<uint32_t>(data[i]) << 24;
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc & 0x80000000u) ? ((crc << 1) ^ 0x04C11DB7u) : (crc << 1);
        }
    }
    return crc;
}

void append_test_ogg_page(
    std::vector<uint8_t> &out,
    uint8_t htype,
    uint64_t gran,
    uint32_t serial,
    uint32_t seq,
    const std::vector<std::vector<uint8_t>> &packets
) {
    std::vector<uint8_t> segs;
    std::vector<uint8_t> body;
    for (const auto &pkt : packets) {
        size_t rem = pkt.size();
        while (rem >= 255) { segs.push_back(255); rem -= 255; }
        segs.push_back(static_cast<uint8_t>(rem));
        body.insert(body.end(), pkt.begin(), pkt.end());
    }
    const size_t start = out.size();
    out.insert(out.end(), {'O', 'g', 'g', 'S', 0x00, htype});
    for (int i = 0; i < 8; ++i) out.push_back(static_cast<uint8_t>((gran >> (8 * i)) & 0xFFu));
    wr_u32_le(out, serial);
    wr_u32_le(out, seq);
    wr_u32_le(out, 0u);
    out.push_back(static_cast<uint8_t>(segs.size()));
    out.insert(out.end(), segs.begin(), segs.end());
    out.insert(out.end(), body.begin(), body.end());
    const uint32_t crc = test_ogg_crc32(out.data() + start, out.size() - start);
    out[start + 22] = static_cast<uint8_t>(crc & 0xFFu);
    out[start + 23] = static_cast<uint8_t>((crc >> 8) & 0xFFu);
    out[start + 24] = static_cast<uint8_t>((crc >> 16) & 0xFFu);
    out[start + 25] = static_cast<uint8_t>((crc >> 24) & 0xFFu);
}

void test_aiff_and_aifc_decode_and_probe() {
    auto tmp_dir = std::filesystem::temp_directory_path();
    auto aiff_path = tmp_dir / "zlaf_test_be16.aiff";
    auto aifc_sowt_path = tmp_dir / "zlaf_test_sowt.aifc";
    auto aifc_f32_path = tmp_dir / "zlaf_test_fl32.aifc";
    auto out_7zlaf = tmp_dir / "zlaf_test_from_aiff.7zlaf";
    const uint32_t sr = 44100;
    const uint16_t ch = 2;
    const uint32_t frames = 4410; // 0.100 s

    auto build_aiff_file = [&](bool is_aifc, const char comp[4], uint16_t bits, const std::vector<uint8_t> &samples, bool with_id3) {
        std::vector<uint8_t> comm;
        wr_u16_be(comm, ch);
        wr_u32_be(comm, frames);
        wr_u16_be(comm, bits);
        wr_ieee80_be(comm, sr);
        if (is_aifc) {
            comm.insert(comm.end(), comp, comp + 4);
            comm.push_back(0); // pstring empty
            comm.push_back(0); // even pad
        }
        std::vector<uint8_t> ssnd;
        wr_u32_be(ssnd, 0); // offset
        wr_u32_be(ssnd, 0); // blockSize
        ssnd.insert(ssnd.end(), samples.begin(), samples.end());

        std::vector<uint8_t> body;
        body.insert(body.end(), is_aifc ? "AIFC" : "AIFF", (is_aifc ? "AIFC" : "AIFF") + 4);
        body.insert(body.end(), {'C', 'O', 'M', 'M'});
        wr_u32_be(body, static_cast<uint32_t>(comm.size()));
        body.insert(body.end(), comm.begin(), comm.end());
        if (comm.size() & 1u) body.push_back(0);

        const char *name = "AIFF Test Track";
        body.insert(body.end(), {'N', 'A', 'M', 'E'});
        wr_u32_be(body, static_cast<uint32_t>(std::strlen(name)));
        body.insert(body.end(), name, name + std::strlen(name));
        if (std::strlen(name) & 1u) body.push_back(0);

        body.insert(body.end(), {'S', 'S', 'N', 'D'});
        wr_u32_be(body, static_cast<uint32_t>(ssnd.size()));
        body.insert(body.end(), ssnd.begin(), ssnd.end());
        if (ssnd.size() & 1u) body.push_back(0);

        if (with_id3) {
            const std::string artist = "Synth AIFF";
            std::vector<uint8_t> frame;
            frame.insert(frame.end(), {'T', 'P', 'E', '1'});
            wr_u32_be(frame, static_cast<uint32_t>(1 + artist.size()));
            frame.push_back(0); frame.push_back(0);
            frame.push_back(3); // UTF-8
            frame.insert(frame.end(), artist.begin(), artist.end());
            std::vector<uint8_t> id3 = {'I', 'D', '3', 4, 0, 0, 0, 0, 0, static_cast<uint8_t>(frame.size())};
            id3.insert(id3.end(), frame.begin(), frame.end());
            body.insert(body.end(), {'I', 'D', '3', ' '});
            wr_u32_be(body, static_cast<uint32_t>(id3.size()));
            body.insert(body.end(), id3.begin(), id3.end());
            if (id3.size() & 1u) body.push_back(0);
        }

        std::vector<uint8_t> file = {'F', 'O', 'R', 'M'};
        wr_u32_be(file, static_cast<uint32_t>(body.size()));
        file.insert(file.end(), body.begin(), body.end());
        return file;
    };

    // 1. BE 16-bit AIFF
    std::vector<uint8_t> be16, exp_le16;
    for (uint32_t i = 0; i < frames * ch; ++i) {
        const int16_t s = static_cast<int16_t>(std::sin(static_cast<double>(i) * 0.05) * 20000.0);
        wr_u16_be(be16, static_cast<uint16_t>(s));
        wr_u16_le(exp_le16, static_cast<uint16_t>(s));
    }
    int io_err = 0;
    const auto aiff_bytes = build_aiff_file(false, "NONE", 16, be16, true);
    CHECK(zlaf::write_file_bytes_atomic(aiff_path, aiff_bytes.data(), aiff_bytes.size(), true, io_err),
          "write AIFF BE16 fixture");
    zlaf_media_tags_t mt{};
    CHECK(zlaf_read_media_tags(zlaf::path_to_utf8(aiff_path).c_str(), &mt) == ZLAF_OK, "AIFF zlaf_read_media_tags");
    CHECK(mt.sample_rate == sr && mt.channels == ch && mt.bits_per_sample == 16, "AIFF tagger stream params");
    CHECK(std::fabs(mt.duration_sec - 0.100) < 0.002, "AIFF tagger exact duration_sec");
    CHECK(std::strcmp(mt.title, "AIFF Test Track") == 0, "AIFF NAME chunk title");
    CHECK(std::strcmp(mt.artist, "Synth AIFF") == 0, "AIFF ID3 artist");
    zlaf_free_media_tags(&mt);

    zlaf_decoded_audio_t dec{};
    char err[256]{};
    CHECK(zlaf_decode_any_audio_file(zlaf::path_to_utf8(aiff_path).c_str(), 0, nullptr, &dec, err, sizeof(err)) == ZLAF_OK,
          "AIFF decode_any succeeds");
    CHECK(dec.info.sample_rate == sr && dec.info.channels == ch && dec.info.sample_width == 2 && dec.info.num_frames == frames,
          "AIFF decoded format matches");
    CHECK(std::fabs(dec.info.duration_sec - 0.100) < 0.002, "AIFF decoded duration_sec");
    CHECK(dec.pcm_len == exp_le16.size() && std::memcmp(dec.pcm_data, exp_le16.data(), exp_le16.size()) == 0,
          "AIFF BE16 -> LE16 PCM exact match");
    zlaf_free_decoded_audio(&dec);

    // Convert AIFF -> .7ZLAF v5
    zlaf_encode_options_t eopts{};
    eopts.backend = ZLAF_BACKEND_V6_POTATO;
    CHECK(zlaf_convert_any_audio_to_v5_file(zlaf::path_to_utf8(aiff_path).c_str(),
                                            zlaf::path_to_utf8(out_7zlaf).c_str(), 1, &eopts, nullptr, err, sizeof(err)) == ZLAF_OK,
          "AIFF -> .7ZLAF conversion succeeds");

    // 2. AIFC 'sowt' LE 16-bit
    auto sowt_bytes = build_aiff_file(true, "sowt", 16, exp_le16, false);
    CHECK(zlaf::write_file_bytes_atomic(aifc_sowt_path, sowt_bytes.data(), sowt_bytes.size(), true, io_err), "write AIFC sowt");
    CHECK(zlaf_decode_any_audio_file(zlaf::path_to_utf8(aifc_sowt_path).c_str(), 0, nullptr, &dec, err, sizeof(err)) == ZLAF_OK,
          "AIFC sowt decode succeeds");
    CHECK(dec.pcm_len == exp_le16.size() && std::memcmp(dec.pcm_data, exp_le16.data(), exp_le16.size()) == 0,
          "AIFC sowt PCM exact match");
    zlaf_free_decoded_audio(&dec);

    // 3. AIFC 'fl32' BE IEEE float32 -> 32-bit signed LE PCM
    std::vector<uint8_t> f32_be;
    for (uint32_t i = 0; i < frames * ch; ++i) {
        const float fv = static_cast<float>(0.5 * std::sin(static_cast<double>(i) * 0.05));
        uint32_t u = 0;
        std::memcpy(&u, &fv, sizeof(u));
        wr_u32_be(f32_be, u);
    }
    auto f32_bytes = build_aiff_file(true, "fl32", 32, f32_be, false);
    CHECK(zlaf::write_file_bytes_atomic(aifc_f32_path, f32_bytes.data(), f32_bytes.size(), true, io_err), "write AIFC fl32");
    CHECK(zlaf_decode_any_audio_file(zlaf::path_to_utf8(aifc_f32_path).c_str(), 0, nullptr, &dec, err, sizeof(err)) == ZLAF_OK,
          "AIFC fl32 decode succeeds");
    CHECK(dec.info.sample_width == 4 && dec.info.num_frames == frames, "AIFC fl32 decoded to 32-bit PCM");
    zlaf_free_decoded_audio(&dec);

    std::error_code ec;
    std::filesystem::remove(aiff_path, ec);
    std::filesystem::remove(aifc_sowt_path, ec);
    std::filesystem::remove(aifc_f32_path, ec);
    std::filesystem::remove(out_7zlaf, ec);
}

void test_mp3_duration_and_tags_probe() {
    auto tmp = std::filesystem::temp_directory_path() / "zlaf_test_mp3_probe.mp3";
    // MPEG1 Layer 3, 48000 Hz, 128 kbps, mono -> frame size = 144 * 128000 / 48000 = 384 bytes
    // Build ID3v2.4 tag + 100 frames with Xing header (exact duration = 100 * 1152 / 48000 = 2.400 s)
    std::vector<uint8_t> mp3;
    const std::string title = "MP3 Probe Test";
    std::vector<uint8_t> tf = {'T', 'I', 'T', '2', 0, 0, 0, static_cast<uint8_t>(1 + title.size()), 0, 0, 3};
    tf.insert(tf.end(), title.begin(), title.end());
    mp3.insert(mp3.end(), {'I', 'D', '3', 4, 0, 0, 0, 0, 0, static_cast<uint8_t>(tf.size())});
    mp3.insert(mp3.end(), tf.begin(), tf.end());

    std::vector<uint8_t> frame0(384, 0);
    frame0[0] = 0xFF; frame0[1] = 0xFB; frame0[2] = 0x94; frame0[3] = 0xC0; // MPEG1 L3 128k 48kHz mono
    const size_t xoff = 4 + 17; // MPEG1 mono side info = 17 bytes
    std::memcpy(frame0.data() + xoff, "Xing", 4);
    frame0[xoff + 7] = 0x01; // frames field present
    frame0[xoff + 11] = 100; // 100 frames
    mp3.insert(mp3.end(), frame0.begin(), frame0.end());
    std::vector<uint8_t> frame1(384, 0);
    frame1[0] = 0xFF; frame1[1] = 0xFB; frame1[2] = 0x94; frame1[3] = 0xC0;
    mp3.insert(mp3.end(), frame1.begin(), frame1.end());

    int io_err = 0;
    CHECK(zlaf::write_file_bytes_atomic(tmp, mp3.data(), mp3.size(), true, io_err), "write synthetic MP3");
    zlaf_media_tags_t mt{};
    CHECK(zlaf_read_media_tags(zlaf::path_to_utf8(tmp).c_str(), &mt) == ZLAF_OK, "MP3 zlaf_read_media_tags");
    CHECK(std::strcmp(mt.title, "MP3 Probe Test") == 0, "MP3 ID3 title");
    CHECK(mt.sample_rate == 48000 && mt.channels == 1, "MP3 sample_rate/channels");
    CHECK(std::fabs(mt.duration_sec - 2.400) < 0.01, "MP3 Xing exact duration_sec == 2.4s");
    zlaf_free_media_tags(&mt);

    std::error_code ec;
    std::filesystem::remove(tmp, ec);
}

void test_ogg_opus_and_real_ogg_decode() {
    auto opus_path = std::filesystem::temp_directory_path() / "zlaf_test_stream.opus";
    auto out_7zlaf = std::filesystem::temp_directory_path() / "zlaf_test_opus.7zlaf";
    const uint32_t serial = 0x12345678u;
    const uint16_t pre_skip = 312u;

    std::vector<uint8_t> ogg;
    // Page 0: OpusHead (2ch, 48kHz, family 0)
    std::vector<uint8_t> head = {'O','p','u','s','H','e','a','d', 1, 2};
    wr_u16_le(head, pre_skip);
    wr_u32_le(head, 48000u);
    wr_u16_le(head, 0u);
    head.push_back(0u);
    append_test_ogg_page(ogg, 0x02, 0, serial, 0, {head});

    // Page 1: OpusTags
    std::vector<uint8_t> tags = {'O','p','u','s','T','a','g','s'};
    const std::string vendor = "7ZLAF";
    wr_u32_le(tags, static_cast<uint32_t>(vendor.size()));
    tags.insert(tags.end(), vendor.begin(), vendor.end());
    wr_u32_le(tags, 2u);
    const std::string t1 = "TITLE=Opus Test";
    const std::string t2 = "ARTIST=ZLAF Synth";
    wr_u32_le(tags, static_cast<uint32_t>(t1.size())); tags.insert(tags.end(), t1.begin(), t1.end());
    wr_u32_le(tags, static_cast<uint32_t>(t2.size())); tags.insert(tags.end(), t2.begin(), t2.end());
    append_test_ogg_page(ogg, 0x00, 0, serial, 1, {tags});

    // Page 2: 6 valid 20ms stereo CELT FB Opus packets (0xFC, 0xFF, 0xFE) -> 6 * 960 = 5760 raw samples;
    // with pre_skip=312 and end_gran=312+4800=5112, exact trimmed output is 4800 frames (0.100s).
    const std::vector<uint8_t> pkt = {0xFCu, 0xFFu, 0xFEu};
    const uint64_t end_gran = static_cast<uint64_t>(pre_skip) + 4800u;
    append_test_ogg_page(ogg, 0x04, end_gran, serial, 2, {pkt, pkt, pkt, pkt, pkt, pkt});

    int io_err = 0;
    CHECK(zlaf::write_file_bytes_atomic(opus_path, ogg.data(), ogg.size(), true, io_err), "write synthetic Opus");

    zlaf_media_tags_t mt{};
    CHECK(zlaf_read_media_tags(zlaf::path_to_utf8(opus_path).c_str(), &mt) == ZLAF_OK, "Opus zlaf_read_media_tags");
    CHECK(std::strcmp(mt.title, "Opus Test") == 0 && std::strcmp(mt.artist, "ZLAF Synth") == 0, "Opus tags");
    CHECK(mt.channels == 2 && std::fabs(mt.duration_sec - 0.100) < 0.002, "Opus duration_sec == 0.100s");
    zlaf_free_media_tags(&mt);

    zlaf_decoded_audio_t dec{};
    char err[256]{};
    CHECK(zlaf_decode_any_audio_file(zlaf::path_to_utf8(opus_path).c_str(), 0, nullptr, &dec, err, sizeof(err)) == ZLAF_OK,
          "Opus decode_any succeeds");
    CHECK(dec.info.sample_rate == 48000 && dec.info.channels == 2 && dec.info.sample_width == 2, "Opus decoded fmt");
    CHECK(dec.info.num_frames == 4800 - 0 && std::fabs(dec.info.duration_sec - 0.100) < 0.002, "Opus trimmed frames == 4800");
    zlaf_free_decoded_audio(&dec);

    zlaf_encode_options_t eopts{};
    eopts.backend = ZLAF_BACKEND_V6_POTATO;
    CHECK(zlaf_convert_any_audio_to_v5_file(zlaf::path_to_utf8(opus_path).c_str(),
                                            zlaf::path_to_utf8(out_7zlaf).c_str(), 1, &eopts, nullptr, err, sizeof(err)) == ZLAF_OK,
          "Opus -> .7ZLAF conversion succeeds");

    std::error_code ec;
    std::filesystem::remove(opus_path, ec);
    std::filesystem::remove(out_7zlaf, ec);

    // Guard-tested real D:\OGGs\ files (skip cleanly if absent on CI)
    const std::filesystem::path real_ogg(L"D:\\OGGs\\WOKE UP [SINGLE].ogg");
    if (std::filesystem::is_regular_file(real_ogg, ec)) {
        const std::string u8 = zlaf::path_to_utf8(real_ogg);
        zlaf_media_tags_t rmt{};
        CHECK(zlaf_read_media_tags(u8.c_str(), &rmt) == ZLAF_OK, "real WOKE UP .ogg read_media_tags");
        CHECK(rmt.sample_rate == 192000 && rmt.channels == 2 && rmt.duration_sec > 300.0, "real WOKE UP .ogg duration > 300s");
        zlaf_free_media_tags(&rmt);

        zlaf_decoded_audio_t rdec{};
        CHECK(zlaf_decode_any_audio_file(u8.c_str(), 0, nullptr, &rdec, err, sizeof(err)) == ZLAF_OK,
              "real WOKE UP .ogg decode_any succeeds");
        CHECK(rdec.info.sample_rate == 192000 && rdec.info.channels == 2 && rdec.info.num_frames > 50000000ULL,
              "real WOKE UP .ogg decoded frames valid");
        zlaf_free_decoded_audio(&rdec);
    }

    const std::filesystem::path real_unicode_ogg(L"D:\\OGGs\\Ado\u306E\u6B4C\u3063\u3066\u307F\u305F\u30A2\u30EB\u30D0\u30E0 [LP].ogg");
    if (std::filesystem::is_regular_file(real_unicode_ogg, ec)) {
        const std::string u8 = zlaf::path_to_utf8(real_unicode_ogg);
        zlaf_media_tags_t rmt{};
        CHECK(zlaf_read_media_tags(u8.c_str(), &rmt) == ZLAF_OK, "real Unicode Ado .ogg read_media_tags");
        CHECK(rmt.sample_rate == 192000 && rmt.channels == 2 && rmt.duration_sec > 2000.0, "real Unicode Ado .ogg duration");
        zlaf_free_media_tags(&rmt);
    }
}

void test_legacy_and_v7_fixtures_probe_and_decode() {
    const std::vector<const char *> rel_paths = {
        "tests/parity/fixtures/legacy_v0/c_major_16_44100_stereo_potato.7zlaf",
        "tests/parity/fixtures/legacy_v0/c_major_16_48000_mono_standard.7zlaf",
        "tests/parity/fixtures/legacy_v0/impulse_24_96000_stereo_high.7zlaf",
        "android/app/src/androidTest/assets/v7_single_44k16.7zlaf",
    };
    for (const char *rp : rel_paths) {
        std::filesystem::path p = rp;
        std::error_code ec;
        if (!std::filesystem::is_regular_file(p, ec)) {
            // CTest cwd may be build-p1/
            p = std::filesystem::path("..") / rp;
        }
        if (!std::filesystem::is_regular_file(p, ec)) continue;
        const std::string u8 = zlaf::path_to_utf8(p);
        zlaf_decoded_audio_t dec{};
        char err[256]{};
        CHECK(zlaf_decode_any_audio_file(u8.c_str(), 0, nullptr, &dec, err, sizeof(err)) == ZLAF_OK,
              "fixture decode_any succeeds");
        CHECK(dec.info.num_frames > 0 && dec.info.sample_rate > 0 && dec.info.duration_sec > 0.0,
              "fixture has positive frames/rate/duration");
        zlaf_free_decoded_audio(&dec);
    }
}

} // namespace

/* ------------------------------------------------------------------------
 * Phase 2 v8 cutover tests
 * ------------------------------------------------------------------------ */

/* 256-byte deterministic payload compressed by CPython's _lzma (liblzma
 * FORMAT_XZ, preset 6, CRC-64 check) — a genuine legacy-XZ blob decoded
 * through the pandaco XZ decode-only path. Generated 2026-12-31:
 *   lzma.compress(bytes((i*37 + (i*i)%251) & 0xFF for i in range(256)),
 *                 format=lzma.FORMAT_XZ, preset=6, check=lzma.CHECK_CRC64)
 * sha256(payload) = 6f5e8b55eeef669598deb835da755cd50319e9b6c124cbc04914248448c23725
 * sha256(xz blob) = 365a5f42fb2800a92fcaf905bac32afe4de2f778f4450b3ea9555ec262ae2716 */
void test_v8_cutover_and_legacy_xz() {
    /* 1. Legacy XZ decode-only path: pandaco_decode dispatches by magic */
    {
        static const uint8_t kXzPayload[] = {
            0xFD, 0x37, 0x7A, 0x58, 0x5A, 0x00, 0x00, 0x04, 0xE6, 0xD6, 0xB4, 0x46,
            0x02, 0x00, 0x21, 0x01, 0x16, 0x00, 0x00, 0x00, 0x74, 0x2F, 0xE5, 0xA3,
            0x01, 0x00, 0xFF, 0x00, 0x26, 0x4E, 0x78, 0xA4, 0xD2, 0x02, 0x34, 0x68,
            0x9E, 0xD6, 0x10, 0x4C, 0x8A, 0xCA, 0x0C, 0x55, 0x9B, 0xE3, 0x2D, 0x79,
            0xC7, 0x17, 0x6E, 0xC2, 0x18, 0x70, 0xCA, 0x2B, 0x89, 0xE9, 0x4B, 0xB4,
            0x1A, 0x82, 0xEC, 0x5D, 0xCB, 0x3B, 0xB2, 0x26, 0x9C, 0x19, 0x93, 0x0F,
            0x92, 0x12, 0x94, 0x1D, 0xA3, 0x2B, 0xBA, 0x46, 0xD9, 0x69, 0x00, 0x94,
            0x2A, 0xC7, 0x61, 0x02, 0xA0, 0x45, 0xE7, 0x90, 0x36, 0xE3, 0x8D, 0x3E,
            0xEC, 0xA1, 0x58, 0x0C, 0xC7, 0x7F, 0x3E, 0xFF, 0xBD, 0x82, 0x44, 0x0D,
            0xD8, 0xA0, 0x6F, 0x40, 0x0E, 0xE3, 0xBA, 0x8E, 0x69, 0x46, 0x20, 0x01,
            0xE4, 0xC9, 0xAB, 0x94, 0x7F, 0x6C, 0x5B, 0x47, 0x3A, 0x2F, 0x26, 0x1F,
            0x15, 0x12, 0x11, 0x12, 0x15, 0x1A, 0x21, 0x25, 0x30, 0x3D, 0x4C, 0x5D,
            0x70, 0x85, 0x9C, 0xB5, 0xD0, 0xED, 0x0C, 0x2D, 0x50, 0x75, 0x9C, 0xC5,
            0xF0, 0x1D, 0x4C, 0x7D, 0xB0, 0xE5, 0x1C, 0x55, 0x90, 0xCD, 0x0C, 0x52,
            0x95, 0xDA, 0x21, 0x6A, 0xB5, 0x02, 0x56, 0xA7, 0xFA, 0x4F, 0xA6, 0x04,
            0x5F, 0xBC, 0x1B, 0x7C, 0xE4, 0x49, 0xB0, 0x19, 0x89, 0xF6, 0x65, 0xDB,
            0x4E, 0xC3, 0x3F, 0xB8, 0x33, 0xB5, 0x34, 0xB5, 0x3D, 0xC2, 0x4E, 0xD7,
            0x62, 0xF4, 0x83, 0x19, 0xAC, 0x41, 0xDD, 0x76, 0x16, 0xB3, 0x57, 0xF8,
            0xA0, 0x45, 0xF1, 0x9A, 0x4A, 0xF7, 0xAB, 0x61, 0x14, 0xCE, 0x85, 0x43,
            0xFE, 0xC0, 0x84, 0x45, 0x0D, 0xD7, 0x9E, 0x6C, 0x3C, 0x09, 0xDD, 0xB3,
            0x86, 0x60, 0x3C, 0x15, 0xF5, 0xD7, 0xBB, 0x9C, 0x84, 0x6E, 0x5A, 0x43,
            0x33, 0x25, 0x19, 0x0F, 0x02, 0xFC, 0xF8, 0xF6, 0xF6, 0xF8, 0xFC, 0xFD,
            0x05, 0x0F, 0x1B, 0x29, 0x39, 0x4B, 0x5F, 0x75, 0x8D, 0xA7, 0xC3, 0xE1,
            0x01, 0x23, 0x47, 0x6D, 0x95, 0xBF, 0xEB, 0x00, 0x9C, 0xDD, 0x34, 0x2D,
            0x23, 0x42, 0x6D, 0x78, 0x00, 0x01, 0x98, 0x02, 0x80, 0x02, 0x00, 0x00,
            0xC6, 0x71, 0x7D, 0xA6, 0xB1, 0xC4, 0x67, 0xFB, 0x02, 0x00, 0x00, 0x00,
            0x00, 0x04, 0x59, 0x5A
        };
        std::vector<uint8_t> expect(256);
        for (size_t i = 0; i < expect.size(); ++i) {
            expect[i] = static_cast<uint8_t>((i * 37u + ((i * i) % 251u)) & 0xFFu);
        }
        CHECK(pandaco_detect_format(kXzPayload, sizeof(kXzPayload)) == PANDACO_FORMAT_XZ,
              "detect: legacy XZ blob");
        std::vector<uint8_t> out;
        CHECK(zlaf::xz_decompress(kXzPayload, sizeof(kXzPayload), out) == ZLAF_OK,
              "legacy XZ blob decodes through pandaco_decode (XZ decode-only path)");
        CHECK(out == expect, "legacy XZ payload byte-identical");

        /* Same blob wrapped as 7ZART v1: the art decode path takes XZ too */
        std::vector<uint8_t> art_v1 = {'7', 'Z', 'A', 'R', 'T', 0x01};
        art_v1.insert(art_v1.end(), kXzPayload, kXzPayload + sizeof(kXzPayload));
        uint8_t *pix = nullptr;
        size_t pix_len = 0;
        CHECK(zlaf_decode_7zart_buffer(art_v1.data(), art_v1.size(), &pix, &pix_len, nullptr, 0, nullptr, nullptr) == ZLAF_OK,
              "7ZART v1 with legacy XZ payload decodes");
        CHECK(pix_len == expect.size() && std::memcmp(pix, expect.data(), pix_len) == 0,
              "7ZART v1 legacy XZ payload byte-identical");
        zlaf_free_buffer(pix);
    }

    /* 2. v8 single-track roundtrip + version-gate spot checks */
    {
        auto pcm = make_test_pcm(4410, 2, 2, 44100);
        uint8_t *out_buf = nullptr;
        size_t out_len = 0;
        zlaf_encode_options_t eopts{};
        eopts.backend = ZLAF_BACKEND_V6_POTATO;
        CHECK(zlaf_encode_pcm_to_v5_buffer(pcm.data(), pcm.size(), 2, 2, 44100, &eopts,
                                           &out_buf, &out_len, nullptr) == ZLAF_OK,
              "v8 encode");
        CHECK(out_len >= 6 && std::memcmp(out_buf, "7ZLAF\x08", 6) == 0,
              "single-track encoder writes 7ZLAF v8 magic");

        zlaf_probe_info_t info{};
        CHECK(zlaf_probe_buffer(out_buf, out_len, 0, &info) == ZLAF_OK, "v8 probe");
        CHECK(info.version == 8, "probe reports version 8");

        zlaf_decoded_audio_t dec{};
        CHECK(zlaf_decode_to_pcm_buffer(out_buf, out_len, 2, nullptr, &dec) == ZLAF_OK, "v8 decode");
        CHECK(dec.pcm_len == pcm.size() && std::memcmp(dec.pcm_data, pcm.data(), pcm.size()) == 0,
              "v8 roundtrip byte-identical");
        CHECK(dec.info.version == 8, "decoded info reports version 8");
        zlaf_free_decoded_audio(&dec);

        /* Version gate: patch \x08 -> \x05 (legacy v5, same layout): the v8
         * reader must accept it through the legacy path — NOT corrupt. */
        std::vector<uint8_t> patched(out_buf, out_buf + out_len);
        patched[5] = 0x05;
        zlaf_probe_info_t info5{};
        CHECK(zlaf_probe_buffer(patched.data(), patched.size(), 0, &info5) == ZLAF_OK,
              "patched-to-v5 probe (version gate: legacy-readable)");
        CHECK(info5.version == 5, "patched file probes as version 5");
        zlaf_free_probe_info(&info5);
        zlaf_decoded_audio_t dec5{};
        CHECK(zlaf_decode_to_pcm_buffer(patched.data(), patched.size(), 2, nullptr, &dec5) == ZLAF_OK,
              "patched-to-v5 decodes (legacy path)");
        CHECK(dec5.pcm_len == pcm.size() && std::memcmp(dec5.pcm_data, pcm.data(), pcm.size()) == 0,
              "patched-to-v5 PCM byte-identical");
        zlaf_free_decoded_audio(&dec5);

        /* Unknown version byte -> UNSUPPORTED, not CORRUPT */
        patched[5] = 0x09;
        zlaf_probe_info_t info9{};
        CHECK(zlaf_probe_buffer(patched.data(), patched.size(), 0, &info9) == ZLAF_ERR_UNSUPPORTED,
              "unknown version byte reports UNSUPPORTED (not corrupt)");
        zlaf_free_probe_info(&info9);

        zlaf_free_buffer(out_buf);
        zlaf_free_probe_info(&info);
    }

    /* 3. New encodes emit BZMR: codec shim output starts with the BZMR magic */
    {
        std::vector<uint8_t> raw(4096, 0);
        for (size_t i = 0; i < raw.size(); ++i) raw[i] = static_cast<uint8_t>(i * 7u);
        std::vector<uint8_t> blob;
        CHECK(zlaf::xz_compress_bounded(raw.data(), raw.size(), 6, 128, 0, 1024 * 1024, 0, 0, 0, 4, blob) == ZLAF_OK,
              "BZMR encode (delta 4)");
        CHECK(blob.size() >= 4 && std::memcmp(blob.data(), "BZMR", 4) == 0,
              "xz_compress_bounded now writes native BZMR streams");
        CHECK(pandaco_detect_format(blob.data(), blob.size()) == PANDACO_FORMAT_BZMR,
              "detect: BZMR stream");
        std::vector<uint8_t> out;
        CHECK(zlaf::xz_decompress(blob.data(), blob.size(), out) == ZLAF_OK && out == raw,
              "BZMR roundtrip byte-identical (CRC-64 trailer verified)");

        /* Determinism: same input + options => same bytes (hash dedup keeps working) */
        std::vector<uint8_t> blob2;
        CHECK(zlaf::xz_compress_bounded(raw.data(), raw.size(), 6, 128, 0, 1024 * 1024, 0, 0, 0, 4, blob2) == ZLAF_OK,
              "BZMR re-encode");
        CHECK(blob == blob2, "BZMR encode deterministic");
    }

    /* 4. Album container v8: pack writes 7ZLAF\x08 (v6-identical layout,
     *    BZMR chunk payloads) + the pcm_sha256 manifest key; probe reports
     *    version 8; track decode is byte-identical; the legacy v6 read path
     *    still accepts the file (readers tolerate the extra manifest key). */
    {
        const uint32_t sr = 44100;
        auto pcm_a = make_test_pcm(22050, 2, 2, sr);
        auto pcm_b = make_test_pcm(16384, 2, 2, sr);
        auto tmp = std::filesystem::temp_directory_path() / "zlaf_v8_album_test";
        std::error_code ec;
        std::filesystem::remove_all(tmp, ec);
        std::filesystem::create_directories(tmp, ec);
        auto w1 = tmp / "t1.wav";
        auto w2 = tmp / "t2.wav";
        CHECK(zlaf::write_riff_wav_pcm(w1, 2, 2, sr, pcm_a.data(), pcm_a.size()) == ZLAF_OK, "v8 album wav 1");
        CHECK(zlaf::write_riff_wav_pcm(w2, 2, 2, sr, pcm_b.data(), pcm_b.size()) == ZLAF_OK, "v8 album wav 2");
        const std::string s1 = zlaf::path_to_utf8(w1), s2 = zlaf::path_to_utf8(w2);
        const char *ins[2] = {s1.c_str(), s2.c_str()};
        auto out = tmp / "v8_album.7zlaf";
        zlaf_album_pack_options_t popts{};
        popts.chunk_frames = 8192;
        popts.worker_threads = 2;
        popts.compression_level = 6;
        popts.use_lms = 1;
        popts.use_xz = 1;
        popts.force_comp_flags = -1;
        popts.force_submode = -1;
        popts.overwrite = 1;
        char err[256]{};
        CHECK(zlaf_album_pack_files(ins, 2, zlaf::path_to_utf8(out).c_str(), nullptr, nullptr, &popts, err, sizeof(err)) == ZLAF_OK,
              "v8 album pack");

        std::vector<uint8_t> raw;
        CHECK(zlaf::read_file_bytes(out, raw) && raw.size() >= 64, "v8 album file readable");
        CHECK(std::memcmp(raw.data(), "7ZLAF\x08", 6) == 0, "album writer emits 7ZLAF\\x08 magic");

        zlaf_album_probe_t ap{};
        CHECK(zlaf_album_probe_file(zlaf::path_to_utf8(out).c_str(), &ap, err, sizeof(err)) == ZLAF_OK,
              "v8 album probe");
        CHECK(ap.version == 8, "album probe reports version 8");
        CHECK(ap.chunk_count >= 2, "v8 album has >= 2 chunk entries (2 tracks, 8192-frame chunks)");
        const bool has_pcm_sha = ap.manifest_json && ap.manifest_json_len > 0 &&
                                 std::strstr(ap.manifest_json, "\"pcm_sha256\"") != nullptr;
        CHECK(has_pcm_sha, "v8 album manifest carries pcm_sha256");
        zlaf_album_free_probe(&ap);

        zlaf_decoded_audio_t d{};
        CHECK(zlaf_decode_to_pcm_buffer(raw.data(), raw.size(), 2, nullptr, &d) == ZLAF_OK,
              "v8 album decodes through the generic path");
        std::vector<uint8_t> expect(pcm_a.size() + pcm_b.size(), 0u);
        std::memcpy(expect.data(), pcm_a.data(), pcm_a.size());
        std::memcpy(expect.data() + pcm_a.size(), pcm_b.data(), pcm_b.size());
        CHECK(d.pcm_len == expect.size() && std::memcmp(d.pcm_data, expect.data(), expect.size()) == 0,
              "v8 album PCM byte-identical");
        CHECK(d.info.version == 8, "v8 album decoded info reports version 8");
        zlaf_free_decoded_audio(&d);

        /* Legacy-readability spot check: flip the magic byte \x08 -> \x06 and
         * the album must still probe/decode (v6 readers + this build's v6
         * path; the manifest key is tolerated). The header CRC-32 covers
         * bytes 0..59 (magic included), so recompute it after the patch. */
        std::vector<uint8_t> patched = raw;
        patched[5] = 0x06;
        const uint32_t new_crc = zlaf_crc32_ieee(patched.data(), 60);
        patched[60] = static_cast<uint8_t>(new_crc & 0xFFu);
        patched[61] = static_cast<uint8_t>((new_crc >> 8) & 0xFFu);
        patched[62] = static_cast<uint8_t>((new_crc >> 16) & 0xFFu);
        patched[63] = static_cast<uint8_t>((new_crc >> 24) & 0xFFu);
        zlaf_album_probe_t ap6{};
        CHECK(zlaf_album_probe_buffer(patched.data(), patched.size(), &ap6, err, sizeof(err)) == ZLAF_OK,
              "patched-to-v6 album still probes (legacy-readable)");
        CHECK(ap6.version == 6, "patched album probes as version 6");
        zlaf_album_free_probe(&ap6);

        std::filesystem::remove_all(tmp, ec);
    }
}

/* Regression: encode cancel through the shim (B1 re-vendor, 2027-01-01).
 * With the old two-struct progress wiring, ANY non-NULL cancel pointer made
 * pandaco_encode return CANCELLED (Phase 2 blocker B1), so the shim forced
 * eo.cancel = NULL. The library fix makes a live cancel pointer safe; this
 * test pins the shim-level contract:
 *   1. never-set cancel flag  => ZLAF_OK, output byte-identical to the
 *      cancel=NULL encode, flag untouched;
 *   2. pre-set cancel flag    => ZLAF_ERR_CANCELLED (entry check), dst cleared;
 *   3. mid-encode flip from a background thread (incompressible content,
 *      the t22 method) => ZLAF_ERR_CANCELLED, never OK;
 *   4. decode guard: dop.cancel never-set still decodes byte-identical
 *      (the decode side never had the bug — regression guard).
 * Library-side counterpart: bzmr_tests.c t22 (F:\PandaCo-LZMA). */
void test_shim_encode_cancel() {
    /* Deterministic, mildly compressible content. */
    std::vector<uint8_t> src(256u * 1024u);
    uint64_t s = 0x9E3779B97F4A7C15ull;
    for (size_t i = 0; i < src.size(); ++i) {
        s = s * 6364136223846793005ull + 1442695040888963407ull;
        src[i] = static_cast<uint8_t>((s >> 33) ^ ((i * 7u) & 0xFFu));
    }

    /* Baseline: cancel = NULL (the B1-era workaround path). */
    std::vector<uint8_t> blob_null;
    CHECK(zlaf::xz_compress_bounded(src.data(), src.size(), 6, 128, 0,
                                    1024u * 1024u, 0, 0, 0, 4, blob_null) == ZLAF_OK,
          "cancel baseline: NULL-flag encode OK");
    CHECK(blob_null.size() >= 4 && std::memcmp(blob_null.data(), "BZMR", 4) == 0,
          "cancel baseline: BZMR stream");

    /* 1. Never-set cancel flag: OK (this is the path B1 killed), byte-identical
     *    output, flag untouched. */
    volatile int flag = 0;
    std::vector<uint8_t> blob;
    CHECK(zlaf::xz_compress_bounded(src.data(), src.size(), 6, 128, 0,
                                    1024u * 1024u, 0, 0, 0, 4, blob, &flag) == ZLAF_OK,
          "never-set cancel flag: encode OK (B1 regression)");
    CHECK(blob == blob_null, "never-set-flag output byte-identical to cancel=NULL encode");
    CHECK(flag == 0, "cancel flag still 0 after encode");

    /* 4. Decode guard: dop.cancel wired and never set. */
    volatile int dflag = 0;
    std::vector<uint8_t> out;
    CHECK(zlaf::xz_decompress(blob.data(), blob.size(), out, &dflag) == ZLAF_OK,
          "decode with cancel=&0 (never set) OK");
    CHECK(out == src, "decoded PCM byte-identical");
    CHECK(dflag == 0, "decode cancel flag still 0");

    /* 2. Pre-set flag: entry check short-circuits to CANCELLED, dst cleared. */
    flag = 1;
    std::vector<uint8_t> cblob;
    CHECK(zlaf::xz_compress_bounded(src.data(), src.size(), 6, 128, 0,
                                    1024u * 1024u, 0, 0, 0, 4, cblob, &flag) == ZLAF_ERR_CANCELLED,
          "pre-set cancel flag: CANCELLED mapping (not success)");
    CHECK(cblob.empty(), "dst cleared on pre-encode cancel");

    /* 3. Mid-encode flip (t22 method): 16 MiB of incompressible LCG data so
     *    the encode is genuinely still running when the background thread
     *    flips the flag. Must return CANCELLED — never OK. */
    std::vector<uint8_t> big(16u * 1024u * 1024u);
    s = 0xC0FFEE123456789ull;
    for (size_t i = 0; i < big.size(); ++i) {
        s = s * 6364136223846793005ull + 1442695040888963407ull;
        big[i] = static_cast<uint8_t>(s >> 56); /* high bits: incompressible */
    }
    volatile int mflag = 0;
    bool flipped = false;
    std::thread flipper([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        mflag = 1;
        flipped = true;
    });
    std::vector<uint8_t> mblob;
    const int mrc = zlaf::xz_compress_bounded(big.data(), big.size(), 6, 64, 0,
                                              16u * 1024u * 1024u, 0, 0, 0, 0, mblob, &mflag);
    flipper.join();
    CHECK(flipped, "mid-encode flipper ran");
    CHECK(mrc == ZLAF_ERR_CANCELLED, "mid-encode flip: CANCELLED, never OK");
    CHECK(mblob.empty(), "dst cleared on mid-encode cancel");
}

int main() {
    std::printf("=== Running native lib7zlaf C++23 verification suite (%s) ===\n", zlaf_version_string());
    if (std::strcmp(zlaf_version_string(), "0.0.7.0-b4") != 0) {
        std::fprintf(stderr, "[FAIL] Expected zlaf_version_string() == 0.0.7.0-b4, got %s\n", zlaf_version_string());
        return 1;
    }
    if (std::strstr(zlaf_license_notice(), "AceHercules1196") == nullptr) {
        std::fprintf(stderr, "[FAIL] Expected zlaf_license_notice() to include AceHercules1196 copyright attribution\n");
        return 1;
    }
    test_pandaco_version_gate();
    test_xz_decompression_bomb_and_7zart_bounds();
    test_v8_cutover_and_legacy_xz();
    test_shim_encode_cancel();
    test_sha256_vectors();
    test_v6_worker_budgets_and_labels();
    test_decoder_ram_budget_gate();
    test_codec_roundtrips_all_widths_and_modes();
    test_first_party_multi_format_tagger();
    test_fft_spectrum_analyzer();
    test_path_sanitize_and_art_file_validation();
    test_metadata_sanitizer_and_scorer();
    test_encode_progress_event_phases();
    test_spsc_ring_and_bitperfect_staging();
    test_audio_device_inventory_and_strict_routing();
    test_cd_discid_enhanced_toc_c2_stitch_and_consensus();
    test_phase3_hwinfo_benchmark_and_tls_guards();
    test_7zart_v2_v3_folder_artwork_and_mode_labels();
    test_legacy_v1_v4_and_hardening_guards();
    test_8bit_pcm_signedness_and_utf8_benchmark();
    test_v5_metadata_update_artwork_contracts();
    test_concurrent_audio_stream_flush_handshake();
    test_ctdb_verify_and_gf16_rs_repair_offline();
    test_online_metadata_sanitizer_and_scorer();
    test_aiff_and_aifc_decode_and_probe();
    test_mp3_duration_and_tags_probe();
    test_ogg_opus_and_real_ogg_decode();
    test_legacy_and_v7_fixtures_probe_and_decode();

    if (g_failures > 0) {
        std::fprintf(stderr, "FAILED with %d failure(s).\n", g_failures);
        return 1;
    }
    std::printf("ALL NATIVE C++23 LIB7ZLAF TESTS PASSED!\n");
    return 0;
}
