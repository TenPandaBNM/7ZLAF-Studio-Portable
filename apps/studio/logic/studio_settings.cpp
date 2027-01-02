#include "logic/studio_settings.hpp"
#include "logic/studio_track_readout.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <system_error>

#ifdef _WIN32
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #include <windows.h>
  #include <shlobj.h>
#endif

namespace zlaf::studio {

namespace {

#ifdef _WIN32
std::string wide_to_utf8(std::wstring_view w) {
    if (w.empty()) return {};
    const int needed = WideCharToMultiByte(
        CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr
    );
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(
        CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), needed, nullptr, nullptr
    );
    return out;
}

std::wstring utf8_to_wide(std::string_view s) {
    if (s.empty()) return {};
    const int needed = MultiByteToWideChar(
        CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0
    );
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(
        CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), needed
    );
    return out;
}

std::string query_known_folder_utf8(const KNOWNFOLDERID &rfid) {
    PWSTR raw = nullptr;
    std::string res;
    if (SUCCEEDED(SHGetKnownFolderPath(rfid, KF_FLAG_DEFAULT, nullptr, &raw)) && raw) {
        res = wide_to_utf8(raw);
    }
    if (raw) CoTaskMemFree(raw);
    return res;
}

std::string read_windows_installer_reg_string_utf8(const wchar_t *value_name) {
    wchar_t raw_buf[2048]{};
    DWORD cb = sizeof(raw_buf) - sizeof(wchar_t);
    DWORD reg_type = 0;
    const LSTATUS st = RegGetValueW(
        HKEY_CURRENT_USER,
        L"Software\\TenPandaBNM\\7ZLAFStudio",
        value_name,
        RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND,
        &reg_type,
        raw_buf,
        &cb
    );
    if (st != ERROR_SUCCESS || raw_buf[0] == L'\0') {
        return {};
    }
    if (reg_type == REG_EXPAND_SZ) {
        wchar_t exp_buf[2048]{};
        const DWORD n = ExpandEnvironmentStringsW(raw_buf, exp_buf, 2048);
        if (n > 0 && n < 2048) {
            return trim_ascii(wide_to_utf8(exp_buf));
        }
    }
    return trim_ascii(wide_to_utf8(raw_buf));
}
#endif

std::string get_env_utf8(const char *name) {
#ifdef _WIN32
    const std::wstring wname = utf8_to_wide(name);
    wchar_t buf[4096]{};
    const DWORD n = GetEnvironmentVariableW(wname.c_str(), buf, 4096);
    if (n > 0 && n < 4096) {
        return wide_to_utf8(std::wstring_view(buf, n));
    }
    return {};
#else
    const char *v = std::getenv(name);
    return v ? std::string(v) : std::string{};
#endif
}

std::string unescape_qsettings_ini_token(std::string_view raw, bool is_key) {
    std::string s = trim_ascii(raw);
    if (!is_key && s.size() >= 2 && s.front() == '"' && s.back() == '"') {
        s = s.substr(1, s.size() - 2);
    }
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (is_key && c == '%' && i + 2 < s.size()) {
            auto hex_val = [](char ch) -> int {
                if (ch >= '0' && ch <= '9') return ch - '0';
                if (ch >= 'a' && ch <= 'f') return 10 + (ch - 'a');
                if (ch >= 'A' && ch <= 'F') return 10 + (ch - 'A');
                return -1;
            };
            const int hi = hex_val(s[i + 1]);
            const int lo = hex_val(s[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        }
        if (!is_key && c == '\\' && i + 1 < s.size()) {
            const char n = s[++i];
            switch (n) {
            case 'n': out.push_back('\n'); break;
            case 'r': out.push_back('\r'); break;
            case 't': out.push_back('\t'); break;
            case '\\': out.push_back('\\'); break;
            case '"': out.push_back('"'); break;
            case 'x':
                if (i + 2 < s.size()) {
                    char hex[3]{s[i + 1], s[i + 2], '\0'};
                    char *ep = nullptr;
                    const unsigned long byte = std::strtoul(hex, &ep, 16);
                    if (ep && *ep == '\0') {
                        out.push_back(static_cast<char>(byte));
                        i += 2;
                        break;
                    }
                }
                out.push_back('x');
                break;
            default:
                out.push_back(n);
                break;
            }
            continue;
        }
        out.push_back(c);
    }
    return out;
}

bool parse_qt_rect_value(std::string_view raw, WindowGeometry &geom_out) {
    /* QSettings INI format: @Rect(x y w h) */
    if (!raw.starts_with("@Rect(") || raw.back() != ')') return false;
    const std::string inner = trim_ascii(raw.substr(6, raw.size() - 7));
    int x = 0, y = 0, w = 0, h = 0;
    if (std::sscanf(inner.c_str(), "%d %d %d %d", &x, &y, &w, &h) == 4 && w > 100 && h > 100) {
        geom_out.x = x;
        geom_out.y = y;
        geom_out.width = w;
        geom_out.height = h;
        geom_out.valid = true;
        return true;
    }
    return false;
}

std::string clean_generic_path(std::string_view raw) {
    const std::filesystem::path p = u8_to_path(trim_ascii(raw)).lexically_normal();
    std::string s = path_to_u8(p);
    for (char &c : s) {
        if (c == '\\') c = '/';
    }
    while (s.size() > 1 && s.back() == '/') {
#ifdef _WIN32
        if (s.size() == 3 && s[1] == ':') break;
#endif
        s.pop_back();
    }
    return s;
}

} // namespace

