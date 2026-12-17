#include "zlaf/zlaf_core.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <mutex>
#include <random>
#include <string>
#include <string_view>
#include <thread>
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

bool ascii_iequals(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        const unsigned char ca = static_cast<unsigned char>(a[i]);
        const unsigned char cb = static_cast<unsigned char>(b[i]);
        if (std::tolower(ca) != std::tolower(cb)) return false;
    }
    return true;
}

bool starts_with_https_scheme(std::string_view url) noexcept {
    return url.size() > 8 && ascii_iequals(url.substr(0, 8), "https://");
}

bool extract_https_url_host(std::string_view url, std::string_view &out_host) noexcept {
    if (!starts_with_https_scheme(url)) return false;
    for (unsigned char ch : url) {
        if (ch <= 0x20u || ch == 0x7Fu || ch == '\\') return false;
    }
    const std::string_view rest = url.substr(8);
    const size_t slash = rest.find_first_of("/?#");
    const std::string_view authority = (slash == std::string_view::npos) ? rest : rest.substr(0, slash);
    if (authority.empty() || authority.find('@') != std::string_view::npos) {
        return false;
    }
    if (authority.front() == '[') {
        const size_t rb = authority.find(']');
        if (rb == std::string_view::npos) return false;
        out_host = authority.substr(0, rb + 1);
    } else {
        const size_t colon = authority.find(':');
        out_host = (colon == std::string_view::npos) ? authority : authority.substr(0, colon);
    }
    return !out_host.empty();
}

const char *studio_user_agent_cached() noexcept {
    static std::once_flag once;
    static std::string ua;
    std::call_once(once, []() {
        ua = std::string("7ZLAF-Studio/") + zlaf_version_string() + " ( https://github.com/TenPandaBNM )";
    });
    return ua.c_str();
}

bool is_musicbrainz_or_caa_host(std::string_view host) noexcept {
    if (host.empty()) return false;
    auto ieq = [](std::string_view a, std::string_view b) {
        return ascii_iequals(a, b);
    };
    if (ieq(host, "musicbrainz.org") || ieq(host, "coverartarchive.org")) return true;
    const std::string_view suffix_mb = ".musicbrainz.org";
    const std::string_view suffix_caa = ".coverartarchive.org";
    if (host.size() > suffix_mb.size() && ieq(host.substr(host.size() - suffix_mb.size()), suffix_mb)) return true;
    if (host.size() > suffix_caa.size() && ieq(host.substr(host.size() - suffix_caa.size()), suffix_caa)) return true;
    return false;
}

std::mutex g_mb_caa_rate_mutex;
std::chrono::steady_clock::time_point g_mb_caa_next_allowed{};

void mb_caa_rate_limit_wait() {
    using clock = std::chrono::steady_clock;
    const auto min_gap = std::chrono::milliseconds(1100);
    std::chrono::steady_clock::time_point wake_at;
    {
        std::lock_guard<std::mutex> lock(g_mb_caa_rate_mutex);
        const auto now = clock::now();
        const auto slot = std::max(now, g_mb_caa_next_allowed);
        g_mb_caa_next_allowed = slot + min_gap;
        wake_at = slot;
    }
    if (clock::now() < wake_at) {
        std::this_thread::sleep_until(wake_at);
    }
}

uint32_t jitter_ms(uint32_t base_ms) {
    thread_local std::mt19937 rng{std::random_device{}()};
    std::uniform_int_distribution<int> dist(0, 200);
    return base_ms + static_cast<uint32_t>(dist(rng));
}

bool validate_disc_id_and_encode(const char *raw_disc_id, std::string &out_encoded) {
    out_encoded.clear();
    if (!raw_disc_id) return false;
    std::string_view sv(raw_disc_id);
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t')) sv.remove_prefix(1);
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t')) sv.remove_suffix(1);
    if (sv.empty() || sv.size() > 128) return false;

    static constexpr char kHex[] = "0123456789ABCDEF";
    for (unsigned char c : sv) {
        if (c <= 0x20u || c >= 0x7Fu || c == '/' || c == '\\') {
            return false;
        }
        const bool unreserved = (c >= 'A' && c <= 'Z') ||
                                (c >= 'a' && c <= 'z') ||
                                (c >= '0' && c <= '9') ||
                                c == '-' || c == '_' || c == '.';
        if (unreserved) {
            out_encoded.push_back(static_cast<char>(c));
        } else {
            out_encoded.push_back('%');
            out_encoded.push_back(kHex[(c >> 4) & 0x0Fu]);
            out_encoded.push_back(kHex[c & 0x0Fu]);
        }
    }
    return !out_encoded.empty();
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

std::string wide_to_utf8(const wchar_t *ws) {
    if (!ws || !ws[0]) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, ws, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return {};
    std::string out(static_cast<size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws, -1, out.data(), n, nullptr, nullptr);
    return out;
}

#elif defined(__linux__) && !defined(__ANDROID__)

struct CurlApi {
    using GlobalInitFn = int (*)(long);
    using EasyInitFn = void *(*)(void);
    using EasySetoptFn = int (*)(void *, int, ...);
    using EasyPerformFn = int (*)(void *);
    using EasyGetinfoFn = int (*)(void *, int, ...);
    using EasyCleanupFn = void (*)(void *);
    using SlistAppendFn = void *(*)(void *, const char *);
    using SlistFreeAllFn = void (*)(void *);

    void *handle = nullptr;
    GlobalInitFn global_init = nullptr;
    EasyInitFn easy_init = nullptr;
    EasySetoptFn easy_setopt = nullptr;
    EasyPerformFn easy_perform = nullptr;
    EasyGetinfoFn easy_getinfo = nullptr;
    EasyCleanupFn easy_cleanup = nullptr;
    SlistAppendFn slist_append = nullptr;
    SlistFreeAllFn slist_free_all = nullptr;

    std::once_flag init_once;
    bool ready = false;
    int init_err_kind = 0; // 1 = missing libcurl.so.4, 2 = missing symbols / global_init failed

    bool ensure_loaded() {
        std::call_once(init_once, [this]() {
            // Keep libcurl.so.4 loaded for the lifetime of the process (never dlclose per request).
            handle = dlopen("libcurl.so.4", RTLD_LAZY | RTLD_LOCAL);
            if (!handle) {
                init_err_kind = 1;
                ready = false;
                return;
            }
            global_init = reinterpret_cast<GlobalInitFn>(dlsym(handle, "curl_global_init"));
            easy_init = reinterpret_cast<EasyInitFn>(dlsym(handle, "curl_easy_init"));
            easy_setopt = reinterpret_cast<EasySetoptFn>(dlsym(handle, "curl_easy_setopt"));
            easy_perform = reinterpret_cast<EasyPerformFn>(dlsym(handle, "curl_easy_perform"));
            easy_getinfo = reinterpret_cast<EasyGetinfoFn>(dlsym(handle, "curl_easy_getinfo"));
            easy_cleanup = reinterpret_cast<EasyCleanupFn>(dlsym(handle, "curl_easy_cleanup"));
            slist_append = reinterpret_cast<SlistAppendFn>(dlsym(handle, "curl_slist_append"));
            slist_free_all = reinterpret_cast<SlistFreeAllFn>(dlsym(handle, "curl_slist_free_all"));

            if (!global_init || !easy_init || !easy_setopt || !easy_perform || !easy_getinfo || !easy_cleanup) {
                init_err_kind = 2;
                ready = false;
                return;
            }
            if (global_init(3L /* CURL_GLOBAL_DEFAULT */) != 0) {
                init_err_kind = 2;
                ready = false;
                return;
            }
            ready = true;
        });
        return ready;
    }
};

CurlApi &curl_api() {
    static CurlApi api;
    return api;
}

#endif

struct ParsedTrackList {
    int32_t count = 0;
    bool matches_disc_id = false;
    std::string titles[99];
};

ParsedTrackList parse_tracks_array_in(std::string_view scope) {
    ParsedTrackList out;
    const size_t tracks_key = scope.find("\"tracks\"");
    if (tracks_key == std::string_view::npos) return out;
    const size_t t_open = scope.find('[', tracks_key);
    const size_t t_close = find_matching_bracket(scope, t_open, '[', ']');
    if (t_open == std::string_view::npos || t_close == std::string_view::npos) return out;

    size_t cur = t_open + 1;
    while (cur < t_close && out.count < 99) {
        const size_t item_open = scope.find('{', cur);
        if (item_open == std::string_view::npos || item_open >= t_close) break;
        const size_t item_close = find_matching_bracket(scope, item_open, '{', '}');
        if (item_close == std::string_view::npos || item_close > t_close) break;
        const std::string_view trk_sv = scope.substr(item_open, item_close - item_open + 1);
        std::string t_title;
        if (extract_json_string_after(trk_sv, 0, "title", t_title)) {
            out.titles[out.count] = std::move(t_title);
        }
        ++out.count;
        cur = item_close + 1;
    }
    return out;
}

ParsedTrackList select_best_medium_tracks(std::string_view rel_sv, std::string_view want_disc_id, int32_t expected_track_count) {
    const size_t media_key = rel_sv.find("\"media\"");
    if (media_key != std::string_view::npos) {
        const size_t m_open = rel_sv.find('[', media_key);
        const size_t m_close = find_matching_bracket(rel_sv, m_open, '[', ']');
        if (m_open != std::string_view::npos && m_close != std::string_view::npos) {
            ParsedTrackList best;
            int best_score = -1;
            size_t cur = m_open + 1;
            while (cur < m_close) {
                const size_t med_open = rel_sv.find('{', cur);
                if (med_open == std::string_view::npos || med_open >= m_close) break;
                const size_t med_close = find_matching_bracket(rel_sv, med_open, '{', '}');
                if (med_close == std::string_view::npos || med_close > m_close) break;
                const std::string_view med_sv = rel_sv.substr(med_open, med_close - med_open + 1);

                ParsedTrackList cand = parse_tracks_array_in(med_sv);
                const size_t discs_key = med_sv.find("\"discs\"");
                if (discs_key != std::string_view::npos && !want_disc_id.empty()) {
                    const std::string quoted_id = "\"" + std::string(want_disc_id) + "\"";
                    if (med_sv.find(quoted_id, discs_key) != std::string_view::npos) {
                        cand.matches_disc_id = true;
                    }
                }
                int score = (cand.count > 0) ? 1 : 0;
                if (cand.matches_disc_id) score += 2;
                if (expected_track_count > 0 && cand.count == expected_track_count) score += 4;
                if (score > best_score) {
                    best_score = score;
                    best = std::move(cand);
                }
                cur = med_close + 1;
            }
            if (best_score >= 0) return best;
        }
    }
    return parse_tracks_array_in(rel_sv);
}

} // namespace

