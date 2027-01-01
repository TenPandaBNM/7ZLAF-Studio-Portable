#include "zlaf/zlaf_album.h"
#include "zlaf/zlaf_core.h"
#include "zlaf/zlaf_v7.h"

#include "sha256.hpp"
#include "wav_io.hpp"
#include "zlaf_v7_codec.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <sys/stat.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace {

static_assert(sizeof(zlaf_v7_seek_entry_t) == 32u, "seek entry must be 32 bytes");
static_assert(alignof(zlaf_v7_seek_entry_t) == 8u, "seek entry must be 8-byte aligned");

int g_failures = 0;

#define CHECK(expr)                                                                     \
    do {                                                                                \
        if (!(expr)) {                                                                  \
            std::fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, #expr);      \
            ++g_failures;                                                               \
        }                                                                               \
    } while (0)

std::vector<uint8_t> make_test_pcm(
    size_t frames,
    uint16_t channels,
    uint16_t bit_depth,
    uint32_t sample_rate,
    uint32_t seed = 42,
    bool extreme_32bit = false
) {
    const uint16_t sw = static_cast<uint16_t>(bit_depth / 8u);
    std::vector<uint8_t> pcm(frames * channels * sw, 0);
    std::mt19937 rng(seed);
    std::uniform_int_distribution<int32_t> noise(-120, 120);

    for (size_t i = 0; i < frames; ++i) {
        const double t = static_cast<double>(i) / static_cast<double>(std::max<uint32_t>(1, sample_rate));
        const double s0 = 0.55 * std::sin(2.0 * 3.14159265358979 * 220.0 * t)
                        + 0.25 * std::sin(2.0 * 3.14159265358979 * 554.37 * t);
        for (uint16_t c = 0; c < channels; ++c) {
            double sc = s0 * (c == 0 ? 1.0 : (0.82 - 0.08 * c))
                      + 0.12 * std::sin(2.0 * 3.14159265358979 * (330.0 + 73.0 * c) * t);
            uint8_t *dst = pcm.data() + (i * channels + c) * sw;
            if (bit_depth == 8) {
                int v = static_cast<int>(std::llround(128.0 + sc * 100.0)) + (noise(rng) / 20);
                dst[0] = static_cast<uint8_t>(std::clamp(v, 0, 255));
            } else if (bit_depth == 16) {
                int32_t v = static_cast<int32_t>(std::llround(sc * 26000.0)) + noise(rng);
                v = std::clamp(v, -32767, 32767);
                int16_t s = static_cast<int16_t>(v);
                std::memcpy(dst, &s, 2);
            } else if (bit_depth == 24) {
                int32_t v = static_cast<int32_t>(std::llround(sc * 6500000.0)) + noise(rng) * 32;
                v = std::clamp(v, -8388607, 8388607);
                dst[0] = static_cast<uint8_t>(v & 0xFF);
                dst[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
                dst[2] = static_cast<uint8_t>((v >> 16) & 0xFF);
            } else {
                int32_t v = 0;
                if (extreme_32bit) {
                    // Alternate near INT32_MAX / INT32_MIN across stereo channels to force 33-bit M/S side channel!
                    v = ((i + c) & 1u) ? (INT32_MAX - (noise(rng) & 0xFF)) : (INT32_MIN + (noise(rng) & 0xFF));
                } else {
                    double d = sc * 1.5e9 + static_cast<double>(noise(rng)) * 5000.0;
                    d = std::clamp(d, -2147483000.0, 2147483000.0);
                    v = static_cast<int32_t>(std::llround(d));
                }
                std::memcpy(dst, &v, 4);
            }
        }
    }
    return pcm;
}

std::vector<uint8_t> make_tiny_png() {
    // Valid minimal 1x1 RGB PNG
    return {
        0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A,
        0x00, 0x00, 0x00, 0x0D, 'I', 'H', 'D', 'R',
        0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01,
        0x08, 0x02, 0x00, 0x00, 0x00, 0x90, 0x77, 0x53, 0xDE,
        0x00, 0x00, 0x00, 0x0C, 'I', 'D', 'A', 'T',
        0x08, 0xD7, 0x63, 0xF8, 0xCF, 0xC0, 0x00, 0x00, 0x03, 0x01, 0x01, 0x00, 0x18, 0xDD, 0x8D, 0xB0,
        0x00, 0x00, 0x00, 0x00, 'I', 'E', 'N', 'D', 0xAE, 0x42, 0x60, 0x82
    };
}

void test_bit_depths_and_channels() {
    std::printf("[test] bit depths (8/16/24/32 + extreme 33-bit M/S) and channels (1/2/4/6)...\n");
    const uint16_t depths[] = {8, 16, 24, 32};
    const uint16_t chs[] = {1, 2, 4, 6};

    for (uint16_t bd : depths) {
        for (uint16_t ch : chs) {
            auto pcm = make_test_pcm(4500, ch, bd, 44100, 100 + bd + ch);
            zlaf_v7_encode_options_t opts{};
            opts.chunk_duration_ms = 250; // ~11025 frames -> single chunk
            opts.profile_id = ZLAF_V7_PROFILE_FAST;
            opts.verify_after_encode = 1;
            uint8_t *buf = nullptr; size_t blen = 0; zlaf_v7_encode_stats_t st{};
            int rc = zlaf_v7_encode_pcm_to_buffer(pcm.data(), pcm.size(), ch, static_cast<uint16_t>(bd / 8), 44100, &opts, &buf, &blen, &st);
            CHECK(rc == ZLAF_OK && buf && blen > ZLAF_V7_HEADER_SIZE);
            if (rc != ZLAF_OK) continue;

            // Verify generic zlaf_probe_buffer + zlaf_decode_to_pcm_buffer routing
            zlaf_probe_info_t pi{};
            CHECK(zlaf_probe_buffer(buf, blen, 0, &pi) == ZLAF_OK);
            CHECK(pi.version == 7);
            CHECK(pi.channels == ch);
            CHECK(pi.sample_width == bd / 8);
            CHECK(pi.sample_rate == 44100);
            CHECK(pi.num_frames == 4500);
            zlaf_free_probe_info(&pi);

            zlaf_decoded_audio_t dec{};
            CHECK(zlaf_decode_to_pcm_buffer(buf, blen, 2, nullptr, &dec) == ZLAF_OK);
            CHECK(dec.pcm_len == pcm.size());
            CHECK(std::memcmp(dec.pcm_data, pcm.data(), pcm.size()) == 0);
            zlaf_free_decoded_audio(&dec);
            zlaf_free_buffer(buf);
        }
    }

    // Extreme 32-bit stereo triggering 33-bit M/S side channel (exercises SIMD->scalar fallback)
    auto ext_pcm = make_test_pcm(3000, 2, 32, 48000, 999, true);
    zlaf_v7_encode_options_t eopts{};
    eopts.chunk_duration_ms = 250;
    eopts.profile_id = ZLAF_V7_PROFILE_FAST;
    eopts.verify_after_encode = 1;
    uint8_t *ebuf = nullptr; size_t elen = 0;
    CHECK(zlaf_v7_encode_pcm_to_buffer(ext_pcm.data(), ext_pcm.size(), 2, 4, 48000, &eopts, &ebuf, &elen, nullptr) == ZLAF_OK);
    if (ebuf) {
        for (int mode : {ZLAF_V7_SIMD_SCALAR, ZLAF_V7_SIMD_SSE41, ZLAF_V7_SIMD_AVX2}) {
            zlaf_v7_set_simd_override(mode);
            zlaf_decoded_audio_t dec{};
            CHECK(zlaf_v7_decode_buffer_to_pcm(ebuf, elen, 1, nullptr, &dec) == ZLAF_OK);
            CHECK(dec.pcm_len == ext_pcm.size());
            CHECK(std::memcmp(dec.pcm_data, ext_pcm.data(), ext_pcm.size()) == 0);
            zlaf_free_decoded_audio(&dec);
        }
        zlaf_v7_set_simd_override(ZLAF_V7_SIMD_AUTO);
        zlaf_free_buffer(ebuf);
    }
}

void test_chunk_edge_sizes() {
    std::printf("[test] sub-chunk edges: 0, 1, chunk-1, chunk, chunk+1...\n");
    const uint32_t sr = 8000;
    const uint32_t cms = 250; // exact chunk = 2000 frames
    const uint32_t cframes = zlaf::v7::chunk_frames_for_ms(sr, cms);
    CHECK(cframes == 2000);

    // 0 frames must reject cleanly
    uint8_t dummy = 0;
    uint8_t *ob = nullptr; size_t ol = 0;
    CHECK(zlaf_v7_encode_pcm_to_buffer(&dummy, 0, 2, 2, sr, nullptr, &ob, &ol, nullptr) == ZLAF_ERR_INVALID_ARG);

    for (size_t nf : {size_t{1}, static_cast<size_t>(cframes - 1), static_cast<size_t>(cframes), static_cast<size_t>(cframes + 1)}) {
        auto pcm = make_test_pcm(nf, 2, 16, sr, static_cast<uint32_t>(nf + 7));
        zlaf_v7_encode_options_t opts{};
        opts.chunk_duration_ms = cms;
        opts.profile_id = ZLAF_V7_PROFILE_FAST;
        opts.verify_after_encode = 1;
        uint8_t *buf = nullptr; size_t blen = 0; zlaf_v7_encode_stats_t st{};
        CHECK(zlaf_v7_encode_pcm_to_buffer(pcm.data(), pcm.size(), 2, 2, sr, &opts, &buf, &blen, &st) == ZLAF_OK);
        if (buf) {
            const uint32_t expect_chunks = (nf <= cframes) ? 1u : 2u;
            CHECK(st.chunk_count == expect_chunks);
            zlaf_decoded_audio_t dec{};
            CHECK(zlaf_v7_decode_buffer_to_pcm(buf, blen, 4, nullptr, &dec) == ZLAF_OK);
            CHECK(dec.pcm_len == pcm.size());
            CHECK(std::memcmp(dec.pcm_data, pcm.data(), pcm.size()) == 0);
            zlaf_free_decoded_audio(&dec);
            zlaf_free_buffer(buf);
        }
    }
}

void test_simd_and_thread_exactness() {
    std::printf("[test] SSE4.1 / AVX2 vs scalar & 1-thread vs N-thread bit-exactness (incl. Aggressive/Insane)...\n");
    std::printf("  detected active SIMD ISA: %s\n", zlaf_v7_simd_isa());
    const uint32_t sr = 8000;
    auto pcm = make_test_pcm(12500, 2, 16, sr, 777); // 7 chunks @ 250 ms (2000 frames)
    const std::string want_sha = zlaf::Sha256::hex_of(pcm.data(), pcm.size());

    for (int prof : {ZLAF_V7_PROFILE_FAST, ZLAF_V7_PROFILE_AGGRESSIVE, ZLAF_V7_PROFILE_INSANE}) {
        zlaf_v7_encode_options_t opts{};
        opts.chunk_duration_ms = 250;
        opts.profile_id = prof;
        opts.worker_threads = 4;
        opts.verify_after_encode = 1;
        uint8_t *buf = nullptr; size_t blen = 0;
        CHECK(zlaf_v7_encode_pcm_to_buffer(pcm.data(), pcm.size(), 2, 2, sr, &opts, &buf, &blen, nullptr) == ZLAF_OK);
        if (!buf) continue;

        for (int mode : {ZLAF_V7_SIMD_SCALAR, ZLAF_V7_SIMD_SSE41, ZLAF_V7_SIMD_AVX2}) {
            zlaf_v7_set_simd_override(mode);
            zlaf_decoded_audio_t d1{}, dn{};
            CHECK(zlaf_v7_decode_buffer_to_pcm(buf, blen, 1, nullptr, &d1) == ZLAF_OK);
            CHECK(zlaf_v7_decode_buffer_to_pcm(buf, blen, 4, nullptr, &dn) == ZLAF_OK);
            CHECK(d1.pcm_len == pcm.size() && dn.pcm_len == pcm.size());
            CHECK(want_sha == d1.pcm_sha256);
            CHECK(want_sha == dn.pcm_sha256);
            CHECK(std::memcmp(d1.pcm_data, pcm.data(), pcm.size()) == 0);
            CHECK(std::memcmp(dn.pcm_data, pcm.data(), pcm.size()) == 0);
            zlaf_free_decoded_audio(&d1);
            zlaf_free_decoded_audio(&dn);
        }
        zlaf_v7_set_simd_override(ZLAF_V7_SIMD_AUTO);
        zlaf_free_buffer(buf);
    }
}

void test_random_seeks_500() {
    std::printf("[test] 500 random O(1) sample seeks across multi-chunk V7...\n");
    const uint32_t sr = 8000;
    const size_t nf = 20000; // 10 chunks @ 250 ms
    auto pcm = make_test_pcm(nf, 2, 16, sr, 2026);
    zlaf_v7_encode_options_t opts{};
    opts.chunk_duration_ms = 250;
    opts.profile_id = ZLAF_V7_PROFILE_FAST;
    opts.verify_after_encode = 1;
    uint8_t *buf = nullptr; size_t blen = 0;
    CHECK(zlaf_v7_encode_pcm_to_buffer(pcm.data(), pcm.size(), 2, 2, sr, &opts, &buf, &blen, nullptr) == ZLAF_OK);
    if (!buf) return;

    zlaf_v7_reader_t *r = nullptr;
    CHECK(zlaf_v7_open_buffer(buf, blen, 4, &r, nullptr, 0) == ZLAF_OK && r);
    if (r) {
        std::mt19937 rng(123456);
        std::uniform_int_distribution<size_t> pos_dist(0, nf - 1);
        std::uniform_int_distribution<uint32_t> len_dist(1, 2700);
        std::vector<uint8_t> tmp(2700 * 4);
        for (int trial = 0; trial < 500; ++trial) {
            const size_t pos = pos_dist(rng);
            const uint32_t ask = std::min<uint32_t>(len_dist(rng), static_cast<uint32_t>(nf - pos));
            CHECK(zlaf_v7_reader_seek(r, pos) == ZLAF_OK);
            uint32_t got = 0;
            CHECK(zlaf_v7_reader_read(r, tmp.data(), ask, &got) == ZLAF_OK);
            CHECK(got == ask);
            if (std::memcmp(tmp.data(), pcm.data() + pos * 4, static_cast<size_t>(got) * 4) != 0) {
                CHECK(false);
                break;
            }
        }
        zlaf_v7_close(r);
    }
    zlaf_free_buffer(buf);
}

void test_album_uniform_mixed_fd_unpack_edit(const std::filesystem::path &tmp_dir) {
    std::printf("[test] uniform & mixed-format V7 albums, dedup art, RG, FD offset, unpack, edit...\n");
    const auto png = make_tiny_png();

    // 1. Uniform album (2 tracks sharing identical artwork -> 1 deduplicated blob)
    auto t1_pcm = make_test_pcm(6200, 2, 16, 8000, 11);
    auto t2_pcm = make_test_pcm(5100, 2, 16, 8000, 22);
    zlaf_v7_track_pcm_input_t utrk[2]{};
    utrk[0].pcm_data = t1_pcm.data(); utrk[0].pcm_len = t1_pcm.size();
    utrk[0].sample_rate = 8000; utrk[0].channels = 2; utrk[0].bit_depth = 16;
    utrk[0].artwork_data = png.data(); utrk[0].artwork_len = png.size();
    utrk[0].meta.index = 1; std::strcpy(utrk[0].meta.title, "Track One"); std::strcpy(utrk[0].meta.artist, "Artist A");

    utrk[1].pcm_data = t2_pcm.data(); utrk[1].pcm_len = t2_pcm.size();
    utrk[1].sample_rate = 8000; utrk[1].channels = 2; utrk[1].bit_depth = 16;
    utrk[1].artwork_data = png.data(); utrk[1].artwork_len = png.size();
    utrk[1].meta.index = 2; std::strcpy(utrk[1].meta.title, "Track Two"); std::strcpy(utrk[1].meta.artist, "Artist A");

    zlaf_album_metadata_t am{};
    std::strcpy(am.album, "Uniform Test Album");
    std::strcpy(am.album_artist, "Artist A");
    std::strcpy(am.release_date, "2026");

    zlaf_v7_encode_options_t vopts{};
    vopts.chunk_duration_ms = 250;
    vopts.profile_id = ZLAF_V7_PROFILE_FAST;
    vopts.compute_replaygain = 1;
    vopts.overwrite = 1;
    vopts.verify_after_encode = 1;

    const auto u_path = tmp_dir / "uniform_v7.7zlaf";
    const std::string u_u8 = zlaf::path_to_utf8(u_path);
    char err[256]{};
    CHECK(zlaf_v7_pack_pcm_tracks_to_file(utrk, 2, u_u8.c_str(), &am, &vopts, nullptr, err, sizeof(err)) == ZLAF_OK);

    // Probe via both V7 API and routed zlaf_album_* API
    zlaf_v7_probe_t vp{};
    CHECK(zlaf_v7_probe_file(u_u8.c_str(), &vp, err, sizeof(err)) == ZLAF_OK);
    CHECK(vp.version == 7 && vp.is_album == 1 && vp.track_count == 2);
    CHECK(vp.artwork_count == 1); // Deduplicated!
    CHECK((vp.flags & ZLAF_V7_FLAG_HAS_ARTWORK) != 0);
    CHECK((vp.flags & ZLAF_V7_FLAG_HAS_REPLAYGAIN) != 0);
    CHECK(vp.chunk_duration_ms == 250);
    zlaf_v7_free_probe(&vp);

    zlaf_album_probe_t ap{};
    CHECK(zlaf_album_probe_file(u_u8.c_str(), &ap, err, sizeof(err)) == ZLAF_OK);
    CHECK(ap.version == 7 && ap.is_album == 1 && ap.track_count == 2);
    zlaf_album_free_probe(&ap);

    zlaf_album_verify_report_t vrep{};
    CHECK(zlaf_album_verify_file(u_u8.c_str(), 0, nullptr, &vrep) == ZLAF_OK && vrep.ok == 1);

    // Test zlaf_v7_open_fd with non-zero offset inside a padded wrapper file!
    const auto wrapped_path = tmp_dir / "wrapped_v7.bin";
    std::vector<uint8_t> raw_u;
    CHECK(zlaf::read_file_bytes(u_path, raw_u));
    {
        const size_t pad_head = 12345;
        const size_t pad_tail = 4321;
        std::vector<uint8_t> wrapped(pad_head + raw_u.size() + pad_tail, 0xAA);
        std::memcpy(wrapped.data() + pad_head, raw_u.data(), raw_u.size());
        int io_err = 0;
        CHECK(zlaf::write_file_bytes_atomic(wrapped_path, wrapped.data(), wrapped.size(), true, io_err));
        const std::string w_u8 = zlaf::path_to_utf8(wrapped_path);
#ifdef _WIN32
        int fd = _open(w_u8.c_str(), _O_RDONLY | _O_BINARY);
#else
        int fd = ::open(w_u8.c_str(), O_RDONLY);
#endif
        CHECK(fd >= 0);
        if (fd >= 0) {
            zlaf_v7_reader_t *fr = nullptr;
            int frc = zlaf_v7_open_fd(fd, pad_head, raw_u.size(), 2, &fr, err, sizeof(err));
            // Close caller fd immediately to confirm reader duplicated it safely
#ifdef _WIN32
            _close(fd);
#else
            ::close(fd);
#endif
            CHECK(frc == ZLAF_OK && fr);
            if (fr) {
                CHECK(zlaf_v7_reader_seek(fr, 6200) == ZLAF_OK);
                std::vector<uint8_t> got_t2(t2_pcm.size());
                uint32_t got = 0;
                CHECK(zlaf_v7_reader_read(fr, got_t2.data(), 5100, &got) == ZLAF_OK);
                CHECK(got == 5100);
                CHECK(std::memcmp(got_t2.data(), t2_pcm.data(), t2_pcm.size()) == 0);
                zlaf_v7_close(fr);
            }
        }
    }

    // Zero-reencode unpack via routed zlaf_album_unpack_fast
    const auto unpack_dir = tmp_dir / "unpacked_v7";
    zlaf_album_unpack_options_t uopts{}; uopts.overwrite = 1; uopts.verify_crc = 1;
    uint32_t written = 0;
    CHECK(zlaf_album_unpack_fast(u_u8.c_str(), zlaf::path_to_utf8(unpack_dir).c_str(), &uopts, &written, err, sizeof(err)) == ZLAF_OK);
    CHECK(written == 2);
    zlaf_decoded_audio_t up1{}, up2{};
    CHECK(zlaf_decode_file_to_pcm(zlaf::path_to_utf8(unpack_dir / "01 - Track One.7zlaf").c_str(), 1, nullptr, &up1) == ZLAF_OK);
    CHECK(zlaf_decode_file_to_pcm(zlaf::path_to_utf8(unpack_dir / "02 - Track Two.7zlaf").c_str(), 1, nullptr, &up2) == ZLAF_OK);
    CHECK(up1.pcm_len == t1_pcm.size() && std::memcmp(up1.pcm_data, t1_pcm.data(), t1_pcm.size()) == 0);
    CHECK(up2.pcm_len == t2_pcm.size() && std::memcmp(up2.pcm_data, t2_pcm.data(), t2_pcm.size()) == 0);
    zlaf_free_decoded_audio(&up1);
    zlaf_free_decoded_audio(&up2);

    // In-place Tier-1 metadata edit
    zlaf_album_metadata_t new_am = am;
    std::strcpy(new_am.album, "Edited V7 Album");
    zlaf_album_edit_options_t eopts{};
    eopts.apply_album_meta = 1;
    eopts.album_meta_override = &new_am;
    CHECK(zlaf_album_edit_inplace(u_u8.c_str(), &eopts, err, sizeof(err)) == ZLAF_OK);
    CHECK(zlaf_v7_probe_file(u_u8.c_str(), &vp, err, sizeof(err)) == ZLAF_OK);
    CHECK(std::strcmp(vp.album_meta.album, "Edited V7 Album") == 0);
    zlaf_v7_free_probe(&vp);
    CHECK(zlaf_album_verify_file(u_u8.c_str(), 0, nullptr, &vrep) == ZLAF_OK && vrep.ok == 1);

    // 2. Mixed-format album (44.1 kHz 16-bit stereo + 48 kHz 24-bit mono)
    auto m1 = make_test_pcm(3000, 2, 16, 44100, 33);
    auto m2 = make_test_pcm(2500, 1, 24, 48000, 44);
    zlaf_v7_track_pcm_input_t mtrk[2]{};
    mtrk[0].pcm_data = m1.data(); mtrk[0].pcm_len = m1.size();
    mtrk[0].sample_rate = 44100; mtrk[0].channels = 2; mtrk[0].bit_depth = 16;
    mtrk[0].meta.index = 1; std::strcpy(mtrk[0].meta.title, "Stereo 44k");
    mtrk[1].pcm_data = m2.data(); mtrk[1].pcm_len = m2.size();
    mtrk[1].sample_rate = 48000; mtrk[1].channels = 1; mtrk[1].bit_depth = 24;
    mtrk[1].meta.index = 2; std::strcpy(mtrk[1].meta.title, "Mono 48k 24b");

    const auto m_path = tmp_dir / "mixed_v7.7zlaf";
    const std::string m_u8 = zlaf::path_to_utf8(m_path);
    CHECK(zlaf_v7_pack_pcm_tracks_to_file(mtrk, 2, m_u8.c_str(), &am, &vopts, nullptr, err, sizeof(err)) == ZLAF_OK);

    CHECK(zlaf_v7_probe_file(m_u8.c_str(), &vp, err, sizeof(err)) == ZLAF_OK);
    CHECK((vp.flags & ZLAF_V7_FLAG_HETEROGENEOUS_TRACKS) != 0);
    zlaf_v7_free_probe(&vp);

    zlaf_album_reader_t *ar = nullptr;
    CHECK(zlaf_album_open(m_u8.c_str(), &ar, err, sizeof(err)) == ZLAF_OK && ar);
    if (ar) {
        uint32_t sr = 0; uint16_t ch = 0, bd = 0;
        CHECK(zlaf_album_reader_seek(ar, 0) == ZLAF_OK);
        CHECK(zlaf_album_reader_current_format(ar, &sr, &ch, &bd) == ZLAF_OK);
        CHECK(sr == 44100 && ch == 2 && bd == 16);
        std::vector<uint8_t> out1(m1.size() + 4096);
        uint32_t got = 0;
        // Ask for more than track 1 — must stop at format boundary!
        CHECK(zlaf_album_reader_read(ar, out1.data(), 4000, &got) == ZLAF_OK);
        CHECK(got == 3000);
        CHECK(std::memcmp(out1.data(), m1.data(), m1.size()) == 0);

        CHECK(zlaf_album_reader_current_format(ar, &sr, &ch, &bd) == ZLAF_OK);
        CHECK(sr == 48000 && ch == 1 && bd == 24);
        std::vector<uint8_t> out2(m2.size());
        CHECK(zlaf_album_reader_read(ar, out2.data(), 2500, &got) == ZLAF_OK);
        CHECK(got == 2500);
        CHECK(std::memcmp(out2.data(), m2.data(), m2.size()) == 0);
        zlaf_album_close(ar);
    }
}

void test_tamper_detection(const std::filesystem::path &tmp_dir) {
    std::printf("[test] tamper CRC-32 mismatch & truncation detection...\n");
    auto pcm = make_test_pcm(8000, 2, 16, 8000, 555);
    zlaf_v7_encode_options_t opts{};
    opts.chunk_duration_ms = 250;
    opts.verify_after_encode = 1;
    uint8_t *buf = nullptr; size_t blen = 0;
    CHECK(zlaf_v7_encode_pcm_to_buffer(pcm.data(), pcm.size(), 2, 2, 8000, &opts, &buf, &blen, nullptr) == ZLAF_OK);
    if (!buf) return;

    const auto bad_path = tmp_dir / "tampered_v7.7zlaf";
    const std::string bad_u8 = zlaf::path_to_utf8(bad_path);
    int io_err = 0;

    // 1. Header CRC mismatch
    {
        std::vector<uint8_t> bad(buf, buf + blen);
        bad[10] ^= 0x01;
        CHECK(zlaf::write_file_bytes_atomic(bad_path, bad.data(), bad.size(), true, io_err));
        zlaf_album_verify_report_t rep{};
        CHECK(zlaf_v7_verify_file(bad_u8.c_str(), 0, nullptr, &rep) != ZLAF_OK && rep.ok == 0);
    }
    // 2. Chunk payload bit flip -> seek table CRC mismatch & ZCK07 payload CRC mismatch
    {
        std::vector<uint8_t> bad(buf, buf + blen);
        bad[ZLAF_V7_HEADER_SIZE + 40] ^= 0x80;
        CHECK(zlaf::write_file_bytes_atomic(bad_path, bad.data(), bad.size(), true, io_err));
        zlaf_album_verify_report_t rep{};
        CHECK(zlaf_v7_verify_file(bad_u8.c_str(), 0, nullptr, &rep) == ZLAF_ERR_VERIFY_FAILED);
        CHECK(rep.failed_chunk_index == 0);
        zlaf_decoded_audio_t dec{};
        CHECK(zlaf_v7_decode_buffer_to_pcm(bad.data(), bad.size(), 2, nullptr, &dec) == ZLAF_ERR_VERIFY_FAILED);
    }
    // 3. Raw ZCK07 payload corruption
    {
        zlaf_v7_chunk_params_t p{8000, 2, 16, ZLAF_V7_PROFILE_FAST, 1};
        uint8_t *cb = nullptr; size_t cl = 0;
        CHECK(zlaf_v7_chunk_encode(pcm.data(), 2000 * 4, &p, &cb, &cl, nullptr) == ZLAF_OK && cb);
        if (cb) {
            cb[cl - 1] ^= 0xFF;
            uint8_t *op = nullptr; size_t ol = 0;
            CHECK(zlaf_v7_chunk_decode(cb, cl, nullptr, nullptr, nullptr, nullptr, &op, &ol, nullptr) == ZLAF_ERR_VERIFY_FAILED);
            zlaf_free_buffer(cb);
        }
    }
    // 4. Truncated container
    {
        zlaf_v7_probe_t vp{};
        CHECK(zlaf_v7_probe_buffer(buf, 32, &vp, nullptr, 0) != ZLAF_OK);
    }
    zlaf_free_buffer(buf);
}

void test_legacy_v5_v6_regression() {
    std::printf("[test] legacy V5 / V6 regression & mandatory V6 labels...\n");
    CHECK(std::strcmp(ZLAF_LABEL_V6_STANDARD, "V6 - Standard (8 Threads mode)") == 0);
    CHECK(std::strcmp(ZLAF_LABEL_V6_POTATO, "V6 - Potato (1 Thread Mode)") == 0);
    CHECK(std::strcmp(ZLAF_LABEL_V6_HIGH, "V6 - High (1/2 CPU Mode)") == 0);
    CHECK(std::strcmp(ZLAF_LABEL_V6_EXPERIMENTAL, "V6 - Experimental (ALL THE THREADS)") == 0);

    auto pcm = make_test_pcm(4096, 2, 16, 44100, 31415);
    zlaf_encode_options_t eopts{};
    eopts.backend = ZLAF_BACKEND_V6_STANDARD;
    uint8_t *v5 = nullptr; size_t v5_len = 0;
    CHECK(zlaf_encode_pcm_to_v5_buffer(pcm.data(), pcm.size(), 2, 2, 44100, &eopts, &v5, &v5_len, nullptr) == ZLAF_OK);
    if (v5) {
        zlaf_decoded_audio_t d{};
        CHECK(zlaf_decode_to_pcm_buffer(v5, v5_len, 2, nullptr, &d) == ZLAF_OK);
        CHECK(d.info.version == 8); /* Phase 2: single-track encoder writes 7ZLAF\\x08 (v8) */
        CHECK(d.pcm_len == pcm.size() && std::memcmp(d.pcm_data, pcm.data(), pcm.size()) == 0);
        zlaf_free_decoded_audio(&d);
        zlaf_free_buffer(v5);
    }

    zlaf_v6_chunk_encode_params_t vp{};
    vp.num_frames = 4096; vp.channels = 2; vp.bit_depth = 16;
    vp.decorr_mode = 0xFF; vp.comp_flags = 1; vp.sub_mode_hint = 0xFF; vp.use_lms = 1; vp.compression_level = 6;
    uint8_t *zc = nullptr; size_t zcl = 0;
    CHECK(zlaf_v6_chunk_encode(pcm.data(), pcm.size(), &vp, &zc, &zcl) == ZLAF_OK);
    if (zc) {
        uint8_t *dp = nullptr; size_t dpl = 0;
        CHECK(zlaf_v6_chunk_decode(zc, zcl, nullptr, nullptr, nullptr, &dp, &dpl) == ZLAF_OK);
        CHECK(dpl == pcm.size() && std::memcmp(dp, pcm.data(), pcm.size()) == 0);
        zlaf_free_buffer(dp);
        zlaf_free_buffer(zc);
    }
}

} // namespace

int main() {
    std::error_code ec;
    const auto tmp_dir = std::filesystem::temp_directory_path(ec) / "zlaf_test_v7_codec";
    std::filesystem::remove_all(tmp_dir, ec);
    std::filesystem::create_directories(tmp_dir, ec);

    test_bit_depths_and_channels();
    test_chunk_edge_sizes();
    test_simd_and_thread_exactness();
    test_random_seeks_500();
    test_album_uniform_mixed_fd_unpack_edit(tmp_dir);
    test_tamper_detection(tmp_dir);
    test_legacy_v5_v6_regression();

    std::filesystem::remove_all(tmp_dir, ec);

    if (g_failures != 0) {
        std::fprintf(stderr, "\nFAILED: %d check(s) failed.\n", g_failures);
        return 1;
    }
    std::printf("\nALL test_v7_codec checks PASSED!\n");
    return 0;
}