std::filesystem::path u8_to_path(std::string_view utf8) {
#ifdef _WIN32
    return std::filesystem::path(utf8_to_wide(utf8));
#else
    return std::filesystem::path(std::string(utf8));
#endif
}

std::string path_to_u8(const std::filesystem::path &p) {
#ifdef _WIN32
    return wide_to_utf8(p.wstring());
#else
    return p.string();
#endif
}

std::string path_to_native_u8(const std::filesystem::path &p) {
    std::filesystem::path norm = p;
    norm.make_preferred();
    return path_to_u8(norm);
}

WindowGeometry clamp_window_geometry(
    const WindowGeometry &saved,
    const std::vector<MonitorWorkArea> &monitors,
    int min_width,
    int min_height
) {
    WindowGeometry out = saved;
    out.width = std::max(min_width, out.width);
    out.height = std::max(min_height, out.height);
    if (monitors.empty()) {
        out.valid = true;
        return out;
    }

    /* Pick monitor with largest intersection area, else primary (monitors[0]) */
    size_t best_idx = 0;
    int64_t best_area = -1;
    for (size_t i = 0; i < monitors.size(); ++i) {
        const auto &m = monitors[i];
        const int ix0 = std::max(out.x, m.x);
        const int iy0 = std::max(out.y, m.y);
        const int ix1 = std::min(out.x + out.width, m.x + m.width);
        const int iy1 = std::min(out.y + out.height, m.y + m.height);
        const int64_t area = (ix1 > ix0 && iy1 > iy0)
                                 ? static_cast<int64_t>(ix1 - ix0) * static_cast<int64_t>(iy1 - iy0)
                                 : 0;
        if (area > best_area) {
            best_area = area;
            best_idx = i;
        }
    }

    const auto &target = monitors[best_idx];
    out.width = std::min(out.width, std::max(min_width, target.width));
    out.height = std::min(out.height, std::max(min_height, target.height));
    if (best_area <= 0) {
        /* Off-screen monitor disconnected: center on primary monitor */
        const auto &prim = monitors.front();
        out.width = std::min(out.width, std::max(min_width, prim.width));
        out.height = std::min(out.height, std::max(min_height, prim.height));
        out.x = prim.x + std::max(0, (prim.width - out.width) / 2);
        out.y = prim.y + std::max(0, (prim.height - out.height) / 2);
    } else {
        const int max_x = target.x + std::max(0, target.width - out.width);
        const int max_y = target.y + std::max(0, target.height - out.height);
        out.x = std::clamp(out.x, target.x, max_x);
        out.y = std::clamp(out.y, target.y, max_y);
    }
    out.valid = true;
    return out;
}