namespace zlaf {

int https_get_bytes(
    const char *https_url,
    const char *accept_header,
    uint32_t timeout_ms,
    size_t max_bytes,
    const char *pinned_host,
    const char *user_agent,
    bool apply_mb_caa_rate_limit,
    const char *authorization,
    std::vector<uint8_t> &out_body,
    uint32_t &out_http_status,
    std::string &err_out
);

int https_get_bytes(
    const char *https_url,
    const char *accept_header,
    uint32_t timeout_ms,
    size_t max_bytes,
    const char *pinned_host,
    const char *user_agent,
    bool apply_mb_caa_rate_limit,
    std::vector<uint8_t> &out_body,
    uint32_t &out_http_status,
    std::string &err_out
) {
    return https_get_bytes(
        https_url,
        accept_header,
        timeout_ms,
        max_bytes,
        pinned_host,
        user_agent,
        apply_mb_caa_rate_limit,
        nullptr,
        out_body,
        out_http_status,
        err_out
    );
}

/* Compatibility overload for CTDB / callers that omit UA + MB rate-limit flags. */
int https_get_bytes(
    const char *https_url,
    const char *accept_header,
    uint32_t timeout_ms,
    size_t max_bytes,
    const char *pinned_host,
    std::vector<uint8_t> &out_body,
    uint32_t &out_http_status,
    std::string &err_out
) {
    return https_get_bytes(
        https_url,
        accept_header,
        timeout_ms,
        max_bytes,
        pinned_host,
        nullptr,
        false,
        out_body,
        out_http_status,
        err_out
    );
}

int https_get_bytes(
    const char *https_url,
    const char *accept_header,
    uint32_t timeout_ms,
    size_t max_bytes,
    const char *pinned_host,
    const char *user_agent,
    bool apply_mb_caa_rate_limit,
    const char *authorization,
    std::vector<uint8_t> &out_body,
    uint32_t &out_http_status,
    std::string &err_out
) {
    out_body.clear();
    out_http_status = 0;
    err_out.clear();

    if (https_url == nullptr) {
        err_out = "Invalid HTTPS request arguments.";
        return ZLAF_ERR_INVALID_ARG;
    }
    const bool has_auth = authorization != nullptr && authorization[0] != '\0';
    if (has_auth) {
        // A credential is only ever sent to one pinned host, with redirects disabled below.
        if (pinned_host == nullptr || pinned_host[0] == '\0') {
            err_out = "Authorized HTTPS requests require a pinned host.";
            return ZLAF_ERR_INVALID_ARG;
        }
        for (const char *p = authorization; *p != '\0'; ++p) {
            const auto ch = static_cast<unsigned char>(*p);
            if (ch < 0x20u || ch == 0x7fu) {
                err_out = "Authorization value contains control characters.";
                return ZLAF_ERR_INVALID_ARG;
            }
        }
    }
    if (!starts_with_https_scheme(https_url)) {
        err_out = "Refusing non-HTTPS URL (strict TLS certificate verification is mandatory).";
        return ZLAF_ERR_INVALID_ARG;
    }
    std::string_view req_host;
    if (!extract_https_url_host(https_url, req_host)) {
        err_out = "Malformed HTTPS URL.";
        return ZLAF_ERR_INVALID_ARG;
    }
    if (pinned_host != nullptr && pinned_host[0] != '\0' && !ascii_iequals(req_host, pinned_host)) {
        err_out = std::string("Blocked unexpected HTTPS host (expected ") + pinned_host + ").";
        return ZLAF_ERR_INVALID_ARG;
    }

    const char *ua = (user_agent != nullptr && user_agent[0] != '\0') ? user_agent : studio_user_agent_cached();
    if (apply_mb_caa_rate_limit && is_musicbrainz_or_caa_host(req_host)) {
        mb_caa_rate_limit_wait();
    }

    if (timeout_ms == 0) {
        timeout_ms = 12000;
    }
    const size_t cap_bytes = (max_bytes > 0) ? max_bytes : (16u * 1024u * 1024u);
    const char *eff_accept = (accept_header != nullptr && accept_header[0] != '\0')
        ? accept_header
        : "application/json, */*";

#ifdef _WIN32
    const std::wstring wurl = utf8_to_wide(https_url);
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host_buf[256]{};
    std::vector<wchar_t> path_buf(std::max<size_t>(4096, wurl.size() + 16), L'\0');
    uc.lpszHostName = host_buf;
    uc.dwHostNameLength = 255;
    uc.lpszUrlPath = path_buf.data();
    uc.dwUrlPathLength = static_cast<DWORD>(path_buf.size() - 1);
    uc.dwUserNameLength = static_cast<DWORD>(-1);
    uc.dwPasswordLength = static_cast<DWORD>(-1);

    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc) ||
        uc.nScheme != INTERNET_SCHEME_HTTPS ||
        uc.dwUserNameLength != 0 ||
        uc.dwPasswordLength != 0 ||
        !ascii_iequals(wide_to_utf8(host_buf), req_host)) {
        err_out = "Malformed HTTPS URL.";
        return ZLAF_ERR_INVALID_ARG;
    }

    const std::wstring wua = utf8_to_wide(ua);
    HINTERNET session = WinHttpOpen(
        wua.c_str(),
        WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0
    );
    if (!session) {
        err_out = "WinHttpOpen failed.";
        return ZLAF_ERR_IO;
    }

    const int t_ms = static_cast<int>(timeout_ms);
    WinHttpSetTimeouts(session, t_ms, t_ms, t_ms, t_ms);

    HINTERNET connect = WinHttpConnect(session, host_buf, uc.nPort, 0);
    if (!connect) {
        WinHttpCloseHandle(session);
        err_out = "WinHttpConnect failed.";
        return ZLAF_ERR_IO;
    }

    // WINHTTP_FLAG_SECURE uses Windows Schannel with full certificate chain & CN validation.
    // Zero SECURITY_FLAG_IGNORE_* flags are ever set, and HTTPS->HTTP downgrade redirects are disallowed.
    HINTERNET request = WinHttpOpenRequest(
        connect, L"GET", path_buf.data(), nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
        WINHTTP_FLAG_SECURE
    );
    if (!request) {
        WinHttpCloseHandle(connect);
        WinHttpCloseHandle(session);
        err_out = "WinHttpOpenRequest failed.";
        return ZLAF_ERR_IO;
    }

    DWORD redir_policy = has_auth
        ? WINHTTP_OPTION_REDIRECT_POLICY_NEVER
        : WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    WinHttpSetOption(request, WINHTTP_OPTION_REDIRECT_POLICY, &redir_policy, sizeof(redir_policy));

    std::string hdr_utf8 =
        std::string("User-Agent: ") + ua + "\r\nAccept: " + eff_accept + "\r\n";
    if (has_auth) {
        hdr_utf8 += std::string("Authorization: ") + authorization + "\r\n";
    }
    const std::wstring hdr_wide = utf8_to_wide(hdr_utf8.c_str());

    BOOL ok = WinHttpSendRequest(
        request,
        hdr_wide.c_str(),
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
            err_out = "TLS certificate verification failed (WinHTTP secure failure " + std::to_string(werr) + "; certificate checks were not bypassed).";
        } else {
            err_out = "HTTPS request failed (WinHTTP error " + std::to_string(werr) + ").";
        }
        return ZLAF_ERR_IO;
    }

    if (pinned_host != nullptr && pinned_host[0] != '\0') {
        DWORD eff_bytes = 0;
        WinHttpQueryOption(request, WINHTTP_OPTION_URL, nullptr, &eff_bytes);
        bool pinned_ok = false;
        if (eff_bytes > 0) {
            std::vector<wchar_t> eff_w((eff_bytes / sizeof(wchar_t)) + 2, L'\0');
            if (WinHttpQueryOption(request, WINHTTP_OPTION_URL, eff_w.data(), &eff_bytes)) {
                const std::string eff_u8 = wide_to_utf8(eff_w.data());
                std::string_view eff_host;
                pinned_ok = extract_https_url_host(eff_u8, eff_host) && ascii_iequals(eff_host, pinned_host);
            }
        }
        if (!pinned_ok) {
            WinHttpCloseHandle(request);
            WinHttpCloseHandle(connect);
            WinHttpCloseHandle(session);
            err_out = "Blocked HTTPS redirect outside pinned host.";
            return ZLAF_ERR_IO;
        }
    }

    DWORD status_code = 0;
    DWORD sc_size = sizeof(status_code);
    WinHttpQueryHeaders(
        request,
        WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX,
        &status_code, &sc_size, WINHTTP_NO_HEADER_INDEX
    );
    out_http_status = status_code;

    while (true) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(request, &avail)) {
            WinHttpCloseHandle(request);
            WinHttpCloseHandle(connect);
            WinHttpCloseHandle(session);
            err_out = "WinHttpQueryDataAvailable failed while reading HTTPS response.";
            return ZLAF_ERR_IO;
        }
        if (avail == 0) {
            break;
        }
        if (avail > cap_bytes || out_body.size() > cap_bytes - avail) {
            WinHttpCloseHandle(request);
            WinHttpCloseHandle(connect);
            WinHttpCloseHandle(session);
            err_out = "HTTPS response exceeded safety byte cap.";
            return ZLAF_ERR_IO;
        }
        const size_t prev = out_body.size();
        out_body.resize(prev + avail);
        DWORD read_now = 0;
        if (!WinHttpReadData(request, out_body.data() + prev, avail, &read_now)) {
            WinHttpCloseHandle(request);
            WinHttpCloseHandle(connect);
            WinHttpCloseHandle(session);
            err_out = "WinHttpReadData failed while reading HTTPS response.";
            return ZLAF_ERR_IO;
        }
        out_body.resize(prev + read_now);
        if (read_now == 0) break;
    }

    WinHttpCloseHandle(request);
    WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);
    return ZLAF_OK;

