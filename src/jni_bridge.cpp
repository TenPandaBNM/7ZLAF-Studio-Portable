#include "zlaf/zlaf_core.h"

#if defined(__ANDROID__) || defined(ZLAF_ENABLE_JNI)
#include <jni.h>
#include <vector>

extern "C" {

JNIEXPORT jbyteArray JNICALL
Java_com_github_tenpandabnm_zlafplayer_decoder_NativeSevenZlaf_nativeDecodePcm(
    JNIEnv *env,
    jclass /*clazz*/,
    jbyteArray inputBytes,
    jint numThreads
) {
    if (!inputBytes) return nullptr;
    jsize len = env->GetArrayLength(inputBytes);
    if (len <= 0) return nullptr;

    std::vector<uint8_t> buf(static_cast<size_t>(len));
    env->GetByteArrayRegion(inputBytes, 0, len, reinterpret_cast<jbyte *>(buf.data()));

    zlaf_decoded_audio_t dec{};
    int rc = zlaf_decode_to_pcm_buffer(buf.data(), buf.size(), numThreads, nullptr, &dec);
    if (rc != ZLAF_OK) {
        return nullptr;
    }

    jbyteArray out = env->NewByteArray(static_cast<jsize>(dec.pcm_len));
    if (out && dec.pcm_len > 0) {
        env->SetByteArrayRegion(out, 0, static_cast<jsize>(dec.pcm_len), reinterpret_cast<const jbyte *>(dec.pcm_data));
    }
    zlaf_free_decoded_audio(&dec);
    return out;
}

JNIEXPORT jstring JNICALL
Java_com_github_tenpandabnm_zlafplayer_decoder_NativeSevenZlaf_nativeProbeTagsJson(
    JNIEnv *env,
    jclass /*clazz*/,
    jbyteArray inputBytes
) {
    if (!inputBytes) return nullptr;
    jsize len = env->GetArrayLength(inputBytes);
    if (len <= 0) return nullptr;

    std::vector<uint8_t> buf(static_cast<size_t>(len));
    env->GetByteArrayRegion(inputBytes, 0, len, reinterpret_cast<jbyte *>(buf.data()));

    zlaf_probe_info_t info{};
    int rc = zlaf_probe_buffer(buf.data(), buf.size(), 0, &info);
    if (rc != ZLAF_OK) {
        return nullptr;
    }
    jstring res = env->NewStringUTF(info.tags_json ? info.tags_json : "{}");
    zlaf_free_probe_info(&info);
    return res;
}

} // extern "C"
#endif