std::filesystem::path SettingsStore::resolve_default_settings_path(const std::filesystem::path &exe_dir) {
    std::error_code ec;
    if (!exe_dir.empty()) {
        const auto portable_file = exe_dir / "portable_settings.json";
        const auto portable_flag = exe_dir / "portable.flag";
        if (std::filesystem::exists(portable_file, ec) || std::filesystem::exists(portable_flag, ec)) {
            return portable_file;
        }
    }
#ifdef _WIN32
    std::string appdata = query_known_folder_utf8(FOLDERID_RoamingAppData);
    if (appdata.empty()) appdata = get_env_utf8("APPDATA");
    if (!appdata.empty()) {
        return u8_to_path(appdata) / "7ZLAF" / "Studio" / "settings.json";
    }
    return exe_dir.empty() ? std::filesystem::path("settings.json") : (exe_dir / "portable_settings.json");
#else
    std::string xdg = trim_ascii(get_env_utf8("XDG_CONFIG_HOME"));
    if (!xdg.empty()) {
        const auto xp = u8_to_path(xdg);
        if (xp.is_absolute()) {
            return xp / "7zlaf" / "settings.json";
        }
    }
    std::string home = trim_ascii(get_env_utf8("HOME"));
    if (!home.empty()) {
        return u8_to_path(home) / ".config" / "7zlaf" / "settings.json";
    }
    return std::filesystem::path("settings.json");
#endif
}

SettingsStore::SettingsStore(std::filesystem::path json_path, bool allow_ambient_migration)
    : path_(std::move(json_path)), allow_ambient_(allow_ambient_migration) {
    std::error_code ec;
    if (std::filesystem::exists(path_, ec)) {
        load_from_disk_unlocked();
        return;
    }
    if (allow_ambient_) {
        bool imported = false;
#ifdef _WIN32
        imported = import_from_qsettings_registry();
        if (!imported) {
            std::string appdata = query_known_folder_utf8(FOLDERID_RoamingAppData);
            if (!appdata.empty()) {
                const auto ini = u8_to_path(appdata) / "7ZLAF Studio" / "Qt Preview.ini";
                if (std::filesystem::exists(ini, ec)) {
                    imported = import_from_qsettings_ini(ini);
                }
            }
        }
#else
        std::string xdg = trim_ascii(get_env_utf8("XDG_CONFIG_HOME"));
        std::filesystem::path cfg_root;
        if (!xdg.empty() && u8_to_path(xdg).is_absolute()) {
            cfg_root = u8_to_path(xdg);
        } else {
            const std::string home = trim_ascii(get_env_utf8("HOME"));
            if (!home.empty()) cfg_root = u8_to_path(home) / ".config";
        }
        if (!cfg_root.empty()) {
            const auto ini = cfg_root / "7ZLAF Studio" / "Qt Preview.conf";
            if (std::filesystem::exists(ini, ec)) {
                imported = import_from_qsettings_ini(ini);
            }
        }
#endif
        if (imported) {
            std::lock_guard<std::mutex> lk(mutex_);
            save_to_disk_unlocked();
        }
    }
}

bool SettingsStore::migrated_from_qt6() const noexcept {
    std::lock_guard<std::mutex> lk(mutex_);
    return migrated_from_qt6_;
}

bool SettingsStore::reload() {
    std::lock_guard<std::mutex> lk(mutex_);
    return load_from_disk_unlocked();
}

bool SettingsStore::save() {
    std::lock_guard<std::mutex> lk(mutex_);
    return save_to_disk_unlocked();
}