#elif defined(__linux__) && !defined(__ANDROID__)
    auto &capi = curl_api();
    if (!capi.ensure_loaded()) {
        if (capi.init_err_kind == 1) {
            err_out = "libcurl.so.4 is unavailable for native HTTPS requests.";
            return ZLAF_ERR_UNSUPPORTED;
        }
        err_out = "Failed initializing libcurl symbols or curl_global_init.";
        return ZLAF_ERR_IO;
    }

    void *curl = capi.easy_init();
    if (!curl) {
        err_out = "curl_easy_init failed.";
        return ZLAF_ERR_IO;
    }

    struct CurlWriteCtx {
        std::vector<uint8_t> *vec = nullptr;
        size_t max_bytes = 0;
        bool overflowed = false;
    } wctx{&out_body, cap_bytes, false};

    auto write_cb = +[](char *ptr, size_t size, size_t nmemb, void *userdata) -> size_t {
        try {
            auto *ctx = static_cast<CurlWriteCtx *>(userdata);
            if (!ctx || !ctx->vec) return 0;
            if (nmemb != 0 && size > (std::numeric_limits<size_t>::max() / nmemb)) {
                ctx->overflowed = true;
                return 0;
            }
            const size_t total = size * nmemb;
            if (total == 0) return 0;
            if (!ptr) return 0;
            if (total > ctx->max_bytes || ctx->vec->size() > ctx->max_bytes - total) {
                ctx->overflowed = true;
                return 0;
            }
            ctx->vec->insert(
                ctx->vec->end(),
                reinterpret_cast<const uint8_t *>(ptr),
                reinterpret_cast<const uint8_t *>(ptr) + total
            );
            return total;
        } catch (...) {
            return 0;
        }
    };

    void *hdr_list = nullptr;
    if (capi.slist_append && capi.slist_free_all) {
        const std::string accept_line = std::string("Accept: ") + eff_accept;
        hdr_list = capi.slist_append(hdr_list, accept_line.c_str());
        if (hdr_list && has_auth) {
            const std::string auth_line = std::string("Authorization: ") + authorization;
            void *appended = capi.slist_append(hdr_list, auth_line.c_str());
            if (appended) {
                hdr_list = appended;
            } else {
                capi.slist_free_all(hdr_list);
                hdr_list = nullptr;
            }
        }
        if (hdr_list) {
            capi.easy_setopt(curl, 10023 /* CURLOPT_HTTPHEADER */, hdr_list);
        }
    }
    if (has_auth && !hdr_list) {
        capi.easy_cleanup(curl);
        err_out = "libcurl header list unavailable; refusing to send an authorized request without its credential.";
        return ZLAF_ERR_IO;
    }

    capi.easy_setopt(curl, 10002 /* CURLOPT_URL */, https_url);
    capi.easy_setopt(curl, 10018 /* CURLOPT_USERAGENT */, ua);
    capi.easy_setopt(curl, 52    /* CURLOPT_FOLLOWLOCATION */, has_auth ? 0L : 1L);
    capi.easy_setopt(curl, 68    /* CURLOPT_MAXREDIRS */, 5L);
    capi.easy_setopt(curl, 64    /* CURLOPT_SSL_VERIFYPEER */, 1L);
    capi.easy_setopt(curl, 81    /* CURLOPT_SSL_VERIFYHOST */, 2L);
    capi.easy_setopt(curl, 99    /* CURLOPT_NOSIGNAL */, 1L);
    // Pin allowed initial & redirect protocols strictly to HTTPS (never follow https:// -> http://)
    if (capi.easy_setopt(curl, 10318 /* CURLOPT_PROTOCOLS_STR */, "https") != 0) {
        capi.easy_setopt(curl, 181 /* CURLOPT_PROTOCOLS */, 2L /* CURLPROTO_HTTPS */);
    }
    if (capi.easy_setopt(curl, 10319 /* CURLOPT_REDIR_PROTOCOLS_STR */, "https") != 0) {
        capi.easy_setopt(curl, 182 /* CURLOPT_REDIR_PROTOCOLS */, 2L /* CURLPROTO_HTTPS */);
    }
    capi.easy_setopt(curl, 155   /* CURLOPT_TIMEOUT_MS */, static_cast<long>(timeout_ms));
    capi.easy_setopt(curl, 20011 /* CURLOPT_WRITEFUNCTION */, write_cb);
    capi.easy_setopt(curl, 10001 /* CURLOPT_WRITEDATA */, &wctx);

    const int crc = capi.easy_perform(curl);
    long http_code = 0;
    std::string eff_url_copy;
    if (crc == 0) {
        capi.easy_getinfo(curl, 0x200002 /* CURLINFO_RESPONSE_CODE */, &http_code);
        const char *eff_url = nullptr;
        if (capi.easy_getinfo(curl, 0x100001 /* CURLINFO_EFFECTIVE_URL */, &eff_url) == 0 && eff_url) {
            eff_url_copy = eff_url;
        }
    }
    if (hdr_list && capi.slist_free_all) {
        capi.slist_free_all(hdr_list);
    }
    capi.easy_cleanup(curl);

    if (crc != 0) {
        if (wctx.overflowed) {
            err_out = "HTTPS response exceeded safety byte cap.";
        } else if (crc == 58 || crc == 60 || crc == 77 || crc == 83) {
            // CURLE_SSL_CERTPROBLEM / PEER_FAILED_VERIFICATION|SSL_CACERT / SSL_CACERT_BADFILE / SSL_ISSUER_ERROR
            err_out = "TLS certificate verification failed (libcurl code " + std::to_string(crc) +
                      "; certificate checks were not bypassed).";
        } else {
            err_out = "HTTPS request failed (libcurl code " + std::to_string(crc) + "; TLS verification enforced).";
        }
        return ZLAF_ERR_IO;
    }
    if (pinned_host != nullptr && pinned_host[0] != '\0') {
        std::string_view eff_host;
        if (eff_url_copy.empty() || !extract_https_url_host(eff_url_copy, eff_host) || !ascii_iequals(eff_host, pinned_host)) {
            out_body.clear();
            err_out = "Blocked HTTPS redirect outside pinned host.";
            return ZLAF_ERR_IO;
        }
    }
    out_http_status = static_cast<uint32_t>(http_code);
    return ZLAF_OK;
