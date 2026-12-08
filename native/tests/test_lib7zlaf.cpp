#include "zlaf/zlaf_core.h"

#include "../src/sha256.hpp"
#include "../src/wav_io.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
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

} // namespace

int main() {
    std::printf("=== Running native lib7zlaf C++23 verification suite ===\n");
    test_sha256_vectors();
    test_v6_worker_budgets_and_labels();
    test_codec_roundtrips_all_widths_and_modes();
    test_first_party_multi_format_tagger();

    if (g_failures > 0) {
        std::fprintf(stderr, "FAILED with %d failure(s).\n", g_failures);
        return 1;
    }
    std::printf("ALL NATIVE C++23 LIB7ZLAF TESTS PASSED!\n");
    return 0;
}
