#include "zlaf/zlaf_album.h"
#include "zlaf/zlaf_core.h"
#include "zlaf_json.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if (!data || size == 0) return 0;

    // 1. Fuzz 7ZLAF v6 container probe
    zlaf_album_probe_t probe{};
    char err[128]{};
    if (zlaf_album_probe_buffer(data, size, &probe, err, sizeof(err)) == ZLAF_OK) {
        zlaf_album_free_probe(&probe);
    }

    // 2. Fuzz 'Z','C','K',0x06 chunk decoder
    uint8_t *pcm = nullptr;
    size_t pcm_len = 0;
    if (zlaf_v6_chunk_decode(data, size, nullptr, nullptr, nullptr, &pcm, &pcm_len) == ZLAF_OK) {
        zlaf_free_buffer(pcm);
    }

    // 3. Fuzz non-throwing JSON parser & schema validator
    zlaf::json::Value root;
    std::string jerr;
    if (zlaf::json::parse(std::string_view(reinterpret_cast<const char *>(data), size), root, jerr)) {
        (void)zlaf::json::validate_album_manifest(root, jerr);
    }

    // 4. Fuzz image header sniffer
    char mime[64]{};
    uint32_t w = 0, h = 0;
    (void)zlaf_sniff_image_info(data, size, mime, sizeof(mime), &w, &h);

    return 0;
}