#else
    (void)eff_accept;
    (void)cap_bytes;
    (void)ua;
    (void)has_auth;
    err_out = "HTTPS client is unavailable on this OS target.";
    return ZLAF_ERR_UNSUPPORTED;
#endif
}

int https_get_mb_caa_with_retry(
    const char *https_url,
    const char *accept_header,
    uint32_t timeout_ms,
    size_t max_bytes,
    const char *pinned_host,
    std::vector<uint8_t> &out_body,
    uint32_t &out_http_status,
    std::string &err_out
) {
    static const uint32_t k_backoff_ms[] = {1500u, 3000u};
    for (int attempt = 0; attempt < 3; ++attempt) {
        out_body.clear();
        out_http_status = 0;
        err_out.clear();
        const int rc = https_get_bytes(
            https_url,
            accept_header,
            timeout_ms,
            max_bytes,
            pinned_host,
            nullptr,
            true,
            out_body,
            out_http_status,
            err_out
        );
        if (rc == ZLAF_OK && out_http_status >= 200u && out_http_status < 300u) {
            return ZLAF_OK;
        }
        if (out_http_status != 503u || attempt >= 2) {
            return (rc == ZLAF_OK) ? ZLAF_ERR_IO : rc;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(jitter_ms(k_backoff_ms[static_cast<size_t>(attempt)])));
    }
    return ZLAF_ERR_IO;
}

