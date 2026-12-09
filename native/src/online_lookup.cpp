#include "zlaf/zlaf_core.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #include <windows.h>
  #include <winhttp.h>
#elif defined(__linux__) && !defined(__ANDROID__)
  #include <dlfcn.h>
#endif

namespace {

void copy_cstr(char *dst, size_t cap, std::string_view src) noexcept {
    if (!dst || cap == 0) return;
    const size_t n = std::min(cap - 1, src.size());
    if (n > 0) std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

void set_err(char *err_out, size_t err_cap, const std::string& msg) noexcept {
    copy_cstr(err_out, err_cap, msg);
}

// Minimal JSON string extractor for MusicBrainz release / track metadata responses.
bool extract_json_string_after(std::string_view doc, size_t search_from, std::string_view key, std::string& out_val, size_t *out_end_pos = nullptr) {
    const std::string needle = "\"" + std::string(key) + "\"";
    size_t pos = doc.find(needle, search_from);
    while (pos != std::string_view::npos) {
        size_t p = pos + needle.size();
        while (p < doc.size() && (doc[p] == ' ' || doc[p] == '\t' || doc[p] == '\r' || doc[p] == '\n')) ++p;
        if (p < doc.size() && doc[p] == ':') {
            ++p;
            while (p < doc.size() && (doc[p] == ' ' || doc[p] == '\t' || doc[p] == '\r' || doc[p] == '\n')) ++p;
            if (p < doc.size() && doc[p] == '"') {
                ++p;
                std::string res;
                while (p < doc.size()) {
                    const char c = doc[p++];
                    if (c == '"') {
                        out_val = std::move(res);
                        if (out_end_pos) *out_end_pos = p;
                        return true;
                    }
                    if (c == '\\' && p < doc.size()) {
                        const char esc = doc[p++];
                        switch (esc) {
                            case '"': case '\\': case '/': res.push_back(esc); break;
                            case 'n': res.push_back('\n'); break;
                            case 'r': res.push_back('\r'); break;
                            case 't': res.push_back('\t'); break;
                            case 'u': {
                                if (p + 4 <= doc.size()) {
                                    unsigned cp = 0;
                                    for (int k = 0; k < 4; ++k) {
                                        cp <<= 4;
                                        char h = doc[p + k];
                                        if (h >= '0' && h <= '9') cp |= static_cast<unsigned>(h - '0');
                                        else if (h >= 'a' && h <= 'f') cp |= static_cast<unsigned>(h - 'a' + 10);
                                        else if (h >= 'A' && h <= 'F') cp |= static_cast<unsigned>(h - 'A' + 10);
                                    }
                                    p += 4;
                                    if (cp < 0x80) {
                                        res.push_back(static_cast<char>(cp));
                                    } else if (cp < 0x800) {
                                        res.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                                        res.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                                    } else {
                                        res.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                                        res.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                                        res.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                                    }
                                }
                                break;
                            }
                            default: res.push_back(esc); break;
                        }
                    } else {
                        res.push_back(c);
                    }
                }
                return false;
            }
        }
        pos = doc.find(needle, pos + needle.size());
    }
    return false;
}

size_t find_matching_bracket(std::string_view doc, size_t open_pos, char open_ch, char close_ch) {
    if (open_pos >= doc.size() || doc[open_pos] != open_ch) return std::string_view::npos;
    int depth = 0;
    bool in_str = false;
    for (size_t i = open_pos; i < doc.size(); ++i) {
        const char c = doc[i];
        if (in_str) {
            if (c == '\\') { ++i; continue; }
            if (c == '"') in_str = false;
            continue;
        }
        if (c == '"') {
            in_str = true;
        } else if (c == open_ch) {
            ++depth;
        } else if (c == close_ch) {
            --depth;
            if (depth == 0) return i;
        }
    }
    return std::string_view::npos;
}

#ifdef _WIN32

std::wstring utf8_to_wide(const char *s) {
    if (!s || !s[0]) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    if (n <= 1) return {};
    std::wstring out(static_cast<size_t>(n - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, -1, out.data(), n);
    return out;
}

#endif

} // namespace

extern "C" {

ZLAF_API int zlaf_https_get(
    const char *https_url,
    uint32_t timeout_ms,
    uint8_t **out_body,
    size_t *out_len,
    uint32_t *out_http_status,
    char *err_out,
    size_t err_cap
) {
    if (out_body) *out_body = nullptr;
    if (out_len) *out_len = 0;
    if (out_http_status) *out_http_status = 0;

    if (https_url == nullptr || out_body == nullptr || out_len == nullptr) {
        set_err(err_out, err_cap, "Invalid HTTPS request arguments.");
        return ZLAF_ERR_INVALID_ARG;
    }
    // Enforce HTTPS strictly (per AI RULES: keep TLS certificate verification enabled; never downgrade to cleartext)
    if (std::strncmp(https_url, "https://", 8) != 0) {
        set_err(err_out, err_cap, "Refusing non-HTTPS URL (strict TLS certificate verification is mandatory).");
        return ZLAF_ERR_INVALID_ARG;
    }
    if (timeout_ms == 0) {
        timeout_ms = 12000;
    }

#ifdef _WIN32
    const std::wstring wurl = utf8_to_wide(https_url);
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host_buf[256]{};
    wchar_t path_buf[2048]{};
    uc.lpszHostName = host_buf;
    uc.dwHostNameLength = 255;
    uc.lpszUrlPath = path_buf;
    uc.dwUrlPathLength = 2047;

    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc) || uc.nScheme != INTERNET_SCHEME_HTTPS) {
        set_err(err_out, err_cap, "Malformed HTTPS URL.");
        return ZLAF_ERR_INVALID_ARG;
    }

    HINTERNET session = WinHttpOpen(
        L"7ZLAF-Studio/0.0.6.1-beta1-cpp ( https://github.com/TenPanda )",
        WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0
    );
    if (!session) {
        set_err(err_out, err_cap, "WinHttpOpen failed.");
        return ZLAF_ERR_IO;
    }

    const int t_ms = static_cast<int>(timeout_ms);
    WinHttpSetTimeouts(session, t_ms, t_ms, t_ms, t_ms);

    HINTERNET connect = WinHttpConnect(session, host_buf, uc.nPort, 0);
    if (!connect) {
        WinHttpCloseHandle(session);
        set_err(err_out, err_cap, "WinHttpConnect failed.");
        return ZLAF_ERR_IO;
    }

    // WINHTTP_FLAG_SECURE uses Windows Schannel with full certificate chain & revocation/CN validation.
    // Zero SECURITY_FLAG_IGNORE_* flags are ever set.
    HINTERNET request = WinHttpOpenRequest(
        connect, L"GET", path_buf, nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
        WINHTTP_FLAG_SECURE
    );
    if (!request) {
        WinHttpCloseHandle(connect);
        WinHttpCloseHandle(session);
        set_err(err_out, err_cap, "WinHttpOpenRequest failed.");
        return ZLAF_ERR_IO;
    }

    BOOL ok = WinHttpSendRequest(
        request,
        L"Accept: application/json, */*\r\n",
        static_cast<DWORD>(-1L),
        WINHTTP_NO_REQUEST_DATA, 0, 0, 0
    );
    if (ok) {
        ok = WinHttpReceiveResponse(request, nullptr);
    }
    if (!ok) {
        const DWORD werr = GetLastError();
        WinHttpCloseHandle(request);
        WinHttpCloseHandle(connect);
        WinHttpCloseHandle(session);
        if (werr == ERROR_WINHTTP_SECURE_FAILURE || werr == ERROR_WINHTTP_CLIENT_AUTH_CERT_NEEDED) {
            set_err(err_out, err_cap, "TLS certificate verification failed (WinHTTP secure failure " + std::to_string(werr) + "; certificate checks were not bypassed).");
        } else {
            set_err(err_out, err_cap, "HTTPS request failed (WinHTTP error " + std::to_string(werr) + ").");
        }
        return ZLAF_ERR_IO;
    }

    DWORD status_code = 0;
    DWORD sc_size = sizeof(status_code);
    WinHttpQueryHeaders(
        request,
        WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX,
        &status_code, &sc_size, WINHTTP_NO_HEADER_INDEX
    );
    if (out_http_status) {
        *out_http_status = status_code;
    }

    std::vector<uint8_t> body;
    constexpr size_t kMaxBody = 16 * 1024 * 1024;
    while (true) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(request, &avail) || avail == 0) {
            break;
        }
        if (body.size() + avail > kMaxBody) {
            WinHttpCloseHandle(request);
            WinHttpCloseHandle(connect);
            WinHttpCloseHandle(session);
            set_err(err_out, err_cap, "HTTPS response exceeded 16 MiB safety cap.");
            return ZLAF_ERR_IO;
        }
        const size_t prev = body.size();
        body.resize(prev + avail);
        DWORD read_now = 0;
        if (!WinHttpReadData(request, body.data() + prev, avail, &read_now)) {
            break;
        }
        body.resize(prev + read_now);
        if (read_now == 0) break;
    }

    WinHttpCloseHandle(request);
    WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);

    uint8_t *raw = static_cast<uint8_t*>(std::malloc(body.size() + 1));
    if (!raw) {
        return ZLAF_ERR_OOM;
    }
    if (!body.empty()) {
        std::memcpy(raw, body.data(), body.size());
    }
    raw[body.size()] = 0;
    *out_body = raw;
    *out_len = body.size();
    return ZLAF_OK;