bool SettingsStore::load_from_disk_unlocked() {
    std::ifstream ifs(path_, std::ios::binary);
    if (!ifs) return false;
    const std::string raw((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    JsonValue root;
    if (!parse_json(raw, root) || !root.is_object()) return false;
    values_.clear();
    migrated_from_qt6_ = false;
    for (const auto &[k, v] : root.as_object()) {
        if (k == "migrated_from_qt6") {
            migrated_from_qt6_ = v.as_bool(false);
            continue;
        }
        values_[k] = v;
    }
    return true;
}

bool SettingsStore::save_to_disk_unlocked() {
    if (path_.empty()) return false;
    std::error_code ec;
    if (path_.has_parent_path()) {
        std::filesystem::create_directories(path_.parent_path(), ec);
    }
    JsonObject root = values_;
    if (migrated_from_qt6_) {
        root["migrated_from_qt6"] = JsonValue(true);
    }
    const std::string payload = serialize_json(JsonValue(std::move(root)), true);

    std::filesystem::path tmp_path = path_;
    tmp_path += ".tmp";
    {
        std::ofstream ofs(tmp_path, std::ios::binary | std::ios::trunc);
        if (!ofs) return false;
        ofs.write(payload.data(), static_cast<std::streamsize>(payload.size()));
        ofs.flush();
        if (!ofs) return false;
    }
    std::filesystem::rename(tmp_path, path_, ec);
    if (ec) {
        /* DEF-12: the unconditional remove()+rename() fallback clobbered a
         * read-only settings.json and stripped its +R attribute (94 -> 624 B
         * silent overwrite). Only fall back when the destination is NOT
         * read-only; a read-only destination refuses the save and the
         * original file plus its attributes stay intact. save() returns
         * false so the failure is surfaced instead of swallowed. */
        bool dst_readonly = false;
#ifdef _WIN32
        {
            const DWORD attrs = ::GetFileAttributesW(path_.c_str());
            dst_readonly = (attrs != INVALID_FILE_ATTRIBUTES) &&
                           (attrs & FILE_ATTRIBUTE_READONLY) != 0;
        }
#else
        {
            std::error_code sec;
            const auto perms = std::filesystem::status(path_, sec).permissions();
            if (!sec) dst_readonly = (perms & std::filesystem::perms::owner_write) ==
                                     std::filesystem::perms::none;
        }
#endif
        if (!dst_readonly) {
            std::filesystem::remove(path_, ec);
            ec.clear();
            std::filesystem::rename(tmp_path, path_, ec);
        }
        if (ec) {
            std::filesystem::remove(tmp_path, ec);
            return false;
        }
    }
    return true;
}

bool SettingsStore::contains(std::string_view key) const {
    std::lock_guard<std::mutex> lk(mutex_);
    return values_.find(std::string(key)) != values_.end();
}

std::vector<std::string> SettingsStore::all_keys() const {
    std::lock_guard<std::mutex> lk(mutex_);
    std::vector<std::string> keys;
    keys.reserve(values_.size());
    for (const auto &[k, _] : values_) {
        keys.push_back(k);
    }
    return keys;
}

bool SettingsStore::has_any_user_keys() const {
    std::lock_guard<std::mutex> lk(mutex_);
    return !values_.empty();
}

std::string SettingsStore::get_string(std::string_view key, std::string_view fallback) const {
    std::lock_guard<std::mutex> lk(mutex_);
    auto it = values_.find(std::string(key));
    if (it == values_.end() || it->second.is_null()) return std::string(fallback);
    return it->second.as_string(fallback);
}

bool SettingsStore::get_bool(std::string_view key, bool fallback) const {
    std::lock_guard<std::mutex> lk(mutex_);
    auto it = values_.find(std::string(key));
    if (it == values_.end() || it->second.is_null()) return fallback;
    return it->second.as_bool(fallback);
}

int SettingsStore::get_int(std::string_view key, int fallback) const {
    std::lock_guard<std::mutex> lk(mutex_);
    auto it = values_.find(std::string(key));
    if (it == values_.end() || it->second.is_null()) return fallback;
    return it->second.as_int(fallback);
}

void SettingsStore::set_string(std::string_view key, std::string_view value) {
    std::lock_guard<std::mutex> lk(mutex_);
    values_[std::string(key)] = JsonValue(std::string(value));
}

void SettingsStore::set_bool(std::string_view key, bool value) {
    std::lock_guard<std::mutex> lk(mutex_);
    values_[std::string(key)] = JsonValue(value);
}

void SettingsStore::set_int(std::string_view key, int value) {
    std::lock_guard<std::mutex> lk(mutex_);
    values_[std::string(key)] = JsonValue(value);
}

void SettingsStore::remove(std::string_view key) {
    std::lock_guard<std::mutex> lk(mutex_);
    values_.erase(std::string(key));
}

void SettingsStore::clear() {
    std::lock_guard<std::mutex> lk(mutex_);
    values_.clear();
}

void SettingsStore::reset_preserving_setup_keys() {
    std::lock_guard<std::mutex> lk(mutex_);
    static constexpr std::array<const char *, 3> kKeep = {
        "setup/default_output_dir",
        "setup/initial_setup_completed",
        "setup/xdg_desktop_installed"
    };
    JsonObject preserved;
    for (const char *k : kKeep) {
        auto it = values_.find(k);
        if (it != values_.end()) {
            preserved[k] = it->second;
        }
    }
    values_ = std::move(preserved);
    save_to_disk_unlocked();
}

WindowGeometry SettingsStore::get_window_geometry() const {
    std::lock_guard<std::mutex> lk(mutex_);
    WindowGeometry g;
    auto it_w = values_.find("window/width");
    auto it_h = values_.find("window/height");
    if (it_w != values_.end() && it_h != values_.end()) {
        g.width = it_w->second.as_int(1200);
        g.height = it_h->second.as_int(800);
        auto it_x = values_.find("window/x");
        auto it_y = values_.find("window/y");
        g.x = (it_x != values_.end()) ? it_x->second.as_int(100) : 100;
        g.y = (it_y != values_.end()) ? it_y->second.as_int(80) : 80;
        auto it_m = values_.find("window/maximized");
        g.maximized = (it_m != values_.end()) ? it_m->second.as_bool(false) : false;
        g.valid = (g.width >= 320 && g.height >= 240);
    }
    return g;
}

void SettingsStore::set_window_geometry(const WindowGeometry &geom) {
    std::lock_guard<std::mutex> lk(mutex_);
    values_["window/x"] = JsonValue(geom.x);
    values_["window/y"] = JsonValue(geom.y);
    values_["window/width"] = JsonValue(geom.width);
    values_["window/height"] = JsonValue(geom.height);
    values_["window/maximized"] = JsonValue(geom.maximized);
}

std::string normalize_replaygain_mode(std::string_view raw) {
    const std::string m = ascii_to_lower(trim_ascii(raw));
    if (m == "auto" || m == "track" || m == "album" || m == "off") {
        return m;
    }
    return "off";
}

std::string SettingsStore::get_replaygain_mode(std::string_view fallback) const {
    return normalize_replaygain_mode(get_string("audio/replaygain_mode", normalize_replaygain_mode(fallback)));
}

void SettingsStore::set_replaygain_mode(std::string_view mode) {
    set_string("audio/replaygain_mode", normalize_replaygain_mode(mode));
}

bool SettingsStore::get_true_peak_limiter(bool fallback) const {
    return get_bool("audio/true_peak_limiter", fallback);
}

void SettingsStore::set_true_peak_limiter(bool enabled) {
    set_bool("audio/true_peak_limiter", enabled);
}

int normalize_v7_chunk_ms(int raw_ms) {
    switch (raw_ms) {
    case 0:
    case 2000:
    case 4000:
    case 8000:
        return raw_ms;
    default:
        return 0;
    }
}

int normalize_v7_decode_workers(int raw_workers) {
    switch (raw_workers) {
    case 0:
    case 1:
    case 2:
    case 4:
    case 8:
        return raw_workers;
    default:
        return 0;
    }
}

bool SettingsStore::get_developer_enabled() const {
    return get_bool("developer/enabled", false);
}

void SettingsStore::set_developer_enabled(bool enabled) {
    set_bool("developer/enabled", enabled);
}

bool SettingsStore::get_v7_encoders_enabled() const {
    return get_developer_enabled() && get_bool("developer/enable_v7_encoders", false);
}

void SettingsStore::set_v7_encoders_enabled(bool enabled) {
    set_bool("developer/enable_v7_encoders", enabled);
}

int SettingsStore::get_v7_chunk_ms() const {
    return normalize_v7_chunk_ms(get_int("developer/v7_chunk_ms", 0));
}

void SettingsStore::set_v7_chunk_ms(int chunk_ms) {
    set_int("developer/v7_chunk_ms", normalize_v7_chunk_ms(chunk_ms));
}

int SettingsStore::get_v7_decode_workers() const {
    return normalize_v7_decode_workers(get_int("developer/v7_decode_workers", 0));
}

void SettingsStore::set_v7_decode_workers(int workers) {
    set_int("developer/v7_decode_workers", normalize_v7_decode_workers(workers));
}

void SettingsStore::reset_developer_options() {
    set_bool("developer/enabled", false);
    set_bool("developer/enable_v7_encoders", false);
    set_int("developer/v7_chunk_ms", 0);
    set_int("developer/v7_decode_workers", 0);
}

void SettingsStore::apply_qt_raw_key_value_unlocked(const std::string &key, const std::string &raw_val) {
    if (key.empty()) return;
    WindowGeometry rect_geom;
    if (parse_qt_rect_value(raw_val, rect_geom)) {
        values_["window/x"] = JsonValue(rect_geom.x);
        values_["window/y"] = JsonValue(rect_geom.y);
        values_["window/width"] = JsonValue(rect_geom.width);
        values_["window/height"] = JsonValue(rect_geom.height);
        return;
    }
    if (raw_val.starts_with("@ByteArray(") || raw_val.starts_with("@Variant(")) {
        /* Skip opaque Qt binary QWidget::saveGeometry blobs gracefully */
        return;
    }
    if (ascii_iequals(raw_val, "true")) {
        values_[key] = JsonValue(true);
        return;
    }
    if (ascii_iequals(raw_val, "false")) {
        values_[key] = JsonValue(false);
        return;
    }
    /* Integer check */
    if (!raw_val.empty()) {
        size_t idx = (raw_val[0] == '-' || raw_val[0] == '+') ? 1 : 0;
        bool all_digits = (idx < raw_val.size());
        for (; idx < raw_val.size(); ++idx) {
            if (raw_val[idx] < '0' || raw_val[idx] > '9') {
                all_digits = false;
                break;
            }
        }
        if (all_digits && raw_val.size() <= 11) {
            char *ep = nullptr;
            const long long v = std::strtoll(raw_val.c_str(), &ep, 10);
            if (ep && *ep == '\0') {
                /* Keep year or numeric string keys as strings if appropriate, else int */
                values_[key] = JsonValue(static_cast<int64_t>(v));
                return;
            }
        }
    }
    values_[key] = JsonValue(raw_val);
}

bool SettingsStore::import_from_qsettings_ini(const std::filesystem::path &ini_path) {
    std::ifstream ifs(ini_path, std::ios::binary);
    if (!ifs) return false;
    std::lock_guard<std::mutex> lk(mutex_);
    std::string section;
    std::string line;
    size_t imported_count = 0;
    while (std::getline(ifs, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        /* Strip UTF-8 BOM on line 1 */
        if (line.size() >= 3 &&
            static_cast<uint8_t>(line[0]) == 0xEF &&
            static_cast<uint8_t>(line[1]) == 0xBB &&
            static_cast<uint8_t>(line[2]) == 0xBF) {
            line.erase(0, 3);
        }
        const std::string trimmed = trim_ascii(line);
        if (trimmed.empty() || trimmed[0] == ';' || trimmed[0] == '#') continue;
        if (trimmed.front() == '[' && trimmed.back() == ']') {
            section = unescape_qsettings_ini_token(trimmed.substr(1, trimmed.size() - 2), true);
            if (ascii_iequals(section, "General")) section.clear();
            continue;
        }
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string raw_k = unescape_qsettings_ini_token(std::string_view(line).substr(0, eq), true);
        const std::string raw_v = unescape_qsettings_ini_token(std::string_view(line).substr(eq + 1), false);
        if (raw_k.empty()) continue;
        std::string full_key = section.empty() ? raw_k : (section + "/" + raw_k);
        for (char &c : full_key) {
            if (c == '\\') c = '/';
        }
        apply_qt_raw_key_value_unlocked(full_key, raw_v);
        ++imported_count;
    }
    if (imported_count > 0) {
        migrated_from_qt6_ = true;
        return true;
    }
    return false;
}

#ifdef _WIN32
namespace {

void walk_qsettings_reg_tree(
    HKEY root_key,
    const std::wstring &subkey_path,
    const std::string &prefix,
    std::function<void(const std::string &, const std::string &, bool, DWORD)> on_entry
) {
    HKEY hk = nullptr;
    if (RegOpenKeyExW(root_key, subkey_path.c_str(), 0, KEY_READ, &hk) != ERROR_SUCCESS || !hk) {
        return;
    }

    DWORD index = 0;
    wchar_t val_name[512]{};
    std::vector<uint8_t> data_buf(16384);
    while (true) {
        DWORD name_len = 512;
        DWORD type = 0;
        DWORD data_len = static_cast<DWORD>(data_buf.size());
        const LSTATUS st = RegEnumValueW(
            hk, index++, val_name, &name_len, nullptr, &type, data_buf.data(), &data_len
        );
        if (st == ERROR_NO_MORE_ITEMS) break;
        if (st != ERROR_SUCCESS || name_len == 0) continue;
        std::string k = wide_to_utf8(std::wstring_view(val_name, name_len));
        if (k == ".") continue;
        for (char &c : k) {
            if (c == '\\') c = '/';
        }
        const std::string full_key = prefix.empty() ? k : (prefix + "/" + k);
        if (type == REG_DWORD && data_len >= sizeof(DWORD)) {
            DWORD dw = 0;
            std::memcpy(&dw, data_buf.data(), sizeof(DWORD));
            on_entry(full_key, {}, true, dw);
        } else if ((type == REG_SZ || type == REG_EXPAND_SZ) && data_len >= sizeof(wchar_t)) {
            const auto *wptr = reinterpret_cast<const wchar_t *>(data_buf.data());
            size_t wchars = data_len / sizeof(wchar_t);
            while (wchars > 0 && wptr[wchars - 1] == L'\0') --wchars;
            on_entry(full_key, wide_to_utf8(std::wstring_view(wptr, wchars)), false, 0);
        }
    }

    DWORD sub_idx = 0;
    wchar_t sub_name[512]{};
    while (true) {
        DWORD sub_len = 512;
        const LSTATUS st = RegEnumKeyExW(hk, sub_idx++, sub_name, &sub_len, nullptr, nullptr, nullptr, nullptr);
        if (st == ERROR_NO_MORE_ITEMS) break;
        if (st != ERROR_SUCCESS || sub_len == 0) continue;
        const std::wstring child_w(sub_name, sub_len);
        const std::string child_u8 = wide_to_utf8(child_w);
        const std::string next_prefix = prefix.empty() ? child_u8 : (prefix + "/" + child_u8);
        walk_qsettings_reg_tree(root_key, subkey_path + L"\\" + child_w, next_prefix, on_entry);
    }

    RegCloseKey(hk);
}

} // namespace

bool SettingsStore::import_from_qsettings_registry(std::wstring_view subkey) {
    std::lock_guard<std::mutex> lk(mutex_);
    size_t count = 0;
    walk_qsettings_reg_tree(
        HKEY_CURRENT_USER,
        std::wstring(subkey),
        {},
        [&](const std::string &key, const std::string &str_val, bool is_dword, DWORD dw_val) {
            if (is_dword) {
                values_[key] = JsonValue(static_cast<int>(dw_val));
            } else {
                apply_qt_raw_key_value_unlocked(key, str_val);
            }
            ++count;
        }
    );
    if (count > 0) {
        migrated_from_qt6_ = true;
        return true;
    }
    return false;
}
#endif

bool is_valid_absolute_output_path(std::string_view raw) {
    const std::string trimmed = trim_ascii(raw);
    if (trimmed.empty()) return false;
    static constexpr const char kBadChars[] = "<>|?*\"";
    for (char bad : kBadChars) {
        if (bad != '\0' && trimmed.find(bad) != std::string::npos) {
            return false;
        }
    }
    const std::filesystem::path p = u8_to_path(trimmed);
    return p.is_absolute();
}

std::string default_music_folder() {
    std::error_code ec;
#ifdef _WIN32
    const std::string music = query_known_folder_utf8(FOLDERID_Music);
    if (!music.empty()) {
        const auto mp = u8_to_path(music);
        if (std::filesystem::exists(mp, ec)) {
            return path_to_native_u8(mp);
        }
    }
    const std::string prof = query_known_folder_utf8(FOLDERID_Profile);
    if (!prof.empty()) {
        return path_to_native_u8(u8_to_path(prof));
    }
    const std::string env_up = get_env_utf8("USERPROFILE");
    if (!env_up.empty()) return path_to_native_u8(u8_to_path(env_up));
    return "C:\\";
#else
    const std::string home = trim_ascii(get_env_utf8("HOME"));
    if (!home.empty()) {
        const auto hp = u8_to_path(home);
        const auto mp = hp / "Music";
        if (std::filesystem::exists(mp, ec)) {
            return path_to_native_u8(mp);
        }
        return path_to_native_u8(hp);
    }
    return "/";
#endif
}

bool has_configured_default_output_folder(const SettingsStore *store) {
    if (store) {
        const std::string cfg = trim_ascii(store->get_string("setup/default_output_dir"));
        if (is_valid_absolute_output_path(cfg)) {
            return true;
        }
        if (store->is_isolated()) {
            return false;
        }
    }
#ifdef _WIN32
    const std::string reg_out = read_windows_installer_reg_string_utf8(L"OutputDirectory");
    if (is_valid_absolute_output_path(reg_out)) {
        return true;
    }
#endif
    return false;
}

std::string default_output_folder(const SettingsStore *store) {
    if (store) {
        const std::string cfg = trim_ascii(store->get_string("setup/default_output_dir"));
        if (is_valid_absolute_output_path(cfg)) {
            return path_to_native_u8(u8_to_path(clean_generic_path(cfg)));
        }
        if (store->is_isolated()) {
            return default_music_folder();
        }
    }
#ifdef _WIN32
    const std::string reg_out = read_windows_installer_reg_string_utf8(L"OutputDirectory");
    if (is_valid_absolute_output_path(reg_out)) {
        return path_to_native_u8(u8_to_path(clean_generic_path(reg_out)));
    }
#endif
    return default_music_folder();
}

bool apply_windows_installer_defaults(
    SettingsStore &store,
    const std::map<std::string, std::string> &installer_values
) {
    auto lookup = [&](const char *k) -> std::string {
        auto it = installer_values.find(k);
        return (it != installer_values.end()) ? trim_ascii(it->second) : std::string{};
    };

    bool changed = false;
    if (!store.contains("setup/default_output_dir")) {
        const std::string out_dir = lookup("OutputDirectory");
        if (is_valid_absolute_output_path(out_dir)) {
            store.set_string("setup/default_output_dir", clean_generic_path(out_dir));
            changed = true;
        }
    }
    if (!store.contains("appearance/theme")) {
        const std::string theme = ascii_to_lower(lookup("DefaultColorTheme"));
        if (theme == "system" || theme == "dark" || theme == "light") {
            store.set_string("appearance/theme", theme);
            changed = true;
        }
    }
    if (!store.contains("conversion/encoder_backend")) {
        const std::string enc = lookup("DefaultEncoderMode");
        if (!enc.empty()) {
            bool invalid = false;
            const std::string norm = normalize_encoder_backend_id(enc, &invalid, nullptr);
            if (!invalid) {
                store.set_string("conversion/encoder_backend", norm);
                changed = true;
            }
        }
    }
    if (!store.contains("placeholders/cd_auto_load_var")) {
        const std::string cd_auto = lookup("DefaultCdAutoLoad");
        if (cd_auto == "0" || cd_auto == "1") {
            store.set_bool("placeholders/cd_auto_load_var", cd_auto == "1");
            changed = true;
        }
    }
    if (!store.contains("cd/auto_online_metadata")) {
        const std::string online_art = lookup("DefaultOnlineArt");
        if (online_art == "0" || online_art == "1") {
            store.set_bool("cd/auto_online_metadata", online_art == "1");
            changed = true;
        }
    }
    if (changed) {
        store.save();
    }
    return changed;
}

bool apply_windows_installer_defaults(SettingsStore &store) {
#ifdef _WIN32
    if (store.is_isolated()) return false;
    std::map<std::string, std::string> vals;
    auto put_if_set = [&](const char *key, const wchar_t *reg_name) {
        const std::string v = read_windows_installer_reg_string_utf8(reg_name);
        if (!v.empty()) vals[key] = v;
    };
    put_if_set("OutputDirectory", L"OutputDirectory");
    put_if_set("DefaultColorTheme", L"DefaultColorTheme");
    put_if_set("DefaultEncoderMode", L"DefaultEncoderMode");
    put_if_set("DefaultCdAutoLoad", L"DefaultCdAutoLoad");
    put_if_set("DefaultOnlineArt", L"DefaultOnlineArt");
    if (!vals.empty()) {
        return apply_windows_installer_defaults(store, vals);
    }
#else
    (void)store;
#endif
    return false;
}

bool should_show_linux_initial_setup(
    SettingsStore &store,
    bool force_show,
    bool simulate_linux_platform
) {
    if (force_show) {
        return true;
    }
#if defined(__linux__) && !defined(__ANDROID__)
    constexpr bool kIsLinuxDesktop = true;
#else
    constexpr bool kIsLinuxDesktop = false;
#endif
    if (!kIsLinuxDesktop && !simulate_linux_platform) {
        return false;
    }
    if (store.get_bool("setup/initial_setup_completed", false)) {
        return false;
    }
    if (store.has_any_user_keys()) {
        /* Existing user upgrading from a prior release — preserve saved preferences untouched */
        store.set_bool("setup/initial_setup_completed", true);
        store.save();
        return false;
    }
    return true;
}

} // namespace zlaf::studio