bool ascii_isspace(unsigned char c) noexcept {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

unsigned char ascii_fold(unsigned char c) noexcept {
    if (c >= 'A' && c <= 'Z') return static_cast<unsigned char>(c - 'A' + 'a');
    return c;
}

bool ascii_iequals_fold(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (ascii_fold(static_cast<unsigned char>(a[i])) != ascii_fold(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

bool contains_ascii_ci(std::string_view hay, std::string_view needle) noexcept {
    if (needle.empty() || hay.size() < needle.size()) return false;
    for (size_t i = 0; i + needle.size() <= hay.size(); ++i) {
        if (ascii_iequals_fold(hay.substr(i, needle.size()), needle)) return true;
    }
    return false;
}

void fold_punctuation_utf8(std::string &s) {
    static const char *const replacers[] = {
        "\xe2\x80\x93", "\xe2\x80\x94", "\xe2\x80\x99", "\xe2\x80\x98", "\xe2\x80\x9c", "\xe2\x80\x9d",
        "\xc2\xa0", "\xe2\x80\xa6"
    };
    for (const char *seq : replacers) {
        const std::string_view sv(seq);
        for (size_t pos = 0; (pos = s.find(sv, pos)) != std::string::npos; ) {
            s.replace(pos, sv.size(), " ");
            ++pos;
        }
    }
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        if (c == '_' || c == '.' || c == ',' || c == ';' || c == ':' || c == '!' || c == '?') {
            out.push_back(' ');
        } else if (c >= 0x20u && c != 0x7Fu) {
            out.push_back(static_cast<char>(c));
        }
    }
    s.swap(out);
}

void collapse_ws(std::string &s) {
    size_t w = 0;
    bool space = false;
    for (size_t r = 0; r < s.size(); ++r) {
        const unsigned char c = static_cast<unsigned char>(s[r]);
        if (ascii_isspace(c)) {
            if (!space && w > 0) {
                s[w++] = ' ';
                space = true;
            }
        } else {
            s[w++] = static_cast<char>(c);
            space = false;
        }
    }
  while (w > 0 && s[w - 1] == ' ') --w;
    s.resize(w);
}

void strip_extension(std::string &s) {
    const size_t slash = s.find_last_of("/\\");
    const size_t base = (slash == std::string::npos) ? 0 : slash + 1;
    const size_t dot = s.find_last_of('.');
    if (dot != std::string::npos && dot > base && dot + 1 < s.size()) {
        bool ok_ext = true;
        for (size_t i = dot + 1; i < s.size(); ++i) {
            const unsigned char c = static_cast<unsigned char>(s[i]);
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) {
                ok_ext = false;
                break;
            }
        }
        if (ok_ext && (s.size() - dot - 1) <= 8) {
            s.resize(dot);
        }
    }
}

void strip_leading_track_no(std::string &s) {
    size_t i = 0;
    while (i < s.size() && ascii_isspace(static_cast<unsigned char>(s[i]))) ++i;
    size_t j = i;
    int digits = 0;
    while (j < s.size() && digits < 3) {
        const unsigned char c = static_cast<unsigned char>(s[j]);
        if (c >= '0' && c <= '9') {
            ++digits;
            ++j;
        } else {
            break;
        }
    }
    if (digits == 0) return;
    while (j < s.size() && ascii_isspace(static_cast<unsigned char>(s[j]))) ++j;
    if (j >= s.size()) return;
    const char sep = s[j];
    if (sep == '-' || sep == '.' || sep == '_') {
        ++j;
    } else if (sep == ')') {
        ++j;
    } else {
        return;
    }
    while (j < s.size() && ascii_isspace(static_cast<unsigned char>(s[j]))) ++j;
    s.erase(0, j);
}

bool rip_tag_content(std::string_view inner) noexcept {
    std::vector<std::string> words;
    std::string cur;
    for (unsigned char c : inner) {
        if (c == '-' || c == '_' || c == '/' || c == '.' || c == ',' || c == ':' || ascii_isspace(c)) {
            if (!cur.empty()) {
                words.push_back(std::move(cur));
                cur.clear();
            }
        } else {
            cur.push_back(static_cast<char>(ascii_fold(c)));
        }
    }
    if (!cur.empty()) words.push_back(std::move(cur));
    if (words.empty()) return false;

    auto has_phrase = [&](std::initializer_list<std::string_view> seq) {
        if (seq.size() == 0 || words.size() < seq.size()) return false;
        for (size_t i = 0; i + seq.size() <= words.size(); ++i) {
            bool ok = true;
            size_t k = 0;
            for (std::string_view w : seq) {
                if (words[i + k] != w) {
                    ok = false;
                    break;
                }
                ++k;
            }
            if (ok) return true;
        }
        return false;
    };

    return has_phrase({"flac"}) ||
           has_phrase({"wav"}) ||
           has_phrase({"mp3"}) ||
           has_phrase({"320k"}) ||
           has_phrase({"320kbps"}) ||
           has_phrase({"320", "kbps"}) ||
           has_phrase({"24", "96"}) ||
           has_phrase({"24", "192"}) ||
           has_phrase({"24", "48"}) ||
           has_phrase({"16", "44"}) ||
           has_phrase({"24bit"}) ||
           has_phrase({"24", "bit"}) ||
           has_phrase({"16bit"}) ||
           has_phrase({"16", "bit"}) ||
           has_phrase({"lossless"}) ||
           has_phrase({"official", "video"}) ||
           has_phrase({"official", "music", "video"}) ||
           has_phrase({"official", "audio"}) ||
           has_phrase({"official", "lyric", "video"}) ||
           has_phrase({"lyric", "video"}) ||
           has_phrase({"remaster"}) ||
           has_phrase({"remastered"}) ||
           has_phrase({"hd"}) ||
           has_phrase({"hq"}) ||
           has_phrase({"digital", "download"});
}

void strip_rip_tags(std::string &s) {
    for (;;) {
        bool changed = false;
        for (size_t i = 0; i < s.size(); ++i) {
            const char open = s[i];
            if (open != '[' && open != '(') continue;
            const char close = (open == '[') ? ']' : ')';
            const size_t end = s.find(close, i + 1);
            if (end == std::string::npos) continue;
            const std::string_view inner(s.data() + i + 1, end - i - 1);
            if (rip_tag_content(inner)) {
                s.erase(i, end - i + 1);
                changed = true;
                break;
            }
        }
        if (!changed) break;
    }
    collapse_ws(s);
}

void split_feat_credit(std::string &artist, std::string &featuring) {
    static const char *const patterns[] = {
        " (feat. ", "(feat. ", " [feat. ", "[feat. ",
        " (feat ", "(feat ", " [feat ", "[feat ",
        " (ft. ", "(ft. ", " [ft. ", "[ft. ",
        " (ft ", "(ft ", " [ft ", "[ft ",
        " feat. ", " feat ", " ft. ", " ft "
    };
    std::string lowered;
    lowered.reserve(artist.size());
    for (unsigned char c : artist) lowered.push_back(static_cast<char>(ascii_fold(c)));
    size_t hit_at = std::string::npos;
    size_t hit_len = 0;
    bool bracketed = false;
    for (const char *pat : patterns) {
        const std::string_view p(pat);
        const size_t pos = lowered.find(std::string(p));
        if (pos != std::string::npos && (hit_at == std::string::npos || pos < hit_at)) {
            hit_at = pos;
            hit_len = p.size();
            bracketed = (p.find('(') != std::string_view::npos || p.find('[') != std::string_view::npos);
        }
    }
    if (hit_at == std::string::npos) return;
    featuring.assign(artist.substr(hit_at + hit_len));
    if (bracketed) {
        while (!featuring.empty() && (featuring.back() == ')' || featuring.back() == ']' || ascii_isspace(static_cast<unsigned char>(featuring.back())))) {
            featuring.pop_back();
        }
    }
    collapse_ws(featuring);
    artist.resize(hit_at);
    collapse_ws(artist);
}

std::string sanitize_metadata_label(std::string_view raw, bool treat_as_filename) {
    std::string s(raw);
    if (treat_as_filename) strip_extension(s);
    strip_leading_track_no(s);
    /* Strip [FLAC] / (Official Video) before punctuation folding destroys brackets. */
    strip_rip_tags(s);
    fold_punctuation_utf8(s);
    collapse_ws(s);
    return s;
}

bool lucene_needs_escape(unsigned char c) noexcept {
    switch (c) {
        case '+': case '-': case '&': case '|': case '!': case '(': case ')':
        case '{': case '}': case '[': case ']': case '^': case '"': case '~':
        case '*': case '?': case ':': case '\\': case '/':
            return true;
        default:
            return false;
    }
}

std::string lucene_escape(std::string_view plain) {
    std::string out;
    out.reserve(plain.size() + 8);
    for (size_t i = 0; i < plain.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(plain[i]);
        if (i + 1 < plain.size() && c == '&' && plain[i + 1] == '&') {
            out += "\\&\\&";
            ++i;
            continue;
        }
        if (i + 1 < plain.size() && c == '|' && plain[i + 1] == '|') {
            out += "\\|\\|";
            ++i;
            continue;
        }
        if (lucene_needs_escape(c)) {
            out.push_back('\\');
        }
        out.push_back(static_cast<char>(c));
    }
    return out;
}

void trim_ascii(std::string &s) {
    size_t b = 0;
    while (b < s.size() && ascii_isspace(static_cast<unsigned char>(s[b]))) ++b;
    size_t e = s.size();
    while (e > b && ascii_isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    if (b > 0 || e < s.size()) {
        s = s.substr(b, e - b);
    }
}

void split_query_artist_title(std::string &artist, std::string &title, std::string_view query) {
    static const char *const seps[] = {" - ", " – ", " — ", " / "};
    for (const char *sep : seps) {
        const std::string_view needle(sep);
        const size_t pos = query.find(needle);
        if (pos != std::string::npos && pos > 0 && pos + needle.size() < query.size()) {
            artist.assign(query.substr(0, pos));
            title.assign(query.substr(pos + needle.size()));
            trim_ascii(artist);
            trim_ascii(title);
            return;
        }
    }
    title.assign(query);
    trim_ascii(title);
}

std::vector<std::string> tokenize_utf8_words(std::string_view sv) {
    std::vector<std::string> tokens;
    std::string cur;
    for (unsigned char c : sv) {
        if (c >= 0x80u) {
            /* Preserve non-ASCII UTF-8 bytes (CJK, Cyrillic, accented Latin, Greek, Arabic, etc.) */
            cur.push_back(static_cast<char>(c));
            continue;
        }
        const unsigned char f = ascii_fold(c);
        if ((f >= 'a' && f <= 'z') || (f >= '0' && f <= '9')) {
            cur.push_back(static_cast<char>(f));
        } else if (!cur.empty()) {
            tokens.push_back(std::move(cur));
            cur.clear();
        }
    }
    if (!cur.empty()) tokens.push_back(std::move(cur));
    std::sort(tokens.begin(), tokens.end());
    tokens.erase(std::unique(tokens.begin(), tokens.end()), tokens.end());
    return tokens;
}

std::vector<uint32_t> decode_utf8_codepoints(std::string_view sv) {
    std::vector<uint32_t> cps;
    cps.reserve(sv.size());
    size_t i = 0;
    while (i < sv.size()) {
        const unsigned char c0 = static_cast<unsigned char>(sv[i]);
        if ((c0 & 0x80u) == 0) {
            cps.push_back(c0);
            ++i;
        } else if ((c0 & 0xE0u) == 0xC0u && i + 1 < sv.size()) {
            const uint32_t cp = ((c0 & 0x1Fu) << 6) | (static_cast<unsigned char>(sv[i + 1]) & 0x3Fu);
            cps.push_back(cp);
            i += 2;
        } else if ((c0 & 0xF0u) == 0xE0u && i + 2 < sv.size()) {
            const uint32_t cp = ((c0 & 0x0Fu) << 12) |
                                ((static_cast<unsigned char>(sv[i + 1]) & 0x3Fu) << 6) |
                                (static_cast<unsigned char>(sv[i + 2]) & 0x3Fu);
            cps.push_back(cp);
            i += 3;
        } else if ((c0 & 0xF8u) == 0xF0u && i + 3 < sv.size()) {
            const uint32_t cp = ((c0 & 0x07u) << 18) |
                                ((static_cast<unsigned char>(sv[i + 1]) & 0x3Fu) << 12) |
                                ((static_cast<unsigned char>(sv[i + 2]) & 0x3Fu) << 6) |
                                (static_cast<unsigned char>(sv[i + 3]) & 0x3Fu);
            cps.push_back(cp);
            i += 4;
        } else {
            cps.push_back(c0);
            ++i;
        }
    }
    return cps;
}

double jaro_winkler(std::string_view a_sv, std::string_view b_sv) {
    if (a_sv.empty() && b_sv.empty()) return 1.0;
    if (a_sv.empty() || b_sv.empty()) return 0.0;
    if (a_sv == b_sv) return 1.0;
    const auto a = decode_utf8_codepoints(a_sv);
    const auto b = decode_utf8_codepoints(b_sv);
    const size_t alen = a.size();
    const size_t blen = b.size();
    if (alen == 0 || blen == 0) return 0.0;
    const size_t half = std::max(alen, blen) / 2;
    const size_t match_dist = (half > 0) ? (half - 1) : 0;
    std::vector<char> a_match(alen, 0);
    std::vector<char> b_match(blen, 0);
    size_t matches = 0;
    for (size_t i = 0; i < alen; ++i) {
        const size_t start = (i > match_dist) ? i - match_dist : 0;
        const size_t end = std::min(i + match_dist + 1, blen);
        for (size_t j = start; j < end; ++j) {
            if (b_match[j]) continue;
            if (a[i] != b[j]) continue;
            a_match[i] = 1;
            b_match[j] = 1;
            ++matches;
            break;
        }
    }
    if (matches == 0) return 0.0;
    size_t t = 0;
    size_t k = 0;
    for (size_t i = 0; i < alen; ++i) {
        if (!a_match[i]) continue;
        while (!b_match[k]) ++k;
        if (a[i] != b[k]) ++t;
        ++k;
    }
    const double transpositions = static_cast<double>(t) / 2.0;
    const double m = static_cast<double>(matches);
    double jaro = (m / static_cast<double>(alen) + m / static_cast<double>(blen) +
                   (m - transpositions) / m) /
                  3.0;
    size_t prefix = 0;
    while (prefix < 4 && prefix < alen && prefix < blen && a[prefix] == b[prefix]) ++prefix;
    jaro += static_cast<double>(prefix) * 0.1 * (1.0 - jaro);
    return std::clamp(jaro, 0.0, 1.0);
}

double token_set_ratio(std::string_view a, std::string_view b) {
    const auto ta = tokenize_utf8_words(a);
    const auto tb = tokenize_utf8_words(b);
    if (ta.empty() && tb.empty()) return (a == b && !a.empty()) ? 1.0 : 0.0;
    if (ta.empty() || tb.empty()) return 0.0;
    size_t inter = 0;
    for (const auto &x : ta) {
        if (std::binary_search(tb.begin(), tb.end(), x)) {
            ++inter;
        }
    }
    return std::clamp((2.0 * static_cast<double>(inter)) / static_cast<double>(ta.size() + tb.size()), 0.0, 1.0);
}

std::string normalize_compare_key(std::string_view raw) {
    std::string s = sanitize_metadata_label(raw, false);
    fold_punctuation_utf8(s);
    collapse_ws(s);
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        out.push_back(static_cast<char>(c < 0x80u ? ascii_fold(c) : c));
    }
    return out;
}

double metadata_similarity(std::string_view a, std::string_view b) {
    const std::string na = normalize_compare_key(a);
    const std::string nb = normalize_compare_key(b);
    if (na.empty() && nb.empty()) return (a.empty() && b.empty()) ? 1.0 : 0.0;
    const double ts = token_set_ratio(na, nb);
    const double jw = jaro_winkler(na, nb);
    return std::clamp(std::max(ts, jw), 0.0, 1.0);
}

bool query_wants_live(const zlaf_metadata_query_t *q) noexcept {
    if (!q) return false;
    if (q->wants_live) return true;
    return contains_ascii_ci(q->title, "live") || contains_ascii_ci(q->album, "live");
}

bool candidate_has_unwanted_variant(std::string_view title, std::string_view album, bool wants_live) {
    static constexpr std::string_view needles[] = {
        "karaoke", "tribute", "instrumental", "8-bit", "8 bit", "ringtone"
    };
    const std::string hay = normalize_compare_key(std::string(title) + " " + std::string(album));
    for (const std::string_view n : needles) {
        if (contains_ascii_ci(hay, n)) return true;
    }
    const bool is_live = contains_ascii_ci(hay, "live");
    return is_live && !wants_live;
}

int https_body_to_malloc(const std::vector<uint8_t> &body, uint8_t **out_body, size_t *out_len) {
    if (out_body) *out_body = nullptr;
    if (out_len) *out_len = 0;
    if (!out_body || !out_len) return ZLAF_ERR_INVALID_ARG;
    uint8_t *raw = static_cast<uint8_t *>(std::malloc(body.size() + 1));
    if (!raw) return ZLAF_ERR_OOM;
    if (!body.empty()) std::memcpy(raw, body.data(), body.size());
    raw[body.size()] = 0;
    *out_body = raw;
    *out_len = body.size();
    return ZLAF_OK;
}

} // namespace zlaf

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

    std::vector<uint8_t> body;
    uint32_t status = 0;
    std::string err_msg;
    const int rc = zlaf::https_get_bytes(
        https_url,
        "application/json, */*",
        timeout_ms,
        16u * 1024u * 1024u,
        nullptr,
        nullptr,
        false,
        body,
        status,
        err_msg
    );
    if (out_http_status) {
        *out_http_status = status;
    }
    if (rc != ZLAF_OK) {
        set_err(err_out, err_cap, err_msg);
        return rc;
    }

    uint8_t *raw = static_cast<uint8_t *>(std::malloc(body.size() + 1));
    if (!raw) {
        set_err(err_out, err_cap, "Out of memory allocating HTTPS response buffer.");
        return ZLAF_ERR_OOM;
    }
    if (!body.empty()) {
        std::memcpy(raw, body.data(), body.size());
    }
    raw[body.size()] = 0;
    *out_body = raw;
    *out_len = body.size();
    return ZLAF_OK;
}