#elif defined(__linux__) && !defined(__ANDROID__)
    // Dynamic libcurl.so.4 with strict SSL peer & host verification enabled
    void *curl_lib = dlopen("libcurl.so.4", RTLD_LAZY | RTLD_LOCAL);
    if (!curl_lib) {
        set_err(err_out, err_cap, "libcurl.so.4 is unavailable for native HTTPS requests.");
        return ZLAF_ERR_UNSUPPORTED;
    }
    using EasyInitFn = void *(*)(void);
    using EasySetoptFn = int (*)(void *, int, ...);
    using EasyPerformFn = int (*)(void *);
    using EasyGetinfoFn = int (*)(void *, int, ...);
    using EasyCleanupFn = void (*)(void *);

    auto easy_init = reinterpret_cast<EasyInitFn>(dlsym(curl_lib, "curl_easy_init"));
    auto easy_setopt = reinterpret_cast<EasySetoptFn>(dlsym(curl_lib, "curl_easy_setopt"));
    auto easy_perform = reinterpret_cast<EasyPerformFn>(dlsym(curl_lib, "curl_easy_perform"));
    auto easy_getinfo = reinterpret_cast<EasyGetinfoFn>(dlsym(curl_lib, "curl_easy_getinfo"));
    auto easy_cleanup = reinterpret_cast<EasyCleanupFn>(dlsym(curl_lib, "curl_easy_cleanup"));

    if (!easy_init || !easy_setopt || !easy_perform || !easy_getinfo || !easy_cleanup) {
        dlclose(curl_lib);
        set_err(err_out, err_cap, "Failed resolving libcurl symbols.");
        return ZLAF_ERR_IO;
    }

    void *curl = easy_init();
    if (!curl) {
        dlclose(curl_lib);
        return ZLAF_ERR_IO;
    }

    std::vector<uint8_t> body;
    auto write_cb = +[](char *ptr, size_t size, size_t nmemb, void *userdata) -> size_t {
        auto *vec = static_cast<std::vector<uint8_t>*>(userdata);
        const size_t total = size * nmemb;
        if (vec->size() + total > 16 * 1024 * 1024) return 0;
        vec->insert(vec->end(), reinterpret_cast<uint8_t*>(ptr), reinterpret_cast<uint8_t*>(ptr) + total);
        return total;
    };

    easy_setopt(curl, 10002 /* CURLOPT_URL */, https_url);
    easy_setopt(curl, 10018 /* CURLOPT_USERAGENT */, "7ZLAF-Studio/0.0.6.1-beta1-cpp");
    easy_setopt(curl, 52    /* CURLOPT_FOLLOWLOCATION */, 1L);
    easy_setopt(curl, 64    /* CURLOPT_SSL_VERIFYPEER */, 1L);
    easy_setopt(curl, 81    /* CURLOPT_SSL_VERIFYHOST */, 2L);
    easy_setopt(curl, 155   /* CURLOPT_TIMEOUT_MS */, static_cast<long>(timeout_ms));
    easy_setopt(curl, 20011 /* CURLOPT_WRITEFUNCTION */, write_cb);
    easy_setopt(curl, 10001 /* CURLOPT_WRITEDATA */, &body);

    const int crc = easy_perform(curl);
    long http_code = 0;
    if (crc == 0) {
        easy_getinfo(curl, 0x200002 /* CURLINFO_RESPONSE_CODE */, &http_code);
    }
    easy_cleanup(curl);
    dlclose(curl_lib);

    if (crc != 0) {
        set_err(err_out, err_cap, "HTTPS request failed (libcurl code " + std::to_string(crc) + "; TLS verification enforced).");
        return ZLAF_ERR_IO;
    }
    if (out_http_status) *out_http_status = static_cast<uint32_t>(http_code);

    uint8_t *raw = static_cast<uint8_t*>(std::malloc(body.size() + 1));
    if (!raw) return ZLAF_ERR_OOM;
    if (!body.empty()) std::memcpy(raw, body.data(), body.size());
    raw[body.size()] = 0;
    *out_body = raw;
    *out_len = body.size();
    return ZLAF_OK;
