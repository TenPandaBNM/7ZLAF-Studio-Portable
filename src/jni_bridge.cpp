#include "zlaf/zlaf_core.h"

#if defined(__ANDROID__) || defined(ZLAF_ENABLE_JNI)
#include <jni.h>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace {

std::u16string utf8_to_utf16_lossless_or_fffd(std::string_view s) {
    std::u16string out;
    out.reserve(s.size());
    size_t i = 0;
    while (i < s.size()) {
        const uint8_t b0 = static_cast<uint8_t>(s[i]);
        uint32_t cp = 0xFFFDu;
        size_t adv = 1;

        if (b0 < 0x80u) {
            cp = b0;
            adv = 1;
        } else if (b0 >= 0xC2u && b0 <= 0xDFu && i + 1 < s.size()) {
            const uint8_t b1 = static_cast<uint8_t>(s[i + 1]);
            if ((b1 & 0xC0u) == 0x80u) {
                cp = ((static_cast<uint32_t>(b0 & 0x1Fu)) << 6) | static_cast<uint32_t>(b1 & 0x3Fu);
                adv = 2;
            }
        } else if (b0 >= 0xE0u && b0 <= 0xEFu && i + 2 < s.size()) {
            const uint8_t b1 = static_cast<uint8_t>(s[i + 1]);
            const uint8_t b2 = static_cast<uint8_t>(s[i + 2]);
            const bool valid_lead = (b0 != 0xE0u || b1 >= 0xA0u) && (b0 != 0xEDu || b1 <= 0x9Fu);
            if (valid_lead && (b1 & 0xC0u) == 0x80u && (b2 & 0xC0u) == 0x80u) {
                cp = ((static_cast<uint32_t>(b0 & 0x0Fu)) << 12) |
                     ((static_cast<uint32_t>(b1 & 0x3Fu)) << 6) |
                     static_cast<uint32_t>(b2 & 0x3Fu);
                adv = 3;
            }
        } else if (b0 >= 0xF0u && b0 <= 0xF4u && i + 3 < s.size()) {
            const uint8_t b1 = static_cast<uint8_t>(s[i + 1]);
            const uint8_t b2 = static_cast<uint8_t>(s[i + 2]);
            const uint8_t b3 = static_cast<uint8_t>(s[i + 3]);
            const bool valid_lead = (b0 != 0xF0u || b1 >= 0x90u) && (b0 != 0xF4u || b1 <= 0x8Fu);
            if (valid_lead && (b1 & 0xC0u) == 0x80u && (b2 & 0xC0u) == 0x80u && (b3 & 0xC0u) == 0x80u) {
                cp = ((static_cast<uint32_t>(b0 & 0x07u)) << 18) |
                     ((static_cast<uint32_t>(b1 & 0x3Fu)) << 12) |
                     ((static_cast<uint32_t>(b2 & 0x3Fu)) << 6) |
                     static_cast<uint32_t>(b3 & 0x3Fu);
                adv = 4;
            }
        }

        i += adv;
        if (cp <= 0xFFFFu) {
            out.push_back(static_cast<char16_t>(cp));
        } else {
            const uint32_t adj = cp - 0x10000u;
            out.push_back(static_cast<char16_t>(0xD800u + (adj >> 10)));
            out.push_back(static_cast<char16_t>(0xDC00u + (adj & 0x3FFu)));
        }
    }
    return out;
}

} // namespace

extern "C" {

JNIEXPORT jbyteArray JNICALL
Java_com_github_tenpandabnm_zlafplayer_decoder_NativeSevenZlaf_nativeDecodePcm(
    JNIEnv *env,
    jclass /*clazz*/,
    jbyteArray inputBytes,
    jint numThreads
) {
    try {
        if (!env || !inputBytes) return nullptr;
        const jsize len = env->GetArrayLength(inputBytes);
        if (len <= 0) return nullptr;

        std::vector<uint8_t> buf(static_cast<size_t>(len));
        env->GetByteArrayRegion(inputBytes, 0, len, reinterpret_cast<jbyte *>(buf.data()));
        if (env->ExceptionCheck()) return nullptr;

        zlaf_decoded_audio_t dec{};
        const int rc = zlaf_decode_to_pcm_buffer(buf.data(), buf.size(), numThreads, nullptr, &dec);
        if (rc != ZLAF_OK) {
            return nullptr;
        }
        if (dec.pcm_len > static_cast<size_t>(std::numeric_limits<jsize>::max())) {
            zlaf_free_decoded_audio(&dec);
            return nullptr;
        }

        jbyteArray out = env->NewByteArray(static_cast<jsize>(dec.pcm_len));
        if (out && dec.pcm_len > 0) {
            env->SetByteArrayRegion(out, 0, static_cast<jsize>(dec.pcm_len), reinterpret_cast<const jbyte *>(dec.pcm_data));
        }
        zlaf_free_decoded_audio(&dec);
        return out;
    } catch (...) {
        return nullptr;
    }
}

JNIEXPORT jstring JNICALL
Java_com_github_tenpandabnm_zlafplayer_decoder_NativeSevenZlaf_nativeProbeTagsJson(
    JNIEnv *env,
    jclass /*clazz*/,
    jbyteArray inputBytes
) {
    try {
        if (!env || !inputBytes) return nullptr;
        const jsize len = env->GetArrayLength(inputBytes);
        if (len <= 0) return nullptr;

        std::vector<uint8_t> buf(static_cast<size_t>(len));
        env->GetByteArrayRegion(inputBytes, 0, len, reinterpret_cast<jbyte *>(buf.data()));
        if (env->ExceptionCheck()) return nullptr;

        zlaf_probe_info_t info{};
        const int rc = zlaf_probe_buffer(buf.data(), buf.size(), 0, &info);
        if (rc != ZLAF_OK) {
            return nullptr;
        }

        const std::string_view utf8_sv = info.tags_json
            ? std::string_view(info.tags_json, info.tags_json_len)
            : std::string_view("{}", 2);
        const std::u16string u16 = utf8_to_utf16_lossless_or_fffd(utf8_sv);
        zlaf_free_probe_info(&info);

        if (u16.size() > static_cast<size_t>(std::numeric_limits<jsize>::max())) {
            return nullptr;
        }
        static_assert(sizeof(jchar) == sizeof(char16_t), "jchar must be 16-bit UTF-16 code unit");
        return env->NewString(reinterpret_cast<const jchar *>(u16.data()), static_cast<jsize>(u16.size()));
    } catch (...) {
        return nullptr;
    }
}

} // extern "C"
#endif