ZLAF_API int zlaf_https_get_mb_caa(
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

    std::vector<uint8_t> body;
    uint32_t status = 0;
    std::string err_msg;
    const int rc = zlaf::https_get_mb_caa_with_retry(
        https_url,
        "application/json, */*",
        timeout_ms,
        16u * 1024u * 1024u,
        nullptr,
        body,
        status,
        err_msg
    );
    if (out_http_status) {
        *out_http_status = status;
    }
    if (rc != ZLAF_OK) {
        set_err(err_out, err_cap, err_msg);
        return rc;
    }
    const int alloc_rc = zlaf::https_body_to_malloc(body, out_body, out_len);
    if (alloc_rc != ZLAF_OK) {
        set_err(err_out, err_cap, "Out of memory allocating HTTPS response buffer.");
        return alloc_rc;
    }
    return ZLAF_OK;
}

ZLAF_API int zlaf_https_get_authorized(
    const char *https_url,
    const char *pinned_host,
    const char *authorization,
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

    if (https_url == nullptr || out_body == nullptr || out_len == nullptr ||
        pinned_host == nullptr || pinned_host[0] == '\0') {
        set_err(err_out, err_cap, "Invalid HTTPS request arguments.");
        return ZLAF_ERR_INVALID_ARG;
    }

    std::vector<uint8_t> body;
    uint32_t status = 0;
    std::string err_msg;
    const int rc = zlaf::https_get_bytes(
        https_url,
        "application/json, */*",
        timeout_ms,
        16u * 1024u * 1024u,
        pinned_host,
        nullptr,
        false,
        authorization,
        body,
        status,
        err_msg
    );
    if (out_http_status) {
        *out_http_status = status;
    }
    if (rc != ZLAF_OK) {
        set_err(err_out, err_cap, err_msg);
        return rc;
    }
    const int alloc_rc = zlaf::https_body_to_malloc(body, out_body, out_len);
    if (alloc_rc != ZLAF_OK) {
        set_err(err_out, err_cap, "Out of memory allocating HTTPS response buffer.");
        return alloc_rc;
    }
    return ZLAF_OK;
}

