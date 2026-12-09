#include "zlaf/zlaf_core.h"

#include "../src/sha256.hpp"
#include "../src/wav_io.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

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
        std::string u8 = p.string();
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
    CHECK(zlaf_encode_wav_to_v5_file(wav_p.string().c_str(), z7_p.string().c_str(), 1, &eopts, nullptr) == ZLAF_OK, "write sample.7zlaf");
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
        const size_t frames = 4096;
        const double bin_aligned_freq = std::round(1000.0 * static_cast<double>(frames) / static_cast<double>(sr))
                                      * static_cast<double>(sr) / static_cast<double>(frames);
        std::vector<float> mono(frames);
        for (size_t t = 0; t < frames; ++t) {
            mono[t] = static_cast<float>(0.5 * std::sin(2.0 * 3.14159265358979323846 * bin_aligned_freq * static_cast<double>(t) / static_cast<double>(sr)));
        }
        double db[ZLAF_SPECTRUM_BANDS]{};
        CHECK(zlaf_compute_spectrum_db(mono.data(), frames, 1, sr, -72.0, db) == ZLAF_OK, "spectrum_db mono 4096");
        double peak = -100.0;
        for (double v : db) peak = std::max(peak, v);
        CHECK(std::fabs(peak - (20.0 * std::log10(0.5))) < 0.025, "1kHz 0.5-amp sine peak == -6.02 dBFS across sample rates");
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
        double peak = -100.0;
        for (double v : db) peak = std::max(peak, v);
        CHECK(std::fabs(peak - (20.0 * std::log10(0.5))) < 0.04, "Bluestein arbitrary-N peak matches -6.02 dBFS");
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
    CHECK(zlaf_run_encoder_benchmark(silent_wav.string().c_str(), ZLAF_BACKEND_V6_POTATO, "Fast", 5.0, nullptr, nullptr, nullptr, &silent_res) != ZLAF_OK, "refuse benchmark score on pure silence");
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
        CHECK(zlaf_find_folder_artwork(track_path.string().c_str(), &found_art, &found_len, nullptr, 0, nullptr, 0) == ZLAF_OK, "zlaf_find_folder_artwork locates cover.jpg");
        CHECK(found_len == sizeof(kJpegBaseOrig) && std::memcmp(found_art, kJpegBaseOrig, sizeof(kJpegBaseOrig)) == 0, "folder cover.jpg bytes match");
        zlaf_free_buffer(found_art);

        zlaf_decoded_audio_t any_dec{};
        char derr[256]{};
        CHECK(zlaf_decode_any_audio_file(track_path.string().c_str(), 1, nullptr, &any_dec, derr, sizeof(derr)) == ZLAF_OK, "decode_any_audio_file with folder cover fallback");
        CHECK(any_dec.info.artwork_len == sizeof(kJpegBaseOrig) &&
              std::memcmp(any_dec.info.artwork_data, kJpegBaseOrig, sizeof(kJpegBaseOrig)) == 0,
              "decode_any_audio_file attaches folder cover.jpg when track has no embedded art");
        CHECK(std::strstr(any_dec.info.artwork_source, "Folder") != nullptr || std::strstr(any_dec.info.artwork_source, "folder") != nullptr || std::strstr(any_dec.info.artwork_source, "cover.jpg") != nullptr, "artwork_source reports folder cover");
        zlaf_free_decoded_audio(&any_dec);
        std::filesystem::remove_all(dir, ec);
    }

    zlaf_free_buffer(base_v5);
}

} // namespace

int main() {
    std::printf("=== Running native lib7zlaf C++23 verification suite (%s) ===\n", zlaf_version_string());
    if (std::strcmp(zlaf_version_string(), "0.0.6.1-beta1-cpp") != 0) {
        std::fprintf(stderr, "[FAIL] Expected zlaf_version_string() == 0.0.6.1-beta1-cpp, got %s\n", zlaf_version_string());
        return 1;
    }
    test_sha256_vectors();
    test_v6_worker_budgets_and_labels();
    test_codec_roundtrips_all_widths_and_modes();
    test_first_party_multi_format_tagger();
    test_fft_spectrum_analyzer();
    test_spsc_ring_and_bitperfect_staging();
    test_audio_device_inventory_and_strict_routing();
    test_cd_discid_enhanced_toc_c2_stitch_and_consensus();
    test_phase3_hwinfo_benchmark_and_tls_guards();
    test_7zart_v2_v3_folder_artwork_and_mode_labels();

    if (g_failures > 0) {
        std::fprintf(stderr, "FAILED with %d failure(s).\n", g_failures);
        return 1;
    }
    std::printf("ALL NATIVE C++23 LIB7ZLAF TESTS PASSED!\n");
    return 0;
}
