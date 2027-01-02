#include "zlaf/zlaf_album.h"
#include "zlaf/zlaf_core.h"
#include "zlaf/zlaf_v7.h"

#include "sha256.hpp"
#include "wav_io.hpp"
#include "zlaf_json.hpp"
#include "zlaf_v6_chunk.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

#define CHECK(cond, msg)                                                      \
    do {                                                                      \
        if (!(cond)) {                                                        \
            std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << " — "    \
                      << (msg) << "\n";                                       \
            ++g_failures;                                                     \
        }                                                                     \
    } while (0)

constexpr double kPi = 3.14159265358979323846;

uint32_t crc32_png_be(const uint8_t *d, size_t n) {
    return zlaf_crc32_ieee(d, n);
}

void push_be32(std::vector<uint8_t> &v, uint32_t x) {
    v.push_back(static_cast<uint8_t>((x >> 24) & 0xFF));
    v.push_back(static_cast<uint8_t>((x >> 16) & 0xFF));
    v.push_back(static_cast<uint8_t>((x >> 8) & 0xFF));
    v.push_back(static_cast<uint8_t>(x & 0xFF));
}

uint64_t load_u64_unaligned(const uint8_t *p) {
    uint64_t v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

/* Generate a valid minimal RGB PNG (w x h) for artwork tests & fixture */
std::vector<uint8_t> make_test_png(uint32_t w, uint32_t h, uint8_t r, uint8_t g, uint8_t b) {
    std::vector<uint8_t> raw;
    raw.reserve(static_cast<size_t>(h) * (size_t{1} + static_cast<size_t>(w) * 3));
    for (uint32_t y = 0; y < h; ++y) {
        raw.push_back(0); // filter None
        for (uint32_t x = 0; x < w; ++x) {
            raw.push_back(static_cast<uint8_t>(r ^ (x * 13)));
            raw.push_back(static_cast<uint8_t>(g ^ (y * 17)));
            raw.push_back(b);
        }
    }
    // zlib stored block
    std::vector<uint8_t> z = {0x78, 0x01, 0x01};
    uint16_t len16 = static_cast<uint16_t>(raw.size());
    uint16_t nlen16 = static_cast<uint16_t>(~len16);
    z.push_back(static_cast<uint8_t>(len16 & 0xFF));
    z.push_back(static_cast<uint8_t>(len16 >> 8));
    z.push_back(static_cast<uint8_t>(nlen16 & 0xFF));
    z.push_back(static_cast<uint8_t>(nlen16 >> 8));
    z.insert(z.end(), raw.begin(), raw.end());
    uint32_t a = 1, bsum = 0;
    for (uint8_t byte : raw) { a = (a + byte) % 65521u; bsum = (bsum + a) % 65521u; }
    push_be32(z, (bsum << 16) | a);

    std::vector<uint8_t> png = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    auto add_chunk = [&](const char t[4], const std::vector<uint8_t> &body) {
        push_be32(png, static_cast<uint32_t>(body.size()));
        size_t s = png.size();
        png.insert(png.end(), t, t + 4);
        png.insert(png.end(), body.begin(), body.end());
        push_be32(png, crc32_png_be(png.data() + s, 4 + body.size()));
    };
    std::vector<uint8_t> ihdr;
    push_be32(ihdr, w);
    push_be32(ihdr, h);
    ihdr.insert(ihdr.end(), {8, 2, 0, 0, 0});
    add_chunk("IHDR", ihdr);
    add_chunk("IDAT", z);
    add_chunk("IEND", {});
    return png;
}

std::vector<uint8_t> make_sine_pcm(
    uint32_t sample_rate,
    uint16_t channels,
    uint16_t bit_depth,
    uint32_t frames,
    double freq_hz,
    double amp = 0.5
) {
    const uint16_t sw = bit_depth / 8;
    std::vector<uint8_t> pcm(static_cast<size_t>(frames) * channels * sw);
    uint8_t *dst = pcm.data();
    for (uint32_t i = 0; i < frames; ++i) {
        for (uint16_t c = 0; c < channels; ++c) {
            const double phase = 2.0 * kPi * (freq_hz + c * 110.0) * static_cast<double>(i) / sample_rate;
            const double v = std::sin(phase) * amp;
            int64_t iv = 0;
            if (bit_depth == 8) iv = static_cast<int64_t>(std::llround(v * 120.0));
            else if (bit_depth == 16) iv = static_cast<int64_t>(std::llround(v * 30000.0));
            else if (bit_depth == 24) iv = static_cast<int64_t>(std::llround(v * 7000000.0));
            else iv = static_cast<int64_t>(std::llround(v * 1000000000.0));
            zlaf::write_one_pcm_sample(dst, iv, sw);
            dst += sw;
        }
    }
    return pcm;
}

std::vector<uint8_t> read_all(const std::filesystem::path &p) {
    std::ifstream f(p, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

int emit_cross_fixture(const std::filesystem::path &out_path) {
    const auto dir = out_path.parent_path() / "_zlaf_emit_tmp";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);

    const uint32_t sr = 44100;
    const uint32_t frames_t1 = 22050; // 0.5 s
    const uint32_t frames_t2 = 22050;
    const uint32_t frames_t3 = 11025;
    auto p1 = make_sine_pcm(sr, 2, 16, frames_t1, 440.0, 0.5);
    auto p2 = make_sine_pcm(sr, 2, 16, frames_t2, 660.0, 0.4);
    auto p3 = make_sine_pcm(sr, 2, 16, frames_t3, 880.0, 0.3);
    auto png = make_test_png(16, 16, 40, 140, 220);

    auto w1 = dir / "t1.wav";
    auto w2 = dir / "t2.wav";
    auto w3 = dir / "t3.wav";
    zlaf::write_riff_wav_pcm(w1, 2, 2, sr, p1.data(), p1.size());
    zlaf::write_riff_wav_pcm(w2, 2, 2, sr, p2.data(), p2.size());
    zlaf::write_riff_wav_pcm(w3, 2, 2, sr, p3.data(), p3.size());

    // Attach identical PNG to all tracks via WAV ID3 tags so artwork dedup kicks in
    for (const auto &wp : {w1, w2, w3}) {
        zlaf_media_tags_t mt{};
        mt.artwork_data = png.data();
        mt.artwork_len = png.size();
        zlaf_write_media_tags(wp.string().c_str(), &mt, 0, 1, 0);
    }

    const std::string s1 = w1.string(), s2 = w2.string(), s3 = w3.string();
    const char *inputs[3] = {s1.c_str(), s2.c_str(), s3.c_str()};

    zlaf_album_metadata_t am{};
    std::strcpy(am.album, "ZLAF Cross Fixture");
    std::strcpy(am.album_artist, "7ZLAF Swarm");
    std::strcpy(am.release_date, "2026");
    std::strcpy(am.genre, "Test");
    am.has_disc_number = 1; am.disc_number = 1;
    am.has_disc_total = 1; am.disc_total = 1;

    zlaf_album_track_info_t tr[3]{};
    tr[0].index = 1; std::strcpy(tr[0].title, "Track One"); std::strcpy(tr[0].artist, "Artist A");
    tr[1].index = 2; std::strcpy(tr[1].title, "Track Two"); std::strcpy(tr[1].artist, "Artist B");
    tr[2].index = 3; std::strcpy(tr[2].title, "Track Three"); std::strcpy(tr[2].artist, "Artist C");

    zlaf_album_pack_options_t opts{};
    opts.chunk_frames = 8192;
    opts.worker_threads = 4;
    opts.compression_level = 6;
    opts.use_lms = 1;
    opts.use_xz = 1;
    opts.force_comp_flags = 1; // Guarantee comp_flags=1 (XZ)
    opts.force_submode = 2;    // Guarantee LpcLmsRice + use_lms=1
    opts.compute_replaygain = 1;
    opts.overwrite = 1;
    opts.profile_name = "cross-fixture";

    char err[256]{};
    int rc = zlaf_album_pack_files(inputs, 3, out_path.string().c_str(), &am, tr, &opts, err, sizeof(err));
    std::filesystem::remove_all(dir, ec);
    if (rc != ZLAF_OK) {
        std::cerr << "emit-fixture failed: " << err << "\n";
        return 1;
    }
    std::cout << "Emitted cross fixture: " << out_path.string() << "\n";
    return 0;
}

void test_crc32() {
    const char *vec = "123456789";
    uint32_t crc = zlaf_crc32_ieee(reinterpret_cast<const uint8_t *>(vec), 9);
    CHECK(crc == 0xCBF43926u, "IEEE CRC-32 standard check vector");
}

void test_json_schema() {
    using namespace zlaf::json;
    Value v;
    std::string err;
    CHECK(parse(R"({"schema_version":1,"container_mode":"single","encoder":{"name":"test","version":"1.0"},"audio":{"sample_rate":44100,"channels":2,"bit_depth":16,"total_samples":100},"album_metadata":{"album":null},"artwork_blobs":[],"tracks":[{"index":1,"title":"A","start_sample":0,"end_sample":100,"pregap_samples":0,"first_chunk_index":0,"chunk_sample_offset":0,"art_id":null,"replaygain_track_db":-5.2,"replaygain_track_peak":0.9}]})", v, err), "Valid JSON parse");
    CHECK(validate_album_manifest(v, err), std::string("Valid manifest: ") + err);

    // additionalProperties: false rejection
    Value bad;
    CHECK(parse(R"({"schema_version":1,"extra":1,"container_mode":"single","encoder":{"name":"t","version":"1"},"audio":{"sample_rate":44100,"channels":2,"bit_depth":16,"total_samples":1},"artwork_blobs":[],"tracks":[{"index":1,"start_sample":0,"end_sample":1,"first_chunk_index":0,"chunk_sample_offset":0}]})", bad, err), "Parse extra key");
    CHECK(!validate_album_manifest(bad, err), "Reject unexpected root property");

    // Bad schema version
    CHECK(parse(R"({"schema_version":2,"container_mode":"single","encoder":{"name":"t","version":"1"},"audio":{"sample_rate":44100,"channels":2,"bit_depth":16,"total_samples":1},"artwork_blobs":[],"tracks":[{"index":1,"start_sample":0,"end_sample":1,"first_chunk_index":0,"chunk_sample_offset":0}]})", bad, err), "Parse schema_version 2");
    CHECK(!validate_album_manifest(bad, err), "Reject schema_version != 1");

    // Valid per-track format overrides
    CHECK(parse(R"({"schema_version":1,"container_mode":"album","encoder":{"name":"t","version":"1"},"audio":{"sample_rate":44100,"channels":2,"bit_depth":24,"total_samples":20},"artwork_blobs":[],"tracks":[{"index":1,"start_sample":0,"end_sample":10,"first_chunk_index":0,"chunk_sample_offset":0},{"index":2,"start_sample":10,"end_sample":20,"first_chunk_index":1,"chunk_sample_offset":0,"sample_rate":96000,"channels":1,"bit_depth":16}]})", v, err), "Parse hetero manifest");
    CHECK(validate_album_manifest(v, err), std::string("Valid hetero manifest: ") + err);

    // Invalid per-track sample_rate / channels / bit_depth
    CHECK(parse(R"({"schema_version":1,"container_mode":"album","encoder":{"name":"t","version":"1"},"audio":{"sample_rate":44100,"channels":2,"bit_depth":16,"total_samples":1},"artwork_blobs":[],"tracks":[{"index":1,"start_sample":0,"end_sample":1,"first_chunk_index":0,"chunk_sample_offset":0,"sample_rate":999999}]})", bad, err), "Parse bad track sr");
    CHECK(!validate_album_manifest(bad, err), "Reject track sample_rate > 768000");
    CHECK(parse(R"({"schema_version":1,"container_mode":"album","encoder":{"name":"t","version":"1"},"audio":{"sample_rate":44100,"channels":2,"bit_depth":16,"total_samples":1},"artwork_blobs":[],"tracks":[{"index":1,"start_sample":0,"end_sample":1,"first_chunk_index":0,"chunk_sample_offset":0,"channels":9}]})", bad, err), "Parse bad track ch");
    CHECK(!validate_album_manifest(bad, err), "Reject track channels > 8");
    CHECK(parse(R"({"schema_version":1,"container_mode":"album","encoder":{"name":"t","version":"1"},"audio":{"sample_rate":44100,"channels":2,"bit_depth":16,"total_samples":1},"artwork_blobs":[],"tracks":[{"index":1,"start_sample":0,"end_sample":1,"first_chunk_index":0,"chunk_sample_offset":0,"bit_depth":20}]})", bad, err), "Parse bad track bd");
    CHECK(!validate_album_manifest(bad, err), "Reject track bit_depth not in {8,16,24,32}");

    // Trailing junk
    CHECK(!parse("{\"a\":1} junk", bad, err), "Reject trailing garbage");
}

void test_v6_chunk_codec_matrix() {
    for (uint8_t bd : {uint8_t(8), uint8_t(16), uint8_t(24), uint8_t(32)}) {
        auto pcm = make_sine_pcm(48000, 2, bd, 1024, 440.0, 0.7);
        for (uint8_t decorr = 0; decorr <= 3; ++decorr) {
            for (uint8_t sm : {uint8_t(1), uint8_t(2)}) {
                for (uint8_t lms = 0; lms <= 1; ++lms) {
                    if (sm != 2 && lms == 1) continue;
                    for (uint8_t cf = 0; cf <= 1; ++cf) {
                        zlaf_v6_chunk_encode_params_t p{};
                        p.num_frames = 1024;
                        p.channels = 2;
                        p.bit_depth = bd;
                        p.decorr_mode = decorr;
                        p.sub_mode_hint = sm;
                        p.use_lms = lms;
                        p.comp_flags = cf;
                        p.part_size = 128;
                        p.compression_level = 3;

                        uint8_t *enc = nullptr;
                        size_t enc_len = 0;
                        CHECK(zlaf_v6_chunk_encode(pcm.data(), pcm.size(), &p, &enc, &enc_len) == ZLAF_OK, "chunk encode");

                        uint32_t df = 0;
                        uint8_t dch = 0, dbd = 0;
                        uint8_t *dec = nullptr;
                        size_t dec_len = 0;
                        CHECK(zlaf_v6_chunk_decode(enc, enc_len, &df, &dch, &dbd, &dec, &dec_len) == ZLAF_OK, "chunk decode");
                        CHECK(df == 1024 && dch == 2 && dbd == bd && dec_len == pcm.size(), "chunk dims match");
                        CHECK(std::memcmp(dec, pcm.data(), pcm.size()) == 0, "chunk PCM bit-exact match");
                        zlaf_free_buffer(enc);
                        zlaf_free_buffer(dec);
                    }
                }
            }
        }
    }

    // Constant sub-mode test (all-zero silence)
    std::vector<uint8_t> sil(2048 * 2 * 2, 0);
    zlaf_v6_chunk_encode_params_t p{};
    p.num_frames = 2048; p.channels = 2; p.bit_depth = 16; p.sub_mode_hint = 0; p.comp_flags = 0;
    uint8_t *enc = nullptr; size_t enc_len = 0;
    CHECK(zlaf_v6_chunk_encode(sil.data(), sil.size(), &p, &enc, &enc_len) == ZLAF_OK, "constant encode");
    CHECK(enc_len < 64, "constant chunk compresses to tiny size");
    uint8_t *dec = nullptr; size_t dec_len = 0;
    CHECK(zlaf_v6_chunk_decode(enc, enc_len, nullptr, nullptr, nullptr, &dec, &dec_len) == ZLAF_OK, "constant decode");
    CHECK(dec_len == sil.size() && std::memcmp(dec, sil.data(), sil.size()) == 0, "constant PCM exact");
    zlaf_free_buffer(enc); zlaf_free_buffer(dec);

    // 6-channel 24-bit test
    auto pcm6 = make_sine_pcm(48000, 6, 24, 512, 330.0, 0.5);
    zlaf_v6_chunk_encode_params_t p6{};
    p6.num_frames = 512; p6.channels = 6; p6.bit_depth = 24; p6.decorr_mode = 0;
    p6.sub_mode_hint = 0xFF; p6.use_lms = 1; p6.comp_flags = 1;
    CHECK(zlaf_v6_chunk_encode(pcm6.data(), pcm6.size(), &p6, &enc, &enc_len) == ZLAF_OK, "6ch 24-bit encode");
    CHECK(zlaf_v6_chunk_decode(enc, enc_len, nullptr, nullptr, nullptr, &dec, &dec_len) == ZLAF_OK, "6ch 24-bit decode");
    CHECK(dec_len == pcm6.size() && std::memcmp(dec, pcm6.data(), pcm6.size()) == 0, "6ch 24-bit exact");
    zlaf_free_buffer(enc); zlaf_free_buffer(dec);
}

void test_pack_determinism_dedup_verify_edit(const std::filesystem::path &tmp) {
    const uint32_t sr = 44100;
    auto p1 = make_sine_pcm(sr, 2, 16, 44100, 440.0, 0.5);
    auto p2 = make_sine_pcm(sr, 2, 16, 22050, 554.37, 0.4);
    auto p3 = make_sine_pcm(sr, 2, 16, 33075, 659.25, 0.3);
    auto png = make_test_png(32, 32, 20, 180, 90);

    auto w1 = tmp / "a1.wav", w2 = tmp / "a2.wav", w3 = tmp / "a3.wav";
    zlaf::write_riff_wav_pcm(w1, 2, 2, sr, p1.data(), p1.size());
    zlaf::write_riff_wav_pcm(w2, 2, 2, sr, p2.data(), p2.size());
    zlaf::write_riff_wav_pcm(w3, 2, 2, sr, p3.data(), p3.size());
    for (const auto &wp : {w1, w2, w3}) {
        zlaf_media_tags_t mt{};
        mt.artwork_data = png.data();
        mt.artwork_len = png.size();
        zlaf_write_media_tags(wp.string().c_str(), &mt, 0, 1, 0);
    }

    const std::string s1 = w1.string(), s2 = w2.string(), s3 = w3.string();
    const char *ins[3] = {s1.c_str(), s2.c_str(), s3.c_str()};

    auto out1 = tmp / "alb_1t.7zlaf";
    auto out16 = tmp / "alb_16t.7zlaf";
    zlaf_album_pack_options_t o{};
    o.chunk_frames = 8192;
    o.worker_threads = 1;
    o.compression_level = 5;
    o.use_lms = 1;
    o.use_xz = 1;
    o.force_comp_flags = -1;
    o.force_submode = -1;
    o.compute_replaygain = 1;
    o.overwrite = 1;

    char err[256]{};
    CHECK(zlaf_album_pack_files(ins, 3, out1.string().c_str(), nullptr, nullptr, &o, err, sizeof(err)) == ZLAF_OK, "pack 1 thread");
    o.worker_threads = 16;
    CHECK(zlaf_album_pack_files(ins, 3, out16.string().c_str(), nullptr, nullptr, &o, err, sizeof(err)) == ZLAF_OK, "pack 16 threads");

    auto b1 = read_all(out1);
    auto b16 = read_all(out16);
    CHECK(b1.size() == b16.size() && b1 == b16, "1-thread and 16-thread outputs are byte-identical!");

    // Artwork dedup check: 3 tracks shared identical PNG -> only 1 blob stored
    zlaf_album_probe_t probe{};
    CHECK(zlaf_album_probe_file(out1.string().c_str(), &probe, err, sizeof(err)) == ZLAF_OK, "probe v6 album");
    CHECK(probe.is_album == 1 && probe.track_count == 3, "album has 3 tracks");
    CHECK((probe.flags & ZLAF_V6_FLAG_HETEROGENEOUS_TRACKS) == 0u, "uniform album must NOT set HETEROGENEOUS_TRACKS flag");
    CHECK(probe.artwork_count == 1, "artwork deduplicated from 3 -> 1 blob");
    CHECK(probe.album_meta.has_replaygain_album_db == 1, "album ReplayGain populated");
    if (probe.manifest_json) {
        zlaf::json::Value mval;
        std::string jerr;
        CHECK(zlaf::json::parse(std::string_view(probe.manifest_json, probe.manifest_json_len), mval, jerr), "parse uniform manifest");
        if (const auto *vt = mval.find("tracks"); vt && vt->is_array()) {
            for (const auto &to : vt->array_val) {
                CHECK(!to.find("sample_rate") && !to.find("channels") && !to.find("bit_depth"),
                      "uniform album omits per-track format keys in manifest JSON");
            }
        }
    }
    zlaf_album_free_probe(&probe);

    // Decode virtual track 2 and compare exact PCM
    zlaf_decoded_audio_t d2{};
    CHECK(zlaf_album_decode_track_to_pcm(out1.string().c_str(), 2, 1, nullptr, &d2, err, sizeof(err)) == ZLAF_OK, "decode track 2");
    CHECK(d2.pcm_len == p2.size() && std::memcmp(d2.pcm_data, p2.data(), p2.size()) == 0, "virtual track 2 PCM exact");
    zlaf_free_decoded_audio(&d2);

    // Full verify OK
    zlaf_album_verify_report_t vr{};
    CHECK(zlaf_album_verify_file(out1.string().c_str(), 0, nullptr, &vr) == ZLAF_OK && vr.ok == 1, "full verify passes");
    CHECK(vr.chunks_checked > 0 && vr.tracks_checked == 3, "verify checked all chunks/tracks");

    // Single-bit flip in chunk belonging to track 2
    auto tampered = tmp / "alb_tampered.7zlaf";
    auto tb = b1;
    zlaf_album_track_info_t *trs = nullptr; uint32_t tcnt = 0;
    CHECK(zlaf_album_get_tracks_file(out1.string().c_str(), &trs, &tcnt, nullptr, nullptr, nullptr, err, sizeof(err)) == ZLAF_OK, "get tracks");
    const uint32_t t2_chunk = trs[1].first_chunk_index;
    CHECK(tb.size() >= 64, "container header >= 64 bytes");
    const uint64_t tbl_off = load_u64_unaligned(tb.data() + 16);
    const uint64_t entry_off = tbl_off + static_cast<uint64_t>(t2_chunk) * 20ULL;
    CHECK(entry_off + sizeof(uint64_t) <= tb.size(), "seek table entry within file bounds");
    const uint64_t t2_rel = load_u64_unaligned(tb.data() + entry_off);
    CHECK(64ULL + t2_rel + 12ULL < tb.size(), "target chunk byte within file bounds");
    tb[static_cast<size_t>(64ULL + t2_rel + 12ULL)] ^= 0x01u;
    std::free(trs);
    {
        std::ofstream ofs(tampered, std::ios::binary | std::ios::trunc);
        ofs.write(reinterpret_cast<const char *>(tb.data()), static_cast<std::streamsize>(tb.size()));
    }
    CHECK(zlaf_album_verify_file(tampered.string().c_str(), 0, nullptr, &vr) == ZLAF_ERR_VERIFY_FAILED, "tampered verify fails");
    CHECK(vr.failed_chunk_index == static_cast<int32_t>(t2_chunk), "pinned exact failed chunk index");
    CHECK(vr.failed_track_index == 2, "pinned exact failed track index");

    // Zero-reencode unpack & re-merge round-trip
    auto unpack_dir = tmp / "unpacked_v6";
    uint32_t unpacked = 0;
    CHECK(zlaf_album_unpack_fast(out1.string().c_str(), unpack_dir.string().c_str(), nullptr, &unpacked, err, sizeof(err)) == ZLAF_OK, "unpack v6 fast");
    CHECK(unpacked == 3, "unpacked 3 tracks");

    // Two-tier in-place edit (Tier 1 metadata-only keeps audio section byte-identical)
    const uint64_t orig_audio_end = load_u64_unaligned(b1.data() + 16);
    zlaf_album_edit_options_t eo{};
    zlaf_album_metadata_t new_am{};
    std::strcpy(new_am.album, "Edited Album Title");
    eo.album_meta_override = &new_am;
    eo.apply_album_meta = 1;
    CHECK(zlaf_album_edit_inplace(out1.string().c_str(), &eo, err, sizeof(err)) == ZLAF_OK, "tier 1 edit inplace");
    CHECK(eo.used_inplace_tail == 1, "metadata edit used Tier 1 tail rewrite");
    auto b_after_t1 = read_all(out1);
    CHECK(std::memcmp(b1.data() + 64, b_after_t1.data() + 64, static_cast<size_t>(orig_audio_end - 64)) == 0, "Tier 1 kept audio section untouched");

    // Tier 2 artwork removal GC shrinks file on disk
    const uint64_t size_before_gc = std::filesystem::file_size(out1);
    zlaf_album_edit_options_t eo2{};
    eo2.remove_art_id = "art_0";
    CHECK(zlaf_album_edit_inplace(out1.string().c_str(), &eo2, err, sizeof(err)) == ZLAF_OK, "tier 2 GC edit");
    CHECK(eo2.used_inplace_tail == 0, "artwork removal triggered Tier 2 GC");
    const uint64_t size_after_gc = std::filesystem::file_size(out1);
    CHECK(size_after_gc < size_before_gc, "Tier 2 GC shrunk file size on disk");
    CHECK(zlaf_album_verify_file(out1.string().c_str(), 0, nullptr, &vr) == ZLAF_OK, "post-GC verify OK");

    // In-place ReplayGain tagging
    zlaf_album_metadata_t rg_out{};
    CHECK(zlaf_album_rg_tag_inplace(out1.string().c_str(), &rg_out, err, sizeof(err)) == ZLAF_OK, "rg-tag inplace");
    CHECK(rg_out.has_replaygain_album_db == 1 && rg_out.has_replaygain_album_peak == 1, "rg-tag updated album RG");

    // Export split WAV + single WAV + CUE
    auto split_dir = tmp / "export_split";
    zlaf_album_export_options_t xopts{};
    xopts.split_tracks = 1; xopts.overwrite = 1;
    CHECK(zlaf_album_export_wav(out16.string().c_str(), split_dir.string().c_str(), &xopts, err, sizeof(err)) == ZLAF_OK, "export split WAV");
    auto single_wav = tmp / "exported.wav";
    xopts.split_tracks = 0; xopts.write_cue = 1; xopts.force_rf64 = 1;
    CHECK(zlaf_album_export_wav(out16.string().c_str(), single_wav.string().c_str(), &xopts, err, sizeof(err)) == ZLAF_OK, "export RF64 + CUE");
    auto cue_path = single_wav; cue_path.replace_extension(".cue");
    CHECK(std::filesystem::exists(cue_path), "CUE sheet generated");

    // Parse generated CUE and verify RF64 WAV header
    zlaf_cue_sheet_t cue{};
    CHECK(zlaf_cue_parse_file(cue_path.string().c_str(), 0, &cue, err, sizeof(err)) == ZLAF_OK, "parse generated CUE");
    CHECK(cue.track_count == 3, "CUE has 3 tracks");
    zlaf_album_free_cue(&cue);
    zlaf::WavPcmData rf64_probe{};
    CHECK(zlaf::probe_riff_wav_pcm(single_wav, rf64_probe) == ZLAF_OK, "probe RF64 ds64");
    CHECK(rf64_probe.num_frames == 44100 + 22050 + 33075, "RF64 frame count exact");
}

void test_v5_zero_reencode_merge_unpack(const std::filesystem::path &tmp) {
    const uint32_t sr = 44100;
    auto p1 = make_sine_pcm(sr, 2, 16, 22050, 440.0, 0.5);
    auto p2 = make_sine_pcm(sr, 2, 16, 22050, 660.0, 0.5);
    auto png = make_test_png(16, 16, 200, 60, 40);

    zlaf_encode_options_t eopt{};
    eopt.backend = ZLAF_BACKEND_V6_STANDARD;
    eopt.tags_json = R"({"title":"V5 Song","artist":"Legacy"})";
    eopt.artwork_data = png.data();
    eopt.artwork_len = png.size();

    uint8_t *v5a = nullptr, *v5b = nullptr;
    size_t v5a_len = 0, v5b_len = 0;
    CHECK(zlaf_encode_pcm_to_v5_buffer(p1.data(), p1.size(), 2, 2, sr, &eopt, &v5a, &v5a_len, nullptr) == ZLAF_OK, "encode v5 A");
    CHECK(zlaf_encode_pcm_to_v5_buffer(p2.data(), p2.size(), 2, 2, sr, &eopt, &v5b, &v5b_len, nullptr) == ZLAF_OK, "encode v5 B");

    /* Phase 2 (BZMR cutover): the single-track encoder now writes 7ZLAF\x08.
     * Synthesise the legacy v5 wire frames this test was written against by
     * patching the version byte \x08 -> \x05 (the two containers share the
     * 40-byte header layout; only the payload codec differs — v5 files on
     * disk carry XZ, and the merge path is codec-agnostic, but the v5 probe
     * path and the legacy-readability contract are what this test exercises).
     * The v8-native merge/unpack behaviour is covered by test_lib7zlaf's
     * test_v8_cutover_and_legacy_xz and by the v8 pack tests below. */
    for (uint8_t *v5 : {v5a, v5b}) {
        if (v5) v5[5] = 0x05;
    }

    auto fa = tmp / "v5a.7zlaf", fb = tmp / "v5b.7zlaf";
    { std::ofstream o(fa, std::ios::binary); o.write(reinterpret_cast<char *>(v5a), v5a_len); }
    { std::ofstream o(fb, std::ios::binary); o.write(reinterpret_cast<char *>(v5b), v5b_len); }

    auto merged = tmp / "merged_v5.7zlaf";
    std::string sa = fa.string(), sb = fb.string();
    const char *ins[2] = {sa.c_str(), sb.c_str()};
    char err[256]{};
    CHECK(zlaf_album_merge_fast(ins, 2, merged.string().c_str(), nullptr, 1, nullptr, err, sizeof(err)) == ZLAF_OK, "merge v5 fast");

    zlaf_album_probe_t probe{};
    CHECK(zlaf_album_probe_file(merged.string().c_str(), &probe, err, sizeof(err)) == ZLAF_OK, "probe merged v5 album");
    CHECK((probe.flags & ZLAF_V6_FLAG_V5_TRACK_FRAMES) != 0, "kFlagV5TrackFrames set");
    CHECK(probe.artwork_count == 1, "7ZART decoded and deduped to 1 blob");
    zlaf_album_free_probe(&probe);

    // Check raw extracted artwork is valid PNG/JPEG/WebP (not 7ZART!)
    uint8_t *art = nullptr; size_t art_len = 0; char mime[64]{};
    CHECK(zlaf_album_extract_artwork_file(merged.string().c_str(), "art_0", &art, &art_len, mime, sizeof(mime), err, sizeof(err)) == ZLAF_OK, "extract v5 art");
    CHECK(std::strcmp(mime, "image/png") == 0 || std::strcmp(mime, "image/jpeg") == 0, "extracted art mime is standard PNG/JPEG");
    zlaf_free_buffer(art);

    // Decode track 1 via V6 reader
    zlaf_decoded_audio_t d1{};
    CHECK(zlaf_album_decode_track_to_pcm(merged.string().c_str(), 1, 1, nullptr, &d1, err, sizeof(err)) == ZLAF_OK, "decode wrapped v5 track 1");
    CHECK(d1.pcm_len == p1.size() && std::memcmp(d1.pcm_data, p1.data(), p1.size()) == 0, "wrapped v5 PCM exact");
    zlaf_free_decoded_audio(&d1);

    // Unpack verbatim back to standalone v5 files and compare bytes!
    auto out_dir = tmp / "unpack_v5";
    uint32_t wcnt = 0;
    std::vector<std::string> unpack_msgs;
    zlaf_album_unpack_options_t uopts{};
    uopts.overwrite = 1;
    uopts.verify_crc = 1;
    uopts.progress_cb = [](const char *msg, void *ud) {
        if (msg) static_cast<std::vector<std::string> *>(ud)->emplace_back(msg);
    };
    uopts.progress_user_data = &unpack_msgs;
    CHECK(zlaf_album_unpack_fast(merged.string().c_str(), out_dir.string().c_str(), &uopts, &wcnt, err, sizeof(err)) == ZLAF_OK, "unpack v5 fast");
    CHECK(wcnt == 2, "unpacked 2 v5 files");
    CHECK(unpack_msgs.size() >= 3, "unpack progress_cb fired per track + completion");
    auto u1 = read_all(out_dir / "01 - V5 Song.7zlaf");
    CHECK(u1.size() == v5a_len && std::memcmp(u1.data(), v5a, v5a_len) == 0, "unpacked v5 frame is byte-identical!");

    // Verify zlaf_album_get_chunks_file on wrapped-v5 container
    zlaf_album_chunk_info_t *v5_chunks = nullptr;
    uint32_t v5_chunk_count = 0;
    CHECK(zlaf_album_get_chunks_file(merged.string().c_str(), &v5_chunks, &v5_chunk_count, err, sizeof(err)) == ZLAF_OK, "get chunks on merged v5");
    CHECK(v5_chunk_count == 2 && v5_chunks != nullptr, "merged v5 has 2 chunk entries");
    if (v5_chunk_count == 2 && v5_chunks != nullptr) {
        zlaf_album_probe_t mp{};
        CHECK(zlaf_album_probe_file(merged.string().c_str(), &mp, err, sizeof(err)) == ZLAF_OK, "probe merged v5 for chunk check");
        uint64_t sum_bytes = 0;
        uint64_t expect_start = 0;
        for (uint32_t i = 0; i < v5_chunk_count; ++i) {
            CHECK(v5_chunks[i].is_v5_frame == 1, "wrapped v5 is_v5_frame == 1");
            CHECK(v5_chunks[i].sub_mode == 0xFFu, "wrapped v5 sub_mode == 0xFF");
            CHECK(v5_chunks[i].comp_flags == ZLAF_V6_COMP_XZ, "wrapped v5 comp_flags == XZ");
            CHECK(v5_chunks[i].decorr_mode == 0, "wrapped v5 decorr_mode == 0");
            CHECK(v5_chunks[i].start_sample == expect_start, "wrapped v5 contiguous start_sample");
            expect_start += v5_chunks[i].frame_count;
            sum_bytes += v5_chunks[i].byte_length;
        }
        CHECK(sum_bytes == mp.chunk_table_offset - mp.audio_section_offset, "wrapped v5 chunk bytes sum == audio section size");
        zlaf_album_free_probe(&mp);
    }
    zlaf_free_buffer(v5_chunks);

    zlaf_free_buffer(v5a);
    zlaf_free_buffer(v5b);
}

void test_get_chunks_and_pack_events(const std::filesystem::path &tmp) {
    const uint32_t sr = 44100;
    auto p1 = make_sine_pcm(sr, 2, 16, 22050, 440.0, 0.5);
    auto p2 = make_sine_pcm(sr, 2, 16, 16384, 660.0, 0.4);
    auto w1 = tmp / "ev1.wav";
    auto w2 = tmp / "ev2.wav";
    zlaf::write_riff_wav_pcm(w1, 2, 2, sr, p1.data(), p1.size());
    zlaf::write_riff_wav_pcm(w2, 2, 2, sr, p2.data(), p2.size());
    const std::string s1 = w1.string(), s2 = w2.string();
    const char *ins[2] = {s1.c_str(), s2.c_str()};

    struct PackSink {
        std::vector<zlaf_encode_phase_t> phases;
        std::vector<float> progress;
        std::vector<std::string> text_msgs;
        bool struct_size_ok = true;
        bool mono_progress = true;
        bool publish_ok = false;
    } sink;

    auto out_1t = tmp / "ev_1t.7zlaf";
    auto out_4t = tmp / "ev_4t.7zlaf";
    auto out_raw = tmp / "ev_raw.7zlaf";
    char err[256]{};

    zlaf_album_pack_options_t o1{};
    o1.chunk_frames = 8192;
    o1.worker_threads = 1;
    o1.compression_level = 5;
    o1.use_lms = 1;
    o1.use_xz = 1;
    o1.force_comp_flags = -1;
    o1.force_submode = -1;
    o1.compute_replaygain = 1;
    o1.overwrite = 1;
    CHECK(zlaf_album_pack_files(ins, 2, out_1t.string().c_str(), nullptr, nullptr, &o1, err, sizeof(err)) == ZLAF_OK, "pack 1t for event determinism");

    zlaf_album_pack_options_t o4 = o1;
    o4.worker_threads = 4;
    o4.progress_cb = [](const char *msg, void *ud) {
        if (msg) static_cast<PackSink *>(ud)->text_msgs.emplace_back(msg);
    };
    o4.progress_user_data = &sink;
    o4.event_cb = [](const zlaf_encode_progress_event_t *ev, void *ud) {
        auto *s = static_cast<PackSink *>(ud);
        if (!ev) return;
        if (ev->struct_size != sizeof(zlaf_encode_progress_event_t)) s->struct_size_ok = false;
        if (!s->progress.empty() && ev->progress_01 < s->progress.back()) s->mono_progress = false;
        s->phases.push_back(ev->phase);
        s->progress.push_back(ev->progress_01);
        if (ev->phase == ZLAF_PHASE_PUBLISH) {
            s->publish_ok = (ev->temp_flush_ok == 1 && ev->atomic_rename_ok == 1 &&
                             ev->bitrate_kbps > 0.0 && ev->realtime_x > 0.0);
        }
    };
    o4.event_user_data = &sink;
    CHECK(zlaf_album_pack_files(ins, 2, out_4t.string().c_str(), nullptr, nullptr, &o4, err, sizeof(err)) == ZLAF_OK, "pack 4t with event_cb");

    auto b1 = read_all(out_1t);
    auto b4 = read_all(out_4t);
    CHECK(b1.size() == b4.size() && b1 == b4, "1-thread vs 4-thread pack byte-identical with events");
    CHECK(sink.struct_size_ok, "pack event struct_size matches");
    CHECK(sink.mono_progress, "pack event progress_01 strictly non-decreasing");
    CHECK(!sink.progress.empty() && sink.progress.back() == 1.0f, "pack event ends at 1.0");
    CHECK(!sink.text_msgs.empty(), "pack progress_cb fired");
    CHECK(sink.publish_ok, "pack PUBLISH event populated flags and rates");
    auto has_phase = [&](zlaf_encode_phase_t p) {
        return std::find(sink.phases.begin(), sink.phases.end(), p) != sink.phases.end();
    };
    CHECK(has_phase(ZLAF_PHASE_PROBE) && has_phase(ZLAF_PHASE_METADATA_ART) &&
              has_phase(ZLAF_PHASE_CONFIG) && has_phase(ZLAF_PHASE_STREAM) &&
              has_phase(ZLAF_PHASE_VERIFY) && has_phase(ZLAF_PHASE_PUBLISH),
          "pack emits all 6 phases");

    // Inspect ZCK\x06 chunks (auto comp_flags)
    zlaf_album_probe_t pr{};
    CHECK(zlaf_album_probe_file(out_4t.string().c_str(), &pr, err, sizeof(err)) == ZLAF_OK, "probe 4t v6");
    zlaf_album_chunk_info_t *chunks = nullptr;
    uint32_t ccount = 0;
    CHECK(zlaf_album_get_chunks_file(out_4t.string().c_str(), &chunks, &ccount, err, sizeof(err)) == ZLAF_OK, "get_chunks on ZCK v6");
    CHECK(ccount == pr.chunk_count && ccount > 0 && chunks != nullptr, "chunk count matches probe");
    uint64_t sum_len = 0, run_sample = 0;
    for (uint32_t i = 0; i < ccount; ++i) {
        CHECK(chunks[i].is_v5_frame == 0, "ZCK v6 is_v5_frame == 0");
        CHECK(chunks[i].start_sample == run_sample, "ZCK v6 contiguous start_sample");
        CHECK(chunks[i].comp_flags == ZLAF_V6_COMP_RAW || chunks[i].comp_flags == ZLAF_V6_COMP_XZ, "ZCK v6 valid comp_flags");
        if (chunks[i].comp_flags == ZLAF_V6_COMP_XZ) {
            CHECK(chunks[i].sub_mode == 0xFEu, "XZ-compressed ZCK v6 sub_mode == 0xFE");
        } else {
            CHECK(chunks[i].sub_mode <= ZLAF_V6_SUBMODE_LPC_LMS, "raw ZCK v6 sub_mode in 0..2");
        }
        run_sample += chunks[i].frame_count;
        sum_len += chunks[i].byte_length;
    }
    CHECK(sum_len == pr.chunk_table_offset - pr.audio_section_offset, "ZCK v6 chunk bytes sum == audio section size");
    CHECK(run_sample == pr.total_samples, "ZCK v6 chunk frames sum == total_samples");
    zlaf_free_buffer(chunks);
    zlaf_album_free_probe(&pr);

    // Inspect raw-forced ZCK\x06 chunks
    zlaf_album_pack_options_t oraw = o1;
    oraw.force_comp_flags = 0;
    oraw.use_xz = 0;
    CHECK(zlaf_album_pack_files(ins, 2, out_raw.string().c_str(), nullptr, nullptr, &oraw, err, sizeof(err)) == ZLAF_OK, "pack raw ZCK v6");
    chunks = nullptr; ccount = 0;
    CHECK(zlaf_album_get_chunks_file(out_raw.string().c_str(), &chunks, &ccount, err, sizeof(err)) == ZLAF_OK, "get_chunks raw ZCK v6");
    CHECK(ccount > 0 && chunks != nullptr, "raw ZCK v6 has chunks");
    for (uint32_t i = 0; i < ccount; ++i) {
        CHECK(chunks[i].is_v5_frame == 0 && chunks[i].comp_flags == ZLAF_V6_COMP_RAW, "raw chunk comp_flags == RAW");
        CHECK(chunks[i].sub_mode <= ZLAF_V6_SUBMODE_LPC_LMS, "raw chunk exposes channel 0 sub_mode");
    }
    zlaf_free_buffer(chunks);

    // Invalid args / missing file
    CHECK(zlaf_album_get_chunks_file(nullptr, &chunks, &ccount, err, sizeof(err)) == ZLAF_ERR_INVALID_ARG, "get_chunks null path");
    CHECK(zlaf_album_get_chunks_file((tmp / "missing.7zlaf").string().c_str(), &chunks, &ccount, err, sizeof(err)) == ZLAF_ERR_IO, "get_chunks missing file");
}

void test_replaygain_and_limiter() {
    // 1 kHz stereo sine at 0.5 amplitude (-6.02 dBFS) -> ~ -6.71 LUFS, RG gain ~ -11.29 dB
    const uint32_t sr = 48000;
    auto pcm = make_sine_pcm(sr, 2, 16, sr, 1000.0, 0.5);
    zlaf_rg_result_t rg{};
    CHECK(zlaf_album_rg_analyze_pcm(pcm.data(), pcm.size(), sr, 2, 16, &rg) == ZLAF_OK, "RG analyze");
    CHECK(std::fabs(rg.integrated_lufs - (-6.71)) < 0.8, "1kHz 0.5 amp stereo LUFS accuracy");
    CHECK(std::fabs(rg.true_peak_linear - 0.458) < 0.1 || rg.true_peak_linear > 0.4, "true peak reasonable");

    // Limiter check: +18 dB boost must clamp <= -0.3 dBFS (0.96605)
    std::vector<float> buf(static_cast<size_t>(sr) * 2);
    for (uint32_t i = 0; i < sr; ++i) {
        float s = static_cast<float>(0.5 * std::sin(2.0 * kPi * 1000.0 * i / sr));
        buf[static_cast<size_t>(i) * 2] = s;
        buf[static_cast<size_t>(i) * 2 + 1] = -s;
    }
    CHECK(zlaf_album_rg_apply_limiter_f32(buf.data(), sr, sr, 2, 18.0, -0.3) == ZLAF_OK, "limiter run");
    float max_abs = 0.0f;
    for (float x : buf) max_abs = std::max(max_abs, std::fabs(x));
    CHECK(max_abs <= 0.967f, "limiter strictly enforced -0.3 dBFS ceiling");
}

void test_rfc9639_flac_synthetic(const std::filesystem::path &tmp) {
    // Build a minimal valid RFC 9639 FLAC file: STREAMINFO + VORBIS_COMMENT + 1 CONSTANT frame (192 samples, 16-bit, 1ch)
    std::vector<uint8_t> flac = {'f', 'L', 'a', 'C'};
    // STREAMINFO (type 0, length 34)
    flac.push_back(0x00);
    flac.push_back(0x00); flac.push_back(0x00); flac.push_back(34);
    flac.insert(flac.end(), {0x00, 0xC0, 0x00, 0xC0}); // min/max block = 192
    flac.insert(flac.end(), {0, 0, 0, 0, 0, 0});       // min/max frame = 0
    // sample_rate=44100 (20b), ch-1=0 (3b), bps-1=15 (5b), total_samples=192 (36b)
    uint64_t pack = (uint64_t(44100) << 44) | (uint64_t(0) << 41) | (uint64_t(15) << 36) | 192ULL;
    for (int b = 7; b >= 0; --b) flac.push_back(static_cast<uint8_t>((pack >> (b * 8)) & 0xFF));
    flac.insert(flac.end(), 16, 0); // MD5

    // VORBIS_COMMENT (type 4, is_last=1)
    std::string vendor = "zlaf";
    std::string tag = "TITLE=FlacTest";
    uint32_t vclen = 4 + static_cast<uint32_t>(vendor.size()) + 4 + 4 + static_cast<uint32_t>(tag.size());
    flac.push_back(0x84);
    flac.push_back(static_cast<uint8_t>((vclen >> 16) & 0xFF));
    flac.push_back(static_cast<uint8_t>((vclen >> 8) & 0xFF));
    flac.push_back(static_cast<uint8_t>(vclen & 0xFF));
    auto push_le32 = [&](uint32_t x) {
        flac.push_back(x & 0xFF); flac.push_back((x >> 8) & 0xFF);
        flac.push_back((x >> 16) & 0xFF); flac.push_back((x >> 24) & 0xFF);
    };
    push_le32(static_cast<uint32_t>(vendor.size()));
    flac.insert(flac.end(), vendor.begin(), vendor.end());
    push_le32(1);
    push_le32(static_cast<uint32_t>(tag.size()));
    flac.insert(flac.end(), tag.begin(), tag.end());

    // Frame header: sync 0xFFF8, bs_code=1 (192), sr_code=0 (from STREAMINFO), ch=0 (mono), bps=0 (from STREAMINFO), frame_num=0
    size_t fstart = flac.size();
    flac.push_back(0xFF); flac.push_back(0xF8);
    flac.push_back(0x10); // bs=1, sr=0
    flac.push_back(0x00); // ch=0, bps=0, rsv=0
    flac.push_back(0x00); // UTF-8 frame number 0
    // CRC-8 poly 0x07
    uint8_t crc8 = 0;
    for (size_t i = fstart; i < flac.size(); ++i) {
        crc8 ^= flac[i];
        for (int b = 0; b < 8; ++b) crc8 = (crc8 & 0x80) ? static_cast<uint8_t>((crc8 << 1) ^ 0x07) : static_cast<uint8_t>(crc8 << 1);
    }
    flac.push_back(crc8);
    // CONSTANT subframe (type 0, wasted 0): 0x00, value = 0x1234 (BE)
    flac.push_back(0x00);
    flac.push_back(0x12);
    flac.push_back(0x34);
    // CRC-16 poly 0x8005
    uint16_t crc16 = 0;
    for (size_t i = fstart; i < flac.size(); ++i) {
        crc16 ^= static_cast<uint16_t>(flac[i]) << 8;
        for (int b = 0; b < 8; ++b) crc16 = (crc16 & 0x8000) ? static_cast<uint16_t>((crc16 << 1) ^ 0x8005) : static_cast<uint16_t>(crc16 << 1);
    }
    flac.push_back(static_cast<uint8_t>(crc16 >> 8));
    flac.push_back(static_cast<uint8_t>(crc16 & 0xFF));

    auto fp = tmp / "synth.flac";
    { std::ofstream o(fp, std::ios::binary); o.write(reinterpret_cast<char *>(flac.data()), flac.size()); }

    zlaf_decoded_audio_t dec{};
    char err[256]{};
    CHECK(zlaf_flac_decode_file_to_pcm(fp.string().c_str(), 10, 50, nullptr, &dec, err, sizeof(err)) == ZLAF_OK, std::string("FLAC decode: ") + err);
    CHECK(dec.info.num_frames == 50 && dec.pcm_len == 100, "FLAC slice length exact");
    int16_t s0 = static_cast<int16_t>(dec.pcm_data[0] | (dec.pcm_data[1] << 8));
    CHECK(s0 == 0x1234, "FLAC constant sample exact");
    CHECK(dec.info.tags_json && std::string(dec.info.tags_json).find("FlacTest") != std::string::npos, "FLAC Vorbis title preserved");
    zlaf_free_decoded_audio(&dec);
}

void test_heterogeneous_compilation(const std::filesystem::path &tmp) {
    struct TrackSpec {
        uint32_t sample_rate;
        uint16_t channels;
        uint16_t bit_depth;
        uint32_t frames;
        double freq;
        double amp;
        const char *title;
        const char *filename;
        std::vector<uint8_t> pcm;
        std::string sha256;
        std::filesystem::path wav_path;
    };

    TrackSpec specs[4] = {
        {44100, 2, 24, 22050, 440.0, 0.50, "CD HiRes",   "m1.wav", {}, {}, {}},
        {48000, 2, 24, 24000, 554.37, 0.45, "Studio 48", "m2.wav", {}, {}, {}},
        {44100, 2, 16, 22050, 659.25, 0.40, "Red Book",  "m3.wav", {}, {}, {}},
        {96000, 1, 24, 48000, 880.0, 0.35, "Mono 96k",   "m4.wav", {}, {}, {}},
    };

    auto png = make_test_png(24, 24, 15, 110, 210);
    std::string path_strs[4];
    const char *inputs[4]{};
    zlaf_album_track_info_t overrides[4]{};

    for (size_t i = 0; i < 4; ++i) {
        specs[i].pcm = make_sine_pcm(
            specs[i].sample_rate, specs[i].channels, specs[i].bit_depth,
            specs[i].frames, specs[i].freq, specs[i].amp);
        specs[i].sha256 = zlaf::Sha256::hex_of(specs[i].pcm.data(), specs[i].pcm.size());
        specs[i].wav_path = tmp / specs[i].filename;
        CHECK(zlaf::write_riff_wav_pcm(
            specs[i].wav_path, specs[i].channels, specs[i].bit_depth / 8,
            specs[i].sample_rate, specs[i].pcm.data(), specs[i].pcm.size()) == ZLAF_OK,
            "write hetero source WAV");
        zlaf_media_tags_t mt{};
        mt.artwork_data = png.data();
        mt.artwork_len = png.size();
        zlaf_write_media_tags(specs[i].wav_path.string().c_str(), &mt, 0, 1, 0);

        path_strs[i] = specs[i].wav_path.string();
        inputs[i] = path_strs[i].c_str();
        overrides[i].index = static_cast<uint32_t>(i + 1);
        std::strcpy(overrides[i].title, specs[i].title);
        std::strcpy(overrides[i].artist, "Various Artists");
        // Leave sample_rate/channels/bit_depth = 0 to verify probed format usage
    }

    zlaf_album_metadata_t am{};
    std::strcpy(am.album, "Mixed Format Compilation");
    std::strcpy(am.album_artist, "Various Artists");

    zlaf_album_pack_options_t po{};
    po.chunk_frames = 8192;
    po.worker_threads = 4;
    po.compression_level = 5;
    po.use_lms = 1;
    po.use_xz = 1;
    po.force_comp_flags = -1;
    po.force_submode = -1;
    po.compute_replaygain = 1;
    po.overwrite = 1;

    auto comp_path = tmp / "hetero_comp.7zlaf";
    char err[512]{};
    CHECK(zlaf_album_pack_files(inputs, 4, comp_path.string().c_str(), &am, overrides, &po, err, sizeof(err)) == ZLAF_OK,
          std::string("pack 4-track heterogeneous compilation: ") + err);

    // Probe flags & artwork deduplication
    zlaf_album_probe_t probe{};
    CHECK(zlaf_album_probe_file(comp_path.string().c_str(), &probe, err, sizeof(err)) == ZLAF_OK, "probe hetero comp");
    CHECK(probe.is_album == 1 && probe.track_count == 4, "hetero comp has 4 tracks");
    CHECK((probe.flags & ZLAF_V6_FLAG_HETEROGENEOUS_TRACKS) != 0u, "HETEROGENEOUS_TRACKS flag set on mixed comp");
    CHECK(probe.artwork_count == 1, "shared cover art deduped to 1 blob across mixed tracks");
    CHECK(probe.sample_rate == 44100 && probe.channels == 2 && probe.bit_depth == 24, "container default = Track 1 format");
    CHECK(probe.album_meta.has_replaygain_album_db == 1 && probe.album_meta.has_replaygain_album_peak == 1,
          "album ReplayGain computed across mixed rates/channels");
    zlaf_album_free_probe(&probe);

    // Per-track metadata resolved accurately
    zlaf_album_track_info_t *trks = nullptr;
    uint32_t tcnt = 0;
    CHECK(zlaf_album_get_tracks_file(comp_path.string().c_str(), &trks, &tcnt, nullptr, nullptr, nullptr, err, sizeof(err)) == ZLAF_OK,
          "get tracks hetero comp");
    CHECK(tcnt == 4 && trks != nullptr, "got 4 tracks");
    for (size_t i = 0; i < 4 && i < tcnt; ++i) {
        CHECK(trks[i].sample_rate == specs[i].sample_rate, "resolved track sample_rate matches");
        CHECK(trks[i].channels == specs[i].channels, "resolved track channels matches");
        CHECK(trks[i].bit_depth == specs[i].bit_depth, "resolved track bit_depth matches");
        CHECK(trks[i].has_replaygain_track_db == 1 && trks[i].has_replaygain_track_peak == 1,
              "per-track ReplayGain populated");
    }
    std::free(trks);

    // Full verify PASS
    zlaf_album_verify_report_t vr{};
    CHECK(zlaf_album_verify_file(comp_path.string().c_str(), 0, nullptr, &vr) == ZLAF_OK && vr.ok == 1,
          std::string("verify hetero comp: ") + vr.error_message);
    CHECK(vr.tracks_checked == 4 && vr.chunks_checked > 0, "verify checked all 4 tracks & chunks");

    // Per-track decode bit-exact PCM + SHA-256 match against all 4 masters
    for (size_t i = 0; i < 4; ++i) {
        zlaf_decoded_audio_t dec{};
        CHECK(zlaf_album_decode_track_to_pcm(comp_path.string().c_str(), static_cast<uint32_t>(i + 1), 1, nullptr, &dec, err, sizeof(err)) == ZLAF_OK,
              std::string("decode hetero track ") + std::to_string(i + 1) + ": " + err);
        CHECK(dec.info.sample_rate == specs[i].sample_rate, "decoded sample_rate exact");
        CHECK(dec.info.channels == specs[i].channels, "decoded channels exact");
        CHECK(dec.info.sample_width * 8u == specs[i].bit_depth, "decoded bit_depth exact");
        CHECK(dec.info.num_frames == specs[i].frames, "decoded frame count exact");
        CHECK(dec.pcm_len == specs[i].pcm.size(), "decoded PCM byte length exact");
        CHECK(std::memcmp(dec.pcm_data, specs[i].pcm.data(), specs[i].pcm.size()) == 0, "decoded PCM bit-exact");
        CHECK(specs[i].sha256 == dec.pcm_sha256, "decoded PCM SHA-256 matches source master");
        zlaf_free_decoded_audio(&dec);
    }

    // Streaming reader never mixes frame strides across track boundaries
    {
        zlaf_album_reader_t *reader = nullptr;
        CHECK(zlaf_album_open(comp_path.string().c_str(), &reader, err, sizeof(err)) == ZLAF_OK, "open hetero reader");
        zlaf_album_reader_seek(reader, 0);
        std::vector<uint8_t> rbuf(131072 * 8); // comfortably larger than any single track
        for (size_t i = 0; i < 4; ++i) {
            uint32_t rsr = 0; uint16_t rch = 0, rbd = 0;
            CHECK(zlaf_album_reader_current_format(reader, &rsr, &rch, &rbd) == ZLAF_OK, "query reader current format");
            CHECK(rsr == specs[i].sample_rate && rch == specs[i].channels && rbd == specs[i].bit_depth,
                  "reader current format matches track");
            const size_t tfb = static_cast<size_t>(rch) * (rbd / 8u);
            uint32_t got = 0;
            // Deliberately request more frames than remain in this track to confirm boundary clamp
            CHECK(zlaf_album_reader_read(reader, rbuf.data(), specs[i].frames + 5000u, &got) == ZLAF_OK,
                  "stream read track");
            CHECK(got == specs[i].frames, "reader clamped read at track format boundary");
            CHECK(std::memcmp(rbuf.data(), specs[i].pcm.data(), specs[i].frames * tfb) == 0,
                  "stream read PCM bit-exact");
        }
        zlaf_album_close(reader);
    }

    // Zero-reencode unpack round-trip
    auto unpack_dir = tmp / "hetero_unpacked";
    uint32_t unpacked = 0;
    CHECK(zlaf_album_unpack_fast(comp_path.string().c_str(), unpack_dir.string().c_str(), nullptr, &unpacked, err, sizeof(err)) == ZLAF_OK,
          std::string("unpack hetero fast: ") + err);
    CHECK(unpacked == 4, "unpacked 4 standalone tracks");
    std::string unpacked_paths[4];
    const char *merge_inputs[4]{};
    for (size_t i = 0; i < 4; ++i) {
        char fname[128];
        std::snprintf(fname, sizeof(fname), "%02zu - %s.7zlaf", i + 1, specs[i].title);
        auto up = unpack_dir / fname;
        unpacked_paths[i] = up.string();
        merge_inputs[i] = unpacked_paths[i].c_str();

        zlaf_album_probe_t up_probe{};
        CHECK(zlaf_album_probe_file(up.string().c_str(), &up_probe, err, sizeof(err)) == ZLAF_OK, "probe unpacked track");
        CHECK(up_probe.sample_rate == specs[i].sample_rate &&
              up_probe.channels == specs[i].channels &&
              up_probe.bit_depth == specs[i].bit_depth,
              "unpacked track manifest preserves native format");
        CHECK((up_probe.flags & ZLAF_V6_FLAG_HETEROGENEOUS_TRACKS) == 0u,
              "unpacked single-track container clears HETEROGENEOUS_TRACKS");
        zlaf_album_free_probe(&up_probe);

        zlaf_decoded_audio_t udec{};
        CHECK(zlaf_album_decode_track_to_pcm(up.string().c_str(), static_cast<uint32_t>(i + 1), 1, nullptr, &udec, err, sizeof(err)) == ZLAF_OK,
              "decode unpacked track");
        CHECK(udec.pcm_len == specs[i].pcm.size() &&
              std::memcmp(udec.pcm_data, specs[i].pcm.data(), specs[i].pcm.size()) == 0,
              "unpacked track PCM bit-exact");
        zlaf_free_decoded_audio(&udec);
    }

    // Mixed fast merge round-trip
    auto remerged = tmp / "hetero_remerged.7zlaf";
    CHECK(zlaf_album_merge_fast(merge_inputs, 4, remerged.string().c_str(), &am, 1, nullptr, err, sizeof(err)) == ZLAF_OK,
          std::string("merge_fast mixed v6 inputs: ") + err);
    zlaf_album_probe_t rprobe{};
    CHECK(zlaf_album_probe_file(remerged.string().c_str(), &rprobe, err, sizeof(err)) == ZLAF_OK, "probe remerged hetero");
    CHECK((rprobe.flags & ZLAF_V6_FLAG_HETEROGENEOUS_TRACKS) != 0u, "remerged sets HETEROGENEOUS_TRACKS");
    CHECK(rprobe.artwork_count == 1, "remerged deduped artwork");
    zlaf_album_free_probe(&rprobe);
    CHECK(zlaf_album_verify_file(remerged.string().c_str(), 0, nullptr, &vr) == ZLAF_OK && vr.ok == 1,
          "verify remerged hetero passes");
    for (size_t i = 0; i < 4; ++i) {
        zlaf_decoded_audio_t dec{};
        CHECK(zlaf_album_decode_track_to_pcm(remerged.string().c_str(), static_cast<uint32_t>(i + 1), 1, nullptr, &dec, err, sizeof(err)) == ZLAF_OK,
              "decode remerged track");
        CHECK(specs[i].sha256 == dec.pcm_sha256, "remerged track SHA-256 bit-exact");
        zlaf_free_decoded_audio(&dec);
    }

    // Split-track WAV export round-trip
    auto split_dir = tmp / "hetero_split_wav";
    zlaf_album_export_options_t xo{};
    xo.split_tracks = 1;
    xo.overwrite = 1;
    CHECK(zlaf_album_export_wav(comp_path.string().c_str(), split_dir.string().c_str(), &xo, err, sizeof(err)) == ZLAF_OK,
          std::string("export split WAV hetero: ") + err);
    for (size_t i = 0; i < 4; ++i) {
        char fname[128];
        std::snprintf(fname, sizeof(fname), "%02zu - %s.wav", i + 1, specs[i].title);
        zlaf::WavPcmData w{};
        CHECK(zlaf::read_riff_wav_pcm(split_dir / fname, w) == ZLAF_OK, "read exported split WAV");
        CHECK(w.sample_rate == specs[i].sample_rate &&
              w.channels == specs[i].channels &&
              static_cast<uint16_t>(w.sample_width * 8u) == specs[i].bit_depth,
              "exported split WAV format exact");
        CHECK(w.pcm.size() == specs[i].pcm.size() &&
              std::memcmp(w.pcm.data(), specs[i].pcm.data(), specs[i].pcm.size()) == 0,
              "exported split WAV PCM bit-exact");
    }

    // Single monolithic WAV+CUE must fail cleanly with descriptive message
    auto mono_wav = tmp / "hetero_mono.wav";
    xo.split_tracks = 0;
    xo.write_cue = 1;
    err[0] = '\0';
    int mono_rc = zlaf_album_export_wav(comp_path.string().c_str(), mono_wav.string().c_str(), &xo, err, sizeof(err));
    CHECK(mono_rc == ZLAF_ERR_INVALID_ARG, "monolithic WAV export rejected on hetero comp");
    std::string mono_err(err);
    CHECK(mono_err.find("--split") != std::string::npos && mono_err.find("48000") != std::string::npos,
          std::string("monolithic WAV error advises --split and names differing track format: ") + mono_err);

    // Edit in-place preserves per-track formats & HETEROGENEOUS_TRACKS flag
    zlaf_album_edit_options_t eo{};
    zlaf_album_metadata_t new_am = am;
    std::strcpy(new_am.album, "Edited Mixed Compilation");
    eo.album_meta_override = &new_am;
    eo.apply_album_meta = 1;
    CHECK(zlaf_album_edit_inplace(comp_path.string().c_str(), &eo, err, sizeof(err)) == ZLAF_OK,
          std::string("edit inplace hetero: ") + err);
    CHECK(zlaf_album_probe_file(comp_path.string().c_str(), &probe, err, sizeof(err)) == ZLAF_OK, "probe edited hetero");
    CHECK((probe.flags & ZLAF_V6_FLAG_HETEROGENEOUS_TRACKS) != 0u, "edit inplace preserved HETEROGENEOUS_TRACKS");
    zlaf_album_free_probe(&probe);

    // In-place ReplayGain tagging works across heterogeneous tracks
    zlaf_album_metadata_t rg_out{};
    CHECK(zlaf_album_rg_tag_inplace(comp_path.string().c_str(), &rg_out, err, sizeof(err)) == ZLAF_OK,
          std::string("rg-tag inplace hetero: ") + err);
    CHECK(rg_out.has_replaygain_album_db == 1 && rg_out.has_replaygain_album_peak == 1,
          "rg-tag inplace populated album RG on hetero comp");
    CHECK(zlaf_album_verify_file(comp_path.string().c_str(), 0, nullptr, &vr) == ZLAF_OK && vr.ok == 1,
          "post-rg-tag verify hetero passes");
}

void test_v7_pcm_roundtrip_and_events(const std::filesystem::path &tmp) {
    /* 1. zlaf_v7_default_encode_options zeroes event_cb / event_user_data (#83) */
    zlaf_v7_encode_options_t def{};
    def.event_cb = [](const zlaf_encode_progress_event_t *, void *) {};
    def.event_user_data = reinterpret_cast<void *>(0x1);
    zlaf_v7_default_encode_options(&def);
    CHECK(def.event_cb == nullptr && def.event_user_data == nullptr,
          "zlaf_v7_default_encode_options must clear event_cb & event_user_data");

    /* 2. zlaf_v7_encode_pcm_to_file bit-exact 16-bit signed LE + 6-stage event_cb (#78, #83) */
    const uint32_t sr = 44100;
    const uint32_t frames_16 = sr * 2 + 22050; /* 2.5 s -> 2 chunks at 2000 ms */
    auto pcm16 = make_sine_pcm(sr, 2, 16, frames_16, 440.0, 0.5);
    const auto out_pcm16 = tmp / "v7_direct_16.7zlaf";
    struct V7EventSink {
        std::vector<zlaf_encode_phase_t> phases;
        std::vector<float> progress;
        bool mono = true;
        bool struct_ok = true;
    } sink;
    zlaf_v7_encode_options_t opts{};
    zlaf_v7_default_encode_options(&opts);
    opts.chunk_duration_ms = 2000;
    opts.worker_threads = 2;
    opts.profile_id = ZLAF_V7_PROFILE_FAST;
    opts.profile_name = "Fast";
    opts.compute_replaygain = 1;
    opts.verify_after_encode = 1;
    opts.overwrite = 1;
    opts.event_cb = [](const zlaf_encode_progress_event_t *ev, void *ud) {
        auto *s = static_cast<V7EventSink *>(ud);
        if (!ev || !s) return;
        if (ev->struct_size != sizeof(zlaf_encode_progress_event_t)) s->struct_ok = false;
        if (!s->progress.empty() && ev->progress_01 < s->progress.back()) s->mono = false;
        s->phases.push_back(ev->phase);
        s->progress.push_back(ev->progress_01);
    };
    opts.event_user_data = &sink;

    zlaf_v7_encode_stats_t st16{};
    char err[512]{};
    CHECK(zlaf_v7_encode_pcm_to_file(
              pcm16.data(), pcm16.size(), 2, 2, sr, &opts, out_pcm16.string().c_str(), &st16, err, sizeof(err)
          ) == ZLAF_OK,
          std::string("zlaf_v7_encode_pcm_to_file 16-bit: ") + err);
    CHECK(st16.lossless_verified == 1 && st16.chunk_count >= 2, "V7 direct 16-bit verified >= 2 chunks");
    CHECK(sink.struct_ok && sink.mono && !sink.progress.empty() && sink.progress.back() >= 1.0f,
          "V7 event_cb struct_size/monotonic/end progress");
    auto has_phase = [&](zlaf_encode_phase_t p) {
        return std::find(sink.phases.begin(), sink.phases.end(), p) != sink.phases.end();
    };
    CHECK(has_phase(ZLAF_PHASE_PROBE) && has_phase(ZLAF_PHASE_METADATA_ART) &&
              has_phase(ZLAF_PHASE_CONFIG) && has_phase(ZLAF_PHASE_STREAM) &&
              has_phase(ZLAF_PHASE_VERIFY) && has_phase(ZLAF_PHASE_PUBLISH),
          "V7 event_cb emitted all 6 ZLAF_PHASE_* stages");

    zlaf_v7_reader_t *r16 = nullptr;
    CHECK(zlaf_v7_open_file(out_pcm16.string().c_str(), 2, &r16, err, sizeof(err)) == ZLAF_OK && r16 != nullptr,
          "open direct V7 16-bit");
    std::vector<uint8_t> dec16(pcm16.size());
    uint32_t got = 0;
    size_t off_bytes = 0;
    while (off_bytes < dec16.size()) {
        uint32_t nreq = static_cast<uint32_t>(std::min<size_t>((dec16.size() - off_bytes) / 4u, 16384u));
        CHECK(zlaf_v7_reader_read(r16, dec16.data() + off_bytes, nreq, &got) == ZLAF_OK && got > 0,
              "read direct V7 16-bit");
        off_bytes += static_cast<size_t>(got) * 4u;
    }
    zlaf_v7_close(r16);
    CHECK(std::memcmp(dec16.data(), pcm16.data(), pcm16.size()) == 0,
          "zlaf_v7_encode_pcm_to_file 16-bit bit-exact PCM round-trip");

    /* 3. 8-bit unsigned PCM [0..255] round-trip via zlaf_v7_encode_pcm_to_file (#78) */
    const uint32_t frames_8 = 8192;
    std::vector<uint8_t> pcm8(static_cast<size_t>(frames_8) * 2u);
    for (uint32_t i = 0; i < frames_8; ++i) {
        const double s = std::sin(2.0 * kPi * 330.0 * static_cast<double>(i) / sr);
        const int v = std::clamp(static_cast<int>(std::llround(s * 100.0)) + 128, 0, 255);
        pcm8[static_cast<size_t>(i) * 2u + 0u] = static_cast<uint8_t>(v);
        pcm8[static_cast<size_t>(i) * 2u + 1u] = static_cast<uint8_t>(255 - v);
    }
    const auto out_pcm8 = tmp / "v7_direct_8.7zlaf";
    zlaf_v7_encode_options_t o8{};
    zlaf_v7_default_encode_options(&o8);
    o8.chunk_duration_ms = 2000;
    o8.worker_threads = 1;
    o8.verify_after_encode = 1;
    o8.overwrite = 1;
    CHECK(zlaf_v7_encode_pcm_to_file(
              pcm8.data(), pcm8.size(), 2, 1, sr, &o8, out_pcm8.string().c_str(), nullptr, err, sizeof(err)
          ) == ZLAF_OK,
          std::string("zlaf_v7_encode_pcm_to_file 8-bit: ") + err);
    zlaf_v7_reader_t *r8 = nullptr;
    CHECK(zlaf_v7_open_file(out_pcm8.string().c_str(), 1, &r8, err, sizeof(err)) == ZLAF_OK && r8 != nullptr,
          "open direct V7 8-bit");
    std::vector<uint8_t> dec8(pcm8.size());
    CHECK(zlaf_v7_reader_read(r8, dec8.data(), frames_8, &got) == ZLAF_OK && got == frames_8,
          "read direct V7 8-bit");
    zlaf_v7_close(r8);
    CHECK(std::memcmp(dec8.data(), pcm8.data(), pcm8.size()) == 0,
          "zlaf_v7_encode_pcm_to_file 8-bit unsigned bit-exact PCM round-trip");

    /* 4. Multi-chunk multi-worker V7 album pack + standalone probe + unpack progress (#76, #78, #83) */
    auto p1 = make_sine_pcm(sr, 2, 16, sr * 3, 440.0, 0.45);
    auto p2 = make_sine_pcm(sr, 2, 16, sr * 3, 554.37, 0.40);
    auto w1 = tmp / "v7_mc_1.wav";
    auto w2 = tmp / "v7_mc_2.wav";
    zlaf::write_riff_wav_pcm(w1, 2, 2, sr, p1.data(), p1.size());
    zlaf::write_riff_wav_pcm(w2, 2, 2, sr, p2.data(), p2.size());
    const std::string s1 = w1.string(), s2 = w2.string();
    const char *ins[2] = {s1.c_str(), s2.c_str()};
    const auto album_v7 = tmp / "v7_multichunk_album.7zlaf";
    zlaf_v7_encode_options_t aopts{};
    zlaf_v7_default_encode_options(&aopts);
    aopts.chunk_duration_ms = 2000;
    aopts.worker_threads = 4;
    aopts.is_album = 1;
    aopts.compute_replaygain = 1;
    aopts.verify_after_encode = 1;
    aopts.overwrite = 1;
    zlaf_v7_encode_stats_t astats{};
    CHECK(zlaf_v7_pack_wav_files(ins, 2, album_v7.string().c_str(), nullptr, nullptr, &aopts, &astats, err, sizeof(err)) == ZLAF_OK,
          std::string("multi-chunk multi-worker V7 pack: ") + err);
    CHECK(astats.chunk_count >= 4 && astats.lossless_verified == 1,
          "multi-chunk V7 album has >= 4 chunks and SHA-256 verified");

    zlaf_v7_probe_t vp{};
    CHECK(zlaf_v7_probe_file(album_v7.string().c_str(), &vp, err, sizeof(err)) == ZLAF_OK, "zlaf_v7_probe_file");
    CHECK(vp.version == 7 && vp.track_count == 2 && vp.chunk_count >= 4, "V7 probe fields");
    zlaf_v7_free_probe(&vp);

    zlaf_album_verify_report_t vr{};
    CHECK(zlaf_v7_verify_file(album_v7.string().c_str(), 0, nullptr, &vr) == ZLAF_OK && vr.ok == 1,
          "multi-chunk V7 verify passes");

    auto unpack_dir = tmp / "v7_unpacked_mc";
    std::vector<std::string> unpack_msgs;
    zlaf_album_unpack_options_t uopts{};
    uopts.overwrite = 1;
    uopts.verify_crc = 1;
    uopts.progress_cb = [](const char *msg, void *ud) {
        if (msg) static_cast<std::vector<std::string> *>(ud)->emplace_back(msg);
    };
    uopts.progress_user_data = &unpack_msgs;
    uint32_t wcnt = 0;
    CHECK(zlaf_v7_unpack_fast(album_v7.string().c_str(), unpack_dir.string().c_str(), &uopts, &wcnt, err, sizeof(err)) == ZLAF_OK && wcnt == 2,
          std::string("zlaf_v7_unpack_fast: ") + err);
    bool saw_track_prog = false;
    for (const auto &m : unpack_msgs) {
        if (m.find("Unpacking V7 track") != std::string::npos) {
            saw_track_prog = true;
            break;
        }
    }
    CHECK(saw_track_prog, "zlaf_v7_unpack_fast emitted per-track progress line");
}

/* Regression guards for the 2027-01-02 merge_fast OOB fix (handover
 * docs/handoffs/2027-01-02-merge-fast-oob-fix-strata.md):
 *  A. zlaf_album_merge_fast chunk-entry + artwork-span checks use the
 *     subtraction form (the addition form wrapped in u64 for offsets near
 *     2^64 and admitted out-of-bounds iterators);
 *  B/C. zlaf_album_edit_inplace and zlaf_album_unpack_fast validate the
 *     manifest artwork span before allocating and gcount-check the read. */
void test_merge_fast_bounds_and_artwork_guards(const std::filesystem::path &tmp) {
    const uint32_t sr = 44100;
    auto pcm = make_sine_pcm(sr, 2, 16, 22050, 440.0, 0.5);
    auto png = make_test_png(16, 16, 40, 140, 220);

    auto wav = tmp / "mg_in.wav";
    zlaf::write_riff_wav_pcm(wav, 2, 2, sr, pcm.data(), pcm.size());
    zlaf_media_tags_t mt{};
    mt.artwork_data = png.data();
    mt.artwork_len = png.size();
    zlaf_write_media_tags(wav.string().c_str(), &mt, 0, 1, 0);

    auto alb = tmp / "mg_album.7zlaf";
    zlaf_album_pack_options_t o{};
    o.chunk_frames = 8192;
    o.worker_threads = 1;
    o.compression_level = 5;
    o.use_lms = 1;
    o.use_xz = 1;
    o.force_comp_flags = -1;
    o.force_submode = -1;
    o.overwrite = 1;
    char err[256]{};
    const std::string s_in = wav.string();
    const char *in1 = s_in.c_str();
    CHECK(zlaf_album_pack_files(&in1, 1, alb.string().c_str(), nullptr, nullptr, &o, err, sizeof(err)) == ZLAF_OK,
          std::string("bounds-regression: pack base album: ") + err);

    auto base = read_all(alb);
    CHECK(base.size() >= 64, "bounds-regression: base album has header");
    const uint64_t tbl_off = load_u64_unaligned(base.data() + 16);
    const uint64_t man_off = load_u64_unaligned(base.data() + 32);
    const uint64_t man_len = load_u64_unaligned(base.data() + 40);
    const uint32_t chunk_cnt = base.size() >= 52
        ? static_cast<uint32_t>(base[48]) | (static_cast<uint32_t>(base[49]) << 8) |
          (static_cast<uint32_t>(base[50]) << 16) | (static_cast<uint32_t>(base[51]) << 24)
        : 0;
    CHECK(chunk_cnt >= 1 && tbl_off > 64 && man_off > tbl_off && man_len > 0,
          "bounds-regression: base album layout sane");
    std::string man(base.begin() + static_cast<std::ptrdiff_t>(man_off),
                    base.begin() + static_cast<std::ptrdiff_t>(man_off + man_len));
    CHECK(man.find("\"byte_offset\"") != std::string::npos, "bounds-regression: manifest has artwork blob");

    auto replace_json_uint = [](const std::string &m, const std::string &key, uint64_t val) {
        const std::string k = "\"" + key + "\":";
        const size_t p0 = m.find(k);
        if (p0 == std::string::npos) return m;
        size_t p = p0 + k.size();
        while (p < m.size() && (m[p] == ' ' || m[p] == '\t' || m[p] == '\n' || m[p] == '\r')) ++p;
        size_t q = p;
        while (q < m.size() && q >= p && m[q] >= '0' && m[q] <= '9') ++q;
        return m.substr(0, p) + std::to_string(val) + m.substr(q);
    };
    auto rebuild_with_manifest = [&](const std::string &new_man) {
        std::vector<uint8_t> out(base.begin(), base.begin() + static_cast<std::ptrdiff_t>(man_off));
        out.insert(out.end(), new_man.begin(), new_man.end());
        const uint64_t ml = new_man.size();
        for (int i = 0; i < 8; ++i) out[40 + static_cast<size_t>(i)] = static_cast<uint8_t>((ml >> (8 * i)) & 0xFF);
        const uint32_t crc = zlaf_crc32_ieee(out.data(), 60);
        for (int i = 0; i < 4; ++i) out[60 + static_cast<size_t>(i)] = static_cast<uint8_t>((crc >> (8 * i)) & 0xFF);
        return out;
    };
    auto write_bin = [](const std::filesystem::path &p, const std::vector<uint8_t> &b) {
        std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
        ofs.write(reinterpret_cast<const char *>(b.data()), static_cast<std::streamsize>(b.size()));
    };

    // Control: the untouched album merges fine through the album branch.
    auto mg_ctl = tmp / "mg_ctl.7zlaf";
    /* The .string() temporaries must outlive the calls: a bare
     * path.string().c_str() stored in a const char * dangles at the end of
     * the statement (UB; passed on MSVC only by stack-reuse luck). */
    const std::string alb_s = alb.string();
    const char *one = alb_s.c_str();
    CHECK(zlaf_album_merge_fast(&one, 1, mg_ctl.string().c_str(), nullptr, 1, nullptr, err, sizeof(err)) == ZLAF_OK,
          std::string("bounds-regression: control merge: ") + err);

    // A1: crafted chunk entry with relative_offset near 2^64 — the old
    // addition-form check wrapped (abs_off + cbytes under the table offset)
    // and read out of bounds; the subtraction form must reject it.
    auto cw = base;
    const uint64_t wrap_rel = ~0ULL - 936ULL; /* 2^64 - 937 */
    for (int i = 0; i < 8; ++i) cw[static_cast<size_t>(tbl_off + i)] = static_cast<uint8_t>((wrap_rel >> (8 * i)) & 0xFF);
    auto cw_path = tmp / "mg_cw.7zlaf";
    write_bin(cw_path, cw);
    const std::string cw_path_s = cw_path.string();
    const char *cw_in = cw_path_s.c_str();
    auto mg_cw = tmp / "mg_cw_out.7zlaf";
    CHECK(zlaf_album_merge_fast(&cw_in, 1, mg_cw.string().c_str(), nullptr, 1, nullptr, err, sizeof(err)) == ZLAF_ERR_CORRUPT,
          std::string("bounds-regression: merge rejects wrapped chunk relative_offset: ") + err);

    // A2: crafted artwork span (byte_offset/byte_length near 2^64) — the old
    // addition-form check wrapped under manifest_offset and read out of
    // bounds; the subtraction form must skip the blob (merge stays OK).
    // art_id is nulled in the crafted manifest so the skipped blob does not
    // leave a dangling reference that the output's own manifest validation
    // would (correctly) reject.
    auto null_first_art_id = [](const std::string &m) {
        const std::string k = "\"art_id\":";
        size_t p = m.find(k);
        if (p == std::string::npos) return m;
        p += k.size();
        while (p < m.size() && (m[p] == ' ' || m[p] == '\t' || m[p] == '\n' || m[p] == '\r')) ++p;
        if (p < m.size() && m[p] == '"') {
            const size_t q = m.find('"', p + 1);
            if (q != std::string::npos) return m.substr(0, p) + "null" + m.substr(q + 1);
        }
        return m;
    };
    auto aw_man = null_first_art_id(replace_json_uint(replace_json_uint(man, "byte_offset", ~0ULL - 499ULL),
                                                      "byte_length", ~0ULL - 99ULL));
    auto aw_path = tmp / "mg_aw.7zlaf";
    write_bin(aw_path, rebuild_with_manifest(aw_man));
    const std::string aw_path_s = aw_path.string();
    const char *aw_in = aw_path_s.c_str();
    auto mg_aw = tmp / "mg_aw_out.7zlaf";
    CHECK(zlaf_album_merge_fast(&aw_in, 1, mg_aw.string().c_str(), nullptr, 1, nullptr, err, sizeof(err)) == ZLAF_OK,
          std::string("bounds-regression: merge skips wrapped artwork span: ") + err);
    zlaf_album_probe_t ap{};
    CHECK(zlaf_album_probe_file(mg_aw.string().c_str(), &ap, err, sizeof(err)) == ZLAF_OK && ap.artwork_count == 0,
          "bounds-regression: merged output has no artwork blob");
    zlaf_album_free_probe(&ap);

    // B/C: crafted huge byte_length (2^40) with an in-range offset — edit and
    // unpack must fail with CORRUPT from the span check, not allocate 1 TiB.
    auto ah_man = replace_json_uint(man, "byte_length", 1ULL << 40);
    auto ah_path = tmp / "mg_ah.7zlaf";
    write_bin(ah_path, rebuild_with_manifest(ah_man));
    zlaf_album_edit_options_t eo{};
    CHECK(zlaf_album_edit_inplace(ah_path.string().c_str(), &eo, err, sizeof(err)) == ZLAF_ERR_CORRUPT,
          std::string("bounds-regression: edit rejects huge artwork byte_length: ") + err);
    uint32_t unw = 0;
    auto ah_dir = tmp / "mg_ah_unpacked";
    CHECK(zlaf_album_unpack_fast(ah_path.string().c_str(), ah_dir.string().c_str(), nullptr, &unw, err, sizeof(err)) == ZLAF_ERR_CORRUPT,
          std::string("bounds-regression: unpack rejects huge artwork byte_length: ") + err);
}

/* v6 decorr/LPC overflow regression (UBSan, CI on 3a2909e:
 * zlaf_v6_chunk.cpp:455 signed overflow in apply_decorr_decode). Crafted
 * ZCK\x06 chunks with near-INT64_MIN/MAX residuals must be rejected cleanly
 * with ZLAF_ERR_CORRUPT — no UB, no crash. Valid streams are bit-exact
 * regardless (the checks cannot fire below ~2^46); test_v6_chunk_codec_matrix
 * above is the round-trip guard for that. */
void test_v6_decorr_overflow() {
    auto push_u32 = [](std::vector<uint8_t> &b, uint32_t v) {
        for (int i = 0; i < 4; ++i) b.push_back(static_cast<uint8_t>((v >> (8 * i)) & 0xFFu));
    };
    auto push_i64 = [](std::vector<uint8_t> &b, int64_t v) {
        const uint64_t u = static_cast<uint64_t>(v);
        for (int i = 0; i < 8; ++i) b.push_back(static_cast<uint8_t>((u >> (8 * i)) & 0xFFu));
    };
    auto write_uleb = [](std::vector<uint8_t> &b, uint64_t v) {
        do {
            uint8_t byte = static_cast<uint8_t>(v & 0x7Fu);
            v >>= 7u;
            if (v != 0) byte |= 0x80u;
            b.push_back(byte);
        } while (v != 0);
    };
    auto const_channel = [&](std::vector<uint8_t> &payload, int64_t v, uint32_t /*frames*/) {
        /* CONSTANT sub-mode carries ONE i64 that fills every frame. */
        payload.push_back(ZLAF_V6_SUBMODE_CONSTANT);
        push_i64(payload, v);
    };
    auto craft_chunk = [&](uint8_t decorr, const std::vector<uint8_t> &payload) {
        std::vector<uint8_t> c;
        c.push_back('Z'); c.push_back('C'); c.push_back('K'); c.push_back(0x06);
        push_u32(c, 2);           /* frame_count */
        c.push_back(2);           /* channels */
        c.push_back(16);          /* bit_depth */
        c.push_back(decorr);
        c.push_back(0);           /* comp = RAW */
        push_u32(c, static_cast<uint32_t>(payload.size()));
        c.insert(c.end(), payload.begin(), payload.end());
        return c;
    };
    auto run_decode = [](const std::vector<uint8_t> &c) {
        uint8_t *pcm = nullptr;
        size_t pcm_len = 0;
        const int rc = zlaf_v6_chunk_decode(c.data(), c.size(), nullptr, nullptr, nullptr, &pcm, &pcm_len);
        if (pcm) zlaf_free_buffer(pcm);
        return rc;
    };

    /* Decorr modes: one overflow-capable residual pair per mode. */
    {   /* LEFT_SIDE: L - S with L = 1, S = INT64_MIN. */
        std::vector<uint8_t> p;
        const_channel(p, 1, 2);
        const_channel(p, INT64_MIN, 2);
        CHECK(run_decode(craft_chunk(ZLAF_V6_DECORR_LEFT_SIDE, p)) == ZLAF_ERR_CORRUPT,
              "decorr overflow: LEFT_SIDE L - S rejects (corrupt)");
    }
    {   /* RIGHT_SIDE: R + S with S = INT64_MAX, R = 1. */
        std::vector<uint8_t> p;
        const_channel(p, INT64_MAX, 2);
        const_channel(p, 1, 2);
        CHECK(run_decode(craft_chunk(ZLAF_V6_DECORR_RIGHT_SIDE, p)) == ZLAF_ERR_CORRUPT,
              "decorr overflow: RIGHT_SIDE R + S rejects (corrupt)");
    }
    {   /* MID_SIDE subtraction: M - (S >> 1) with M = INT64_MAX, S = INT64_MIN. */
        std::vector<uint8_t> p;
        const_channel(p, INT64_MAX, 2);
        const_channel(p, INT64_MIN, 2);
        CHECK(run_decode(craft_chunk(ZLAF_V6_DECORR_MID_SIDE, p)) == ZLAF_ERR_CORRUPT,
              "decorr overflow: MID_SIDE M - (S>>1) rejects (corrupt)");
    }
    {   /* MID_SIDE addition: R + S with M = INT64_MAX, S = 1 (R = INT64_MAX). */
        std::vector<uint8_t> p;
        const_channel(p, INT64_MAX, 2);
        const_channel(p, 1, 2);
        CHECK(run_decode(craft_chunk(ZLAF_V6_DECORR_MID_SIDE, p)) == ZLAF_ERR_CORRUPT,
              "decorr overflow: MID_SIDE R + S rejects (corrupt)");
    }
    {   /* In-range MID_SIDE control (encode L = 1000, R = -500): S = 1500,
         * M = 250; must decode OK (guard against over-rejection). */
        std::vector<uint8_t> p;
        const_channel(p, 250, 2);
        const_channel(p, 1500, 2);
        const auto ctl = craft_chunk(ZLAF_V6_DECORR_MID_SIDE, p);
        CHECK(run_decode(ctl) == ZLAF_OK,
              "decorr overflow: in-range MID_SIDE control decodes OK");
    }

    /* LPC path: qlpc x warm-start product overflow (use_lms = 0).
     * order = 1, qlpc = 32767, warm[0] = INT64_MAX -> product > INT64_MAX. */
    {
        std::vector<uint8_t> ch0, ch1;
        ch0.push_back(ZLAF_V6_SUBMODE_LPC_LMS);
        ch0.push_back(1);                 /* lpc_order */
        ch0.push_back(0);                 /* use_lms */
        ch0.push_back(16); ch0.push_back(0); /* part_size = 16 */
        ch0.push_back(0xFF); ch0.push_back(0x7F); /* qlpc[0] = 32767 (i16 LE) */
        push_i64(ch0, INT64_MAX);         /* warm-start sample */
        ch0.push_back(0);                 /* rice_k[0] = 0 (P = 1) */
        push_u32(ch0, 1); ch0.push_back(0x00); /* q_len = 1, nibble 0 */
        push_u32(ch0, 0);                 /* esc_len */
        push_u32(ch0, 0);                 /* rem_len */
        const_channel(ch1, 0, 3);
        std::vector<uint8_t> c;
        c.push_back('Z'); c.push_back('C'); c.push_back('K'); c.push_back(0x06);
        push_u32(c, 3);           /* frame_count */
        c.push_back(2);           /* channels */
        c.push_back(16);          /* bit_depth */
        c.push_back(0);           /* decorr = none */
        c.push_back(0);           /* RAW */
        const uint32_t inner_sz = static_cast<uint32_t>(ch0.size() + ch1.size());
        push_u32(c, inner_sz);
        c.insert(c.end(), ch0.begin(), ch0.end());
        c.insert(c.end(), ch1.begin(), ch1.end());
        CHECK(run_decode(c) == ZLAF_ERR_CORRUPT,
              "decorr overflow: LPC qlpc x warm-start product rejects (corrupt)");
        /* Positive control: identical layout, qlpc = 0 and warm = 0 must
         * decode OK — proves the rejection above is the overflow check,
         * not a parse error. */
        std::vector<uint8_t> ch0b;
        ch0b.push_back(ZLAF_V6_SUBMODE_LPC_LMS);
        ch0b.push_back(1); ch0b.push_back(0);
        ch0b.push_back(16); ch0b.push_back(0);
        ch0b.push_back(0x00); ch0b.push_back(0x00); /* qlpc[0] = 0 */
        push_i64(ch0b, 0);                          /* warm[0] = 0 */
        ch0b.push_back(0);                          /* rice_k[0] = 0 */
        push_u32(ch0b, 1); ch0b.push_back(0x00);
        push_u32(ch0b, 0);
        push_u32(ch0b, 0);
        std::vector<uint8_t> cb;
        cb.push_back('Z'); cb.push_back('C'); cb.push_back('K'); cb.push_back(0x06);
        push_u32(cb, 3); cb.push_back(2); cb.push_back(16); cb.push_back(0); cb.push_back(0);
        push_u32(cb, static_cast<uint32_t>(ch0b.size() + ch1.size()));
        cb.insert(cb.end(), ch0b.begin(), ch0b.end());
        cb.insert(cb.end(), ch1.begin(), ch1.end());
        CHECK(run_decode(cb) == ZLAF_OK,
              "decorr overflow: LPC zeroed control decodes OK");
    }

    /* LMS path: hist[0] = extreme residual x w4[0] = 4 at sample 2 ->
     * lms_predict product overflow. order = 0, use_lms = 1, frames = 3,
     * residuals for idx0/idx1 = INT64_MAX via q-escape (q = 2^64 - 2). */
    {
        std::vector<uint8_t> ch0, ch1;
        ch0.push_back(ZLAF_V6_SUBMODE_LPC_LMS);
        ch0.push_back(0);                 /* lpc_order = 0 */
        ch0.push_back(1);                 /* use_lms */
        ch0.push_back(16); ch0.push_back(0); /* part_size = 16 */
        ch0.push_back(0);                 /* rice_k[0] = 0 (P = 1) */
        push_u32(ch0, 2);                 /* q_len = 2 nibbles */
        ch0.push_back(0xFF);              /* idx0 = 15 (escape), idx1 = 15 (escape) */
        ch0.push_back(0x00);              /* idx2 = 0 */
        std::vector<uint8_t> esc;
        const uint64_t extra = 0xFFFFFFFFFFFFFFEFULL; /* q - 15 for res = INT64_MAX */
        write_uleb(esc, extra);
        write_uleb(esc, extra);
        push_u32(ch0, static_cast<uint32_t>(esc.size()));
        ch0.insert(ch0.end(), esc.begin(), esc.end());
        push_u32(ch0, 0);                 /* rem_len */
        const_channel(ch1, 0, 3);
        std::vector<uint8_t> c;
        c.push_back('Z'); c.push_back('C'); c.push_back('K'); c.push_back(0x06);
        push_u32(c, 3);           /* frame_count */
        c.push_back(2);           /* channels */
        c.push_back(16);          /* bit_depth */
        c.push_back(0);           /* decorr = none */
        c.push_back(0);           /* RAW */
        const uint32_t inner_sz = static_cast<uint32_t>(ch0.size() + ch1.size());
        push_u32(c, inner_sz);
        c.insert(c.end(), ch0.begin(), ch0.end());
        c.insert(c.end(), ch1.begin(), ch1.end());
        CHECK(run_decode(c) == ZLAF_ERR_CORRUPT,
              "decorr overflow: LMS w x hist product rejects (corrupt)");
        /* Positive control: identical layout, zero residuals and no escapes
         * must decode OK. */
        std::vector<uint8_t> ch0b;
        ch0b.push_back(ZLAF_V6_SUBMODE_LPC_LMS);
        ch0b.push_back(0);                 /* lpc_order = 0 */
        ch0b.push_back(1);                 /* use_lms */
        ch0b.push_back(16); ch0b.push_back(0);
        ch0b.push_back(0);                 /* rice_k[0] = 0 */
        push_u32(ch0b, 2);
        ch0b.push_back(0x00); ch0b.push_back(0x00); /* idx0 = 0, idx1 = 0, idx2 = 0 */
        push_u32(ch0b, 0);                 /* esc_len = 0 */
        push_u32(ch0b, 0);                 /* rem_len = 0 */
        std::vector<uint8_t> cb;
        cb.push_back('Z'); cb.push_back('C'); cb.push_back('K'); cb.push_back(0x06);
        push_u32(cb, 3); cb.push_back(2); cb.push_back(16); cb.push_back(0); cb.push_back(0);
        push_u32(cb, static_cast<uint32_t>(ch0b.size() + ch1.size()));
        cb.insert(cb.end(), ch0b.begin(), ch0b.end());
        cb.insert(cb.end(), ch1.begin(), ch1.end());
        CHECK(run_decode(cb) == ZLAF_OK,
              "decorr overflow: LMS zeroed control decodes OK");
    }

    /* The fuzzer's crash input verbatim (CI run 53304217552, base64
     * WkNLBoMAAAACCAEAEgAAAAAAAAAyCQAAgAAABAAAAAATAA==, 34 bytes):
     * 131 frames, 2ch, 8-bit, decorr LEFT_SIDE, RAW, two CONSTANT channels
     * with L = 0x8000000932000000 = -9223371997361209344 and
     * S = 0x0013000000000400 = 5348024557503488. L - S underflows int64 —
     * exactly the CI UBSan operands at the old zlaf_v6_chunk.cpp:455.
     * The fixed decoder must reject it with ZLAF_ERR_CORRUPT. (First
     * transcription of this array was garbled — two 0x00 bytes inserted,
     * shifting the payload; corrected per the fuzz-input-test-fix brief.) */
    {
        const uint8_t crash[] = {
            0x5A, 0x43, 0x4B, 0x06, 0x83, 0x00, 0x00, 0x00, 0x02, 0x08,
            0x01, 0x00, 0x12, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
            0x32, 0x09, 0x00, 0x00, 0x80, 0x00, 0x00, 0x04, 0x00, 0x00,
            0x00, 0x00, 0x13, 0x00
        };
        uint8_t *pcm = nullptr;
        size_t pcm_len = 0;
        const int rc = zlaf_v6_chunk_decode(crash, sizeof(crash), nullptr, nullptr, nullptr, &pcm, &pcm_len);
        CHECK(rc == ZLAF_ERR_CORRUPT, "fuzz crash input: rejected as corrupt (real operands)");
        zlaf_free_buffer(pcm);
    }
}

} // namespace

int main(int argc, char **argv) {
    if (argc >= 3 && std::strcmp(argv[1], "--emit-fixture") == 0) {
        return emit_cross_fixture(std::filesystem::path(argv[2]));
    }

    auto tmp = std::filesystem::temp_directory_path() / "zlaf_test_album_container";
    std::error_code ec;
    std::filesystem::remove_all(tmp, ec);
    std::filesystem::create_directories(tmp, ec);

    test_crc32();
    test_json_schema();
    test_v6_chunk_codec_matrix();
    test_v6_decorr_overflow();
    test_pack_determinism_dedup_verify_edit(tmp);
    test_v5_zero_reencode_merge_unpack(tmp);
    test_heterogeneous_compilation(tmp);
    test_get_chunks_and_pack_events(tmp);
    test_replaygain_and_limiter();
    test_rfc9639_flac_synthetic(tmp);
    test_v7_pcm_roundtrip_and_events(tmp);
    test_merge_fast_bounds_and_artwork_guards(tmp);

    std::filesystem::remove_all(tmp, ec);
    if (g_failures > 0) {
        std::cerr << "test_album_container: " << g_failures << " FAILED\n";
        return 1;
    }
    std::cout << "test_album_container: ALL TESTS PASSED\n";
    return 0;
}