ZLAF_API const char *zlaf_studio_user_agent(void) {
    return studio_user_agent_cached();
}

ZLAF_API int zlaf_metadata_sanitize_label(const char *raw_utf8, int treat_as_filename, char *out, size_t out_cap) {
    if (!out || out_cap == 0) return ZLAF_ERR_INVALID_ARG;
    out[0] = '\0';
    if (!raw_utf8) return ZLAF_ERR_INVALID_ARG;
    const std::string clean = zlaf::sanitize_metadata_label(raw_utf8, treat_as_filename != 0);
    copy_cstr(out, out_cap, clean);
    return ZLAF_OK;
}

ZLAF_API int zlaf_metadata_lucene_escape(const char *plain_utf8, char *out, size_t out_cap) {
    if (!out || out_cap == 0) return ZLAF_ERR_INVALID_ARG;
    out[0] = '\0';
    if (!plain_utf8) return ZLAF_ERR_INVALID_ARG;
    const std::string esc = zlaf::lucene_escape(plain_utf8);
    copy_cstr(out, out_cap, esc);
    return ZLAF_OK;
}

ZLAF_API int zlaf_metadata_parse_search_query(
    const char *query_utf8,
    int is_album_entity,
    zlaf_metadata_query_t *out
) {
    if (!out) return ZLAF_ERR_INVALID_ARG;
    std::memset(out, 0, sizeof(*out));
    if (!query_utf8 || !query_utf8[0]) return ZLAF_OK;

    std::string pre(query_utf8);
    zlaf::strip_leading_track_no(pre);
    zlaf::strip_rip_tags(pre);

    std::string raw_artist;
    std::string raw_title;
    zlaf::split_query_artist_title(raw_artist, raw_title, pre);

    std::string feat_pre;
    if (!raw_artist.empty()) {
        zlaf::split_feat_credit(raw_artist, feat_pre);
    }
    std::string feat_title_pre;
    if (!raw_title.empty()) {
        zlaf::split_feat_credit(raw_title, feat_title_pre);
    }

    auto finalize_part = [](std::string s) {
        zlaf::fold_punctuation_utf8(s);
        zlaf::collapse_ws(s);
        return s;
    };

    const std::string artist = finalize_part(std::move(raw_artist));
    const std::string title = finalize_part(std::move(raw_title));
    if (is_album_entity) {
        if (!artist.empty() && !title.empty()) {
            copy_cstr(out->artist, sizeof(out->artist), artist);
            copy_cstr(out->album, sizeof(out->album), title);
        } else {
            copy_cstr(out->album, sizeof(out->album), !title.empty() ? title : artist);
        }
    } else {
        copy_cstr(out->title, sizeof(out->title), title);
        copy_cstr(out->artist, sizeof(out->artist), artist);
    }

    std::string main_artist(out->artist);
    std::string feat = finalize_part(std::move(feat_pre));
    if (feat.empty()) {
        zlaf::split_feat_credit(main_artist, feat);
        copy_cstr(out->artist, sizeof(out->artist), main_artist);
    }
    std::string main_title(out->title);
    std::string feat_title = finalize_part(std::move(feat_title_pre));
    if (feat_title.empty()) {
        zlaf::split_feat_credit(main_title, feat_title);
        copy_cstr(out->title, sizeof(out->title), main_title);
    }
    if (!feat_title.empty() && feat.empty()) {
        feat = std::move(feat_title);
    }
    if (!feat.empty()) {
        copy_cstr(out->featuring, sizeof(out->featuring), feat);
    }

    out->wants_live = (zlaf::contains_ascii_ci(out->title, "live") ||
                       zlaf::contains_ascii_ci(out->album, "live"))
                          ? 1
                          : 0;
    return ZLAF_OK;
}