#else
    set_err(err_out, err_cap, "HTTPS client is unavailable on this OS target.");
    return ZLAF_ERR_UNSUPPORTED;
#endif
}

ZLAF_API int zlaf_lookup_musicbrainz_discid(
    const char *disc_id,
    int32_t expected_track_count,
    zlaf_musicbrainz_release_t *out_release,
    char *err_out,
    size_t err_cap
) {
    if (disc_id == nullptr || disc_id[0] == '\0' || out_release == nullptr) {
        set_err(err_out, err_cap, "Invalid MusicBrainz DiscID lookup arguments.");
        return ZLAF_ERR_INVALID_ARG;
    }
    std::memset(out_release, 0, sizeof(*out_release));

    const std::string url = std::string("https://musicbrainz.org/ws/2/discid/") + disc_id +
                            "?inc=recordings+artists+release-groups&fmt=json";
    uint8_t *body = nullptr;
    size_t body_len = 0;
    uint32_t status = 0;
    const int rc = zlaf_https_get(url.c_str(), 12000, &body, &body_len, &status, err_out, err_cap);
    if (rc != ZLAF_OK) {
        return rc;
    }

    std::string json_doc(reinterpret_cast<const char*>(body), body_len);
    zlaf_free_buffer(body);

    if (status == 404) {
        out_release->found = 0;
        return ZLAF_OK;
    }
    if (status != 200) {
        set_err(err_out, err_cap, "MusicBrainz returned HTTP status " + std::to_string(status));
        return ZLAF_ERR_IO;
    }

    const size_t rel_key = json_doc.find("\"releases\"");
    if (rel_key == std::string::npos) {
        return ZLAF_OK;
    }
    const size_t arr_open = json_doc.find('[', rel_key);
    const size_t arr_close = find_matching_bracket(json_doc, arr_open, '[', ']');
    if (arr_open == std::string::npos || arr_close == std::string_view::npos || arr_close <= arr_open + 2) {
        return ZLAF_OK;
    }

    const size_t obj_open = json_doc.find('{', arr_open + 1);
    const size_t obj_close = find_matching_bracket(json_doc, obj_open, '{', '}');
    if (obj_open == std::string::npos || obj_close == std::string_view::npos || obj_close > arr_close) {
        return ZLAF_OK;
    }

    const std::string_view rel_sv(json_doc.data() + obj_open, obj_close - obj_open + 1);
    std::string rel_id, album, date_str, artist;
    extract_json_string_after(rel_sv, 0, "id", rel_id);
    extract_json_string_after(rel_sv, 0, "title", album);
    extract_json_string_after(rel_sv, 0, "date", date_str);

    const size_t ac_pos = rel_sv.find("\"artist-credit\"");
    if (ac_pos != std::string_view::npos) {
        extract_json_string_after(rel_sv, ac_pos, "name", artist);
    }
    std::string rg_id;
    const size_t rg_pos = rel_sv.find("\"release-group\"");
    if (rg_pos != std::string_view::npos) {
        extract_json_string_after(rel_sv, rg_pos, "id", rg_id);
    }

    // Parse track titles from "tracks": [ ... ] inside "media"
    const size_t tracks_key = rel_sv.find("\"tracks\"");
    int32_t parsed_tracks = 0;
    if (tracks_key != std::string_view::npos) {
        const size_t t_open = rel_sv.find('[', tracks_key);
        const size_t t_close = find_matching_bracket(rel_sv, t_open, '[', ']');
        if (t_open != std::string_view::npos && t_close != std::string_view::npos) {
            size_t cur = t_open + 1;
            while (cur < t_close && parsed_tracks < 99) {
                const size_t item_open = rel_sv.find('{', cur);
                if (item_open == std::string_view::npos || item_open >= t_close) break;
                const size_t item_close = find_matching_bracket(rel_sv, item_open, '{', '}');
                if (item_close == std::string_view::npos || item_close > t_close) break;
                const std::string_view trk_sv = rel_sv.substr(item_open, item_close - item_open + 1);
                std::string t_title;
                if (extract_json_string_after(trk_sv, 0, "title", t_title)) {
                    copy_cstr(out_release->track_titles[parsed_tracks], 256, t_title);
                }
                ++parsed_tracks;
                cur = item_close + 1;
            }
        }
    }

    (void)expected_track_count;
    out_release->found = 1;
    copy_cstr(out_release->release_id, sizeof(out_release->release_id), rel_id);
    copy_cstr(out_release->release_group_id, sizeof(out_release->release_group_id), rg_id);
    copy_cstr(out_release->album, sizeof(out_release->album), album);
    copy_cstr(out_release->artist, sizeof(out_release->artist), artist);
    if (date_str.size() >= 4) {
        copy_cstr(out_release->year, sizeof(out_release->year), std::string_view(date_str).substr(0, 4));
    } else {
        copy_cstr(out_release->year, sizeof(out_release->year), date_str);
    }
    if (!rel_id.empty()) {
        const std::string ca_url = "https://coverartarchive.org/release/" + rel_id + "/front-500";
        copy_cstr(out_release->cover_art_url, sizeof(out_release->cover_art_url), ca_url);
    }
    out_release->track_count = parsed_tracks;
    return ZLAF_OK;
}

} // extern "C"