ZLAF_API double zlaf_metadata_similarity(const char *a_utf8, const char *b_utf8) {
    return zlaf::metadata_similarity(a_utf8 ? a_utf8 : "", b_utf8 ? b_utf8 : "");
}

ZLAF_API double zlaf_metadata_score_candidate(
    const zlaf_metadata_query_t *query,
    int32_t query_duration_ms,
    int32_t query_track_number,
    const zlaf_metadata_candidate_fields_t *candidate,
    int any_official_album_candidate
) {
    if (!query || !candidate) return 0.0;
    const char *ctitle = candidate->title ? candidate->title : "";
    const char *cartist = candidate->artist ? candidate->artist : "";
    const char *calbum = candidate->album ? candidate->album : "";
    const double title_sim = zlaf::metadata_similarity(query->title, ctitle);
    const double artist_sim = zlaf::metadata_similarity(query->artist, cartist);
    double duration_sim = 0.0;
    if (query_duration_ms > 0 && candidate->duration_ms > 0) {
        const double dt = std::fabs(static_cast<double>(query_duration_ms - candidate->duration_ms));
        duration_sim = std::max(0.0, 1.0 - dt / 15000.0);
    }
    double bonus = 0.0;
    if (query->album[0] && calbum[0] && zlaf::metadata_similarity(query->album, calbum) >= 0.92) {
        bonus += 0.05;
    }
    if (query_track_number > 0 && candidate->track_number > 0 && query_track_number == candidate->track_number) {
        bonus += 0.05;
    }
    const char *status = candidate->release_status ? candidate->release_status : "";
    const char *ptype = candidate->release_primary_type ? candidate->release_primary_type : "";
    if (ptype[0] && zlaf::ascii_iequals_fold(ptype, "Album") &&
        status[0] && zlaf::ascii_iequals_fold(status, "Official")) {
        bonus += 0.05;
    }
    double penalty = 0.0;
    if (zlaf::candidate_has_unwanted_variant(ctitle, calbum, zlaf::query_wants_live(query))) {
        penalty += 0.35;
    }
    if (any_official_album_candidate && ptype[0] && zlaf::ascii_iequals_fold(ptype, "Compilation")) {
        penalty += 0.15;
    }
    const double score =
        0.35 * title_sim + 0.30 * artist_sim + 0.20 * duration_sim + bonus - penalty;
    return std::clamp(score, 0.0, 1.0);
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

    std::string encoded_disc_id;
    if (!validate_disc_id_and_encode(disc_id, encoded_disc_id)) {
        set_err(err_out, err_cap, "Invalid MusicBrainz DiscID format.");
        return ZLAF_ERR_INVALID_ARG;
    }

    std::string_view trimmed_disc_id(disc_id);
    while (!trimmed_disc_id.empty() && (trimmed_disc_id.front() == ' ' || trimmed_disc_id.front() == '\t')) trimmed_disc_id.remove_prefix(1);
    while (!trimmed_disc_id.empty() && (trimmed_disc_id.back() == ' ' || trimmed_disc_id.back() == '\t')) trimmed_disc_id.remove_suffix(1);

    const std::string url = "https://musicbrainz.org/ws/2/discid/" + encoded_disc_id +
                            "?inc=recordings+artists+release-groups&fmt=json";
    std::vector<uint8_t> body_vec;
    uint32_t status = 0;
    std::string mb_err;
    const int rc = zlaf::https_get_mb_caa_with_retry(
        url.c_str(),
        "application/json, */*",
        12000,
        4u * 1024u * 1024u,
        "musicbrainz.org",
        body_vec,
        status,
        mb_err
    );
    if (rc != ZLAF_OK && status != 404u) {
        set_err(err_out, err_cap, mb_err);
        return rc;
    }

    std::string json_doc(reinterpret_cast<const char *>(body_vec.data()), body_vec.size());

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

    struct CandidateRelease {
        std::string rel_id;
        std::string rg_id;
        std::string album;
        std::string artist;
        std::string date_str;
        ParsedTrackList tracks;
        int score = -1;
    };

    CandidateRelease best;
    size_t search_pos = arr_open + 1;
    while (search_pos < arr_close) {
        const size_t obj_open = json_doc.find('{', search_pos);
        if (obj_open == std::string::npos || obj_open >= arr_close) break;
        const size_t obj_close = find_matching_bracket(json_doc, obj_open, '{', '}');
        if (obj_close == std::string_view::npos || obj_close > arr_close) break;

        const std::string_view rel_sv(json_doc.data() + obj_open, obj_close - obj_open + 1);
        CandidateRelease cand;
        extract_json_string_after(rel_sv, 0, "id", cand.rel_id);
        extract_json_string_after(rel_sv, 0, "title", cand.album);
        extract_json_string_after(rel_sv, 0, "date", cand.date_str);

        const size_t ac_pos = rel_sv.find("\"artist-credit\"");
        if (ac_pos != std::string_view::npos) {
            extract_json_string_after(rel_sv, ac_pos, "name", cand.artist);
        }
        const size_t rg_pos = rel_sv.find("\"release-group\"");
        if (rg_pos != std::string_view::npos) {
            extract_json_string_after(rel_sv, rg_pos, "id", cand.rg_id);
        }

        cand.tracks = select_best_medium_tracks(rel_sv, trimmed_disc_id, expected_track_count);
        cand.score = 0;
        if (cand.tracks.count > 0) cand.score += 1;
        if (cand.tracks.matches_disc_id) cand.score += 2;
        if (expected_track_count > 0 && cand.tracks.count == expected_track_count) cand.score += 8;

        if (cand.score > best.score) {
            best = std::move(cand);
            if (expected_track_count > 0 && best.tracks.count == expected_track_count && best.tracks.matches_disc_id) {
                break;
            }
        }
        search_pos = obj_close + 1;
    }

    if (best.score < 0) {
        return ZLAF_OK;
    }

    out_release->found = 1;
    copy_cstr(out_release->release_id, sizeof(out_release->release_id), best.rel_id);
    copy_cstr(out_release->release_group_id, sizeof(out_release->release_group_id), best.rg_id);
    copy_cstr(out_release->album, sizeof(out_release->album), best.album);
    copy_cstr(out_release->artist, sizeof(out_release->artist), best.artist);
    if (best.date_str.size() >= 4) {
        copy_cstr(out_release->year, sizeof(out_release->year), std::string_view(best.date_str).substr(0, 4));
    } else {
        copy_cstr(out_release->year, sizeof(out_release->year), best.date_str);
    }
    auto is_strict_uuid = [](std::string_view s) noexcept {
        if (s.size() != 36) return false;
        for (size_t i = 0; i < 36; ++i) {
            const char c = s[i];
            if (i == 8 || i == 13 || i == 18 || i == 23) {
                if (c != '-') return false;
            } else {
                const bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
                if (!hex) return false;
            }
        }
        return true;
    };
    if (is_strict_uuid(best.rel_id)) {
        const std::string ca_url = "https://coverartarchive.org/release/" + best.rel_id + "/front-500";
        copy_cstr(out_release->cover_art_url, sizeof(out_release->cover_art_url), ca_url);
    }
    out_release->track_count = best.tracks.count;
    for (int32_t i = 0; i < best.tracks.count && i < 99; ++i) {
        copy_cstr(out_release->track_titles[i], 256, best.tracks.titles[i]);
    }
    return ZLAF_OK;
}

} // extern "C"
