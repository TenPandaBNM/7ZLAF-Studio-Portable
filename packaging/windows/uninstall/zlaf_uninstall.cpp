// 7ZLAF-Studio-Uninstall.exe
//
// Elevated cleanup utility for 7ZLAF Studio's Windows Installer state. It uninstalls every
// registered 7ZLAF Studio MSI (and any leftover Burn Setup.exe bundle), then scrubs orphaned
// Installer registration for those ProductCodes / the product UpgradeCode so a fresh install
// or a downgrade no longer fails with WIX_DOWNGRADE_DETECTED.
//
// Only keys that belong to the UpgradeCodes read from build_msi.wxs / build_bundle.wxs, or to
// products named "<kProductNamePrefix>*" published by kManufacturer, are touched.

#include <windows.h>

#include <msi.h>
#include <sddl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cstdio>
#include <cwchar>
#include <cwctype>
#include <filesystem>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <share.h>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "zlaf_uninstall_codes.hpp"
#include "zlaf_uninstall_guid.hpp"

namespace fs = std::filesystem;
using namespace zlaf_uninstall;

namespace {

constexpr int kExitOk = 0;
constexpr int kExitFailure = 1;
constexpr int kExitUsage = 2;
constexpr int kExitRebootRequired = 3010;

constexpr wchar_t kLogFileName[] = L"7zlaf-uninstall.log";
constexpr wchar_t kMsiLogFileName[] = L"7zlaf-uninstall-msi.log";
constexpr wchar_t kBundleLogFileName[] = L"7zlaf-uninstall-bundle.log";

constexpr wchar_t kUserInstallerKey[] = L"Software\\Microsoft\\Installer";
constexpr wchar_t kMachineInstallerKey[] = L"SOFTWARE\\Classes\\Installer";
constexpr wchar_t kUserDataKey[] = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Installer\\UserData";
constexpr wchar_t kManagedKey[] = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Installer\\Managed";
constexpr wchar_t kUninstallKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall";
constexpr wchar_t kUserDependenciesKey[] = L"Software\\Classes\\Installer\\Dependencies";
constexpr wchar_t kMachineDependenciesKey[] = L"SOFTWARE\\Classes\\Installer\\Dependencies";
constexpr wchar_t kPreferencesKey[] = L"Software\\TenPandaBNM\\7ZLAFStudio";
constexpr wchar_t kPreferencesParentKey[] = L"Software\\TenPandaBNM";
constexpr wchar_t kMachineSid[] = L"S-1-5-18";

constexpr std::wstring_view kAppProcessNames[] = {L"7ZLAF-Studio.exe", L"7zlaf-cli.exe"};

// ---------------------------------------------------------------------------------------------
// Strings
// ---------------------------------------------------------------------------------------------

bool iequals(std::wstring_view a, std::wstring_view b) {
    return CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(), static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}

bool istarts_with(std::wstring_view s, std::wstring_view prefix) {
    return s.size() >= prefix.size() && iequals(s.substr(0, prefix.size()), prefix);
}

bool icontains(std::wstring_view haystack, std::wstring_view needle) {
    return upper(haystack).find(upper(needle)) != std::wstring::npos;
}

std::string to_utf8(std::wstring_view w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring win32_message(DWORD code) {
    wchar_t* buf = nullptr;
    const DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                                   nullptr, code, 0, reinterpret_cast<LPWSTR>(&buf), 0, nullptr);
    std::wstring text = n ? std::wstring(buf, n) : std::wstring();
    if (buf) LocalFree(buf);
    while (!text.empty() && (std::iswspace(text.back()) || text.back() == L'.')) text.pop_back();
    return text.empty() ? std::format(L"error {}", code) : std::format(L"{} ({})", text, code);
}

std::wstring quote_arg(std::wstring_view arg) {
    if (!arg.empty() && arg.find_first_of(L" \t\"") == std::wstring_view::npos) return std::wstring(arg);
    std::wstring out = L"\"";
    size_t slashes = 0;
    for (wchar_t c : arg) {
        if (c == L'\\') {
            ++slashes;
            continue;
        }
        out.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        slashes = 0;
        out += c;
    }
    out.append(slashes * 2, L'\\');
    out += L'"';
    return out;
}

// ---------------------------------------------------------------------------------------------
// Logging: concise console output, full detail in %TEMP%\7zlaf-uninstall.log.
// ---------------------------------------------------------------------------------------------

void console_write(std::wstring_view text) {
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!out || out == INVALID_HANDLE_VALUE) return;
    DWORD mode = 0;
    DWORD written = 0;
    if (GetConsoleMode(out, &mode)) {
        WriteConsoleW(out, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
    } else {
        const std::string bytes = to_utf8(text);
        WriteFile(out, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr);
    }
}

class Log {
public:
    ~Log() { close(); }

    // Each run starts a fresh UTF-8 file.
    void open(const fs::path& path) {
        path_ = path;
        file_ = _wfsopen(path.c_str(), L"wb", _SH_DENYNO);
        if (file_) std::fwrite("\xEF\xBB\xBF", 1, 3, file_);
    }
    void close() {
        if (file_) std::fclose(file_);
        file_ = nullptr;
    }
    const fs::path& path() const { return path_; }

    void info(std::wstring_view msg) { emit(L"INFO ", msg, L""); }
    void warn(std::wstring_view msg) { emit(L"WARN ", msg, L"WARNING: "); }
    void error(std::wstring_view msg) {
        ++errors_;
        emit(L"ERROR", msg, L"ERROR: ");
    }
    // Written to the log file only.
    void detail(std::wstring_view msg) { file_line(L"     ", msg); }

    int errors() const { return errors_; }

private:
    void emit(std::wstring_view level, std::wstring_view msg, std::wstring_view console_prefix) {
        console_write(std::wstring(console_prefix) + std::wstring(msg) + L"\r\n");
        file_line(level, msg);
    }
    void file_line(std::wstring_view level, std::wstring_view msg) {
        if (!file_) return;
        SYSTEMTIME t{};
        GetLocalTime(&t);
        const std::wstring line = std::format(L"{:04}-{:02}-{:02} {:02}:{:02}:{:02} {} {}\r\n", t.wYear, t.wMonth, t.wDay,
                                              t.wHour, t.wMinute, t.wSecond, level, msg);
        const std::string bytes = to_utf8(line);
        std::fwrite(bytes.data(), 1, bytes.size(), file_);
        std::fflush(file_);
    }

    FILE* file_ = nullptr;
    fs::path path_;
    int errors_ = 0;
};

Log g_log;
bool g_dry_run = false;

struct Tally {
    int keys = 0;
    int values = 0;
    int files = 0;
};
Tally g_tally;

// ---------------------------------------------------------------------------------------------
// Registry (native 64-bit view unless a caller asks for WOW6432Node)
// ---------------------------------------------------------------------------------------------

class RegKey {
public:
    RegKey() = default;
    RegKey(const RegKey&) = delete;
    RegKey& operator=(const RegKey&) = delete;
    ~RegKey() {
        if (h_) RegCloseKey(h_);
    }

    LSTATUS open(HKEY root, const std::wstring& path, REGSAM access, REGSAM view = KEY_WOW64_64KEY) {
        return RegOpenKeyExW(root, path.c_str(), 0, access | view, &h_);
    }
    HKEY get() const { return h_; }

private:
    HKEY h_ = nullptr;
};

std::wstring hive_name(HKEY hive) {
    if (hive == HKEY_LOCAL_MACHINE) return L"HKLM";
    if (hive == HKEY_USERS) return L"HKU";
    if (hive == HKEY_CURRENT_USER) return L"HKCU";
    return L"HK?";
}

std::wstring reg_display(HKEY hive, const std::wstring& path, REGSAM view = KEY_WOW64_64KEY) {
    return hive_name(hive) + L"\\" + path + (view == KEY_WOW64_32KEY ? L" (32-bit view)" : L"");
}

std::wstring join_key(const std::wstring& a, std::wstring_view b) {
    if (a.empty()) return std::wstring(b);
    return a + L"\\" + std::wstring(b);
}

bool reg_key_exists(HKEY root, const std::wstring& path, REGSAM view = KEY_WOW64_64KEY) {
    RegKey key;
    return key.open(root, path, KEY_QUERY_VALUE, view) == ERROR_SUCCESS;
}

std::vector<std::wstring> reg_subkeys(HKEY root, const std::wstring& path, REGSAM view = KEY_WOW64_64KEY) {
    std::vector<std::wstring> names;
    RegKey key;
    if (key.open(root, path, KEY_ENUMERATE_SUB_KEYS | KEY_QUERY_VALUE, view) != ERROR_SUCCESS) return names;
    DWORD max_len = 0;
    RegQueryInfoKeyW(key.get(), nullptr, nullptr, nullptr, nullptr, &max_len, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
    std::wstring buf(max_len + 2, L'\0');
    for (DWORD i = 0;; ++i) {
        DWORD len = static_cast<DWORD>(buf.size());
        const LSTATUS st = RegEnumKeyExW(key.get(), i, buf.data(), &len, nullptr, nullptr, nullptr, nullptr);
        if (st == ERROR_MORE_DATA) {
            buf.resize(buf.size() * 2);
            --i;
            continue;
        }
        if (st != ERROR_SUCCESS) break;
        names.emplace_back(buf.data(), len);
    }
    return names;
}

std::vector<std::wstring> reg_value_names(HKEY key) {
    std::vector<std::wstring> names;
    DWORD max_len = 0;
    RegQueryInfoKeyW(key, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, &max_len, nullptr, nullptr, nullptr);
    std::wstring buf(max_len + 2, L'\0');
    for (DWORD i = 0;; ++i) {
        DWORD len = static_cast<DWORD>(buf.size());
        const LSTATUS st = RegEnumValueW(key, i, buf.data(), &len, nullptr, nullptr, nullptr, nullptr);
        if (st == ERROR_MORE_DATA) {
            buf.resize(buf.size() * 2);
            --i;
            continue;
        }
        if (st != ERROR_SUCCESS) break;
        names.emplace_back(buf.data(), len);
    }
    return names;
}

// REG_MULTI_SZ entries are joined with '\n'.
std::optional<std::wstring> reg_string(HKEY root, const std::wstring& path, const wchar_t* name, REGSAM view = KEY_WOW64_64KEY) {
    RegKey key;
    if (key.open(root, path, KEY_QUERY_VALUE, view) != ERROR_SUCCESS) return std::nullopt;
    DWORD type = 0;
    DWORD size = 0;
    if (RegQueryValueExW(key.get(), name, nullptr, &type, nullptr, &size) != ERROR_SUCCESS) return std::nullopt;
    if (type != REG_SZ && type != REG_EXPAND_SZ && type != REG_MULTI_SZ) return std::nullopt;
    std::wstring buf(size / sizeof(wchar_t) + 1, L'\0');
    if (RegQueryValueExW(key.get(), name, nullptr, &type, reinterpret_cast<LPBYTE>(buf.data()), &size) != ERROR_SUCCESS) {
        return std::nullopt;
    }
    buf.resize(size / sizeof(wchar_t));
    while (!buf.empty() && buf.back() == L'\0') buf.pop_back();
    if (type == REG_MULTI_SZ) {
        std::replace(buf.begin(), buf.end(), L'\0', L'\n');
    } else if (const auto nul = buf.find(L'\0'); nul != std::wstring::npos) {
        buf.resize(nul);
    }
    return buf;
}

std::optional<DWORD> reg_dword(HKEY root, const std::wstring& path, const wchar_t* name, REGSAM view = KEY_WOW64_64KEY) {
    RegKey key;
    if (key.open(root, path, KEY_QUERY_VALUE, view) != ERROR_SUCCESS) return std::nullopt;
    DWORD type = 0;
    DWORD value = 0;
    DWORD size = sizeof(value);
    if (RegQueryValueExW(key.get(), name, nullptr, &type, reinterpret_cast<LPBYTE>(&value), &size) != ERROR_SUCCESS || type != REG_DWORD) {
        return std::nullopt;
    }
    return value;
}

void delete_key_tree(HKEY root, const std::wstring& path, REGSAM view = KEY_WOW64_64KEY) {
    if (!reg_key_exists(root, path, view)) return;
    const std::wstring shown = reg_display(root, path, view);
    ++g_tally.keys;
    if (g_dry_run) {
        g_log.detail(L"[dry-run] would delete key " + shown);
        return;
    }
    const auto sep = path.rfind(L'\\');
    const std::wstring parent_path = sep == std::wstring::npos ? std::wstring() : path.substr(0, sep);
    const std::wstring leaf = sep == std::wstring::npos ? path : path.substr(sep + 1);
    RegKey parent;
    LSTATUS st = parent.open(root, parent_path, DELETE | KEY_ENUMERATE_SUB_KEYS | KEY_QUERY_VALUE | KEY_SET_VALUE, view);
    if (st == ERROR_SUCCESS) st = RegDeleteTreeW(parent.get(), leaf.c_str());
    if (st == ERROR_SUCCESS || st == ERROR_FILE_NOT_FOUND) {
        g_log.detail(L"deleted key " + shown);
    } else {
        --g_tally.keys;
        g_log.error(std::format(L"Could not delete {}: {}", shown, win32_message(static_cast<DWORD>(st))));
    }
}

// Returns true when the value existed (and was, or in dry-run would be, deleted).
bool delete_value(HKEY root, const std::wstring& path, const std::wstring& name) {
    RegKey key;
    if (key.open(root, path, KEY_QUERY_VALUE | (g_dry_run ? 0 : KEY_SET_VALUE)) != ERROR_SUCCESS) return false;
    if (RegQueryValueExW(key.get(), name.c_str(), nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) return false;
    const std::wstring shown = reg_display(root, path) + L" [" + name + L"]";
    ++g_tally.values;
    if (g_dry_run) {
        g_log.detail(L"[dry-run] would delete value " + shown);
        return true;
    }
    const LSTATUS st = RegDeleteValueW(key.get(), name.c_str());
    if (st == ERROR_SUCCESS || st == ERROR_FILE_NOT_FOUND) {
        g_log.detail(L"deleted value " + shown);
        return true;
    }
    --g_tally.values;
    g_log.error(std::format(L"Could not delete value {}: {}", shown, win32_message(static_cast<DWORD>(st))));
    return false;
}

void delete_key_if_empty(HKEY root, const std::wstring& path) {
    if (g_dry_run) return;
    DWORD subkeys = 0;
    DWORD values = 0;
    {
        RegKey key;
        if (key.open(root, path, KEY_QUERY_VALUE) != ERROR_SUCCESS) return;
        if (RegQueryInfoKeyW(key.get(), nullptr, nullptr, nullptr, &subkeys, nullptr, nullptr, &values, nullptr, nullptr, nullptr, nullptr) !=
            ERROR_SUCCESS) {
            return;
        }
    }
    if (subkeys == 0 && values == 0) delete_key_tree(root, path);
}

// ---------------------------------------------------------------------------------------------
// Process / token / shell helpers
// ---------------------------------------------------------------------------------------------

bool is_elevated() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    TOKEN_ELEVATION elevation{};
    DWORD size = 0;
    const BOOL ok = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size);
    CloseHandle(token);
    return ok && elevation.TokenIsElevated;
}

std::wstring current_user_sid() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return {};
    DWORD size = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    std::vector<BYTE> buf(size);
    std::wstring sid;
    if (GetTokenInformation(token, TokenUser, buf.data(), size, &size)) {
        LPWSTR text = nullptr;
        if (ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buf.data())->User.Sid, &text)) {
            sid = text;
            LocalFree(text);
        }
    }
    CloseHandle(token);
    return sid;
}

std::wstring current_user_name() {
    wchar_t name[256]{};
    DWORD len = 256;
    return GetUserNameW(name, &len) ? name : L"(unknown)";
}

fs::path module_path() {
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        const DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (n < buf.size()) {
            buf.resize(n);
            return buf;
        }
        buf.resize(buf.size() * 2);
    }
}

fs::path temp_dir() {
    wchar_t buf[MAX_PATH + 2]{};
    const DWORD n = GetTempPathW(MAX_PATH + 1, buf);
    return n ? fs::path(std::wstring(buf, n)) : fs::path(L".");
}

fs::path windows_installer_cache_dir() {
    wchar_t buf[MAX_PATH]{};
    GetWindowsDirectoryW(buf, MAX_PATH);
    return fs::path(buf) / L"Installer";
}

fs::path known_folder(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    fs::path result;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, &p)) && p) result = p;
    CoTaskMemFree(p);
    return result;
}

fs::path clean_dir_path(const std::wstring& text) {
    fs::path p = fs::path(text).lexically_normal();
    if (!p.has_filename() && p.has_parent_path() && p != p.root_path()) p = p.parent_path();
    return p;
}

std::wstring path_key(const fs::path& p) {
    std::wstring s = upper(fs::path(p).make_preferred().lexically_normal().wstring());
    while (s.size() > 3 && s.back() == L'\\') s.pop_back();
    return s;
}

bool is_under(const fs::path& p, const fs::path& dir) {
    const std::wstring a = path_key(p);
    const std::wstring b = path_key(dir);
    return a == b || (a.size() > b.size() && a.starts_with(b) && a[b.size()] == L'\\');
}

std::optional<fs::path> shortcut_target(const fs::path& lnk) {
    IShellLinkW* link = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link)))) return std::nullopt;
    std::optional<fs::path> target;
    IPersistFile* file = nullptr;
    if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&file)))) {
        if (SUCCEEDED(file->Load(lnk.c_str(), STGM_READ))) {
            wchar_t buf[MAX_PATH * 2]{};
            if (link->GetPath(buf, MAX_PATH * 2, nullptr, SLGP_RAWPATH) == S_OK && buf[0]) target = fs::path(buf);
            else target = fs::path();
        }
        file->Release();
    }
    link->Release();
    return target;
}

struct RunningApp {
    DWORD pid = 0;
    std::wstring name;
};

std::vector<RunningApp> find_running_apps() {
    std::vector<RunningApp> found;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return found;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL ok = Process32FirstW(snap, &entry); ok; ok = Process32NextW(snap, &entry)) {
        for (auto name : kAppProcessNames) {
            if (iequals(entry.szExeFile, name) && entry.th32ProcessID != GetCurrentProcessId()) {
                found.push_back({entry.th32ProcessID, entry.szExeFile});
            }
        }
    }
    CloseHandle(snap);
    return found;
}

std::optional<DWORD> run_and_wait(const fs::path& exe, const std::wstring& args, DWORD timeout_ms) {
    std::wstring cmd = quote_arg(exe.wstring()) + L" " + args;
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        g_log.warn(std::format(L"Could not start {}: {}", exe.wstring(), win32_message(GetLastError())));
        return std::nullopt;
    }
    CloseHandle(pi.hThread);
    std::optional<DWORD> code;
    if (WaitForSingleObject(pi.hProcess, timeout_ms) == WAIT_OBJECT_0) {
        DWORD exit_code = 0;
        if (GetExitCodeProcess(pi.hProcess, &exit_code)) code = exit_code;
    } else {
        g_log.warn(std::format(L"{} did not finish within {} minutes; continuing.", exe.filename().wstring(), timeout_ms / 60000));
    }
    CloseHandle(pi.hProcess);
    return code;
}

// ---------------------------------------------------------------------------------------------
// Console interaction
// ---------------------------------------------------------------------------------------------

bool stdin_is_console() {
    DWORD mode = 0;
    return GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &mode) != 0;
}

std::optional<std::wstring> read_console_line() {
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    if (!in || in == INVALID_HANDLE_VALUE) return std::nullopt;
    wchar_t buf[128]{};
    DWORD read = 0;
    SetLastError(ERROR_SUCCESS);
    if (!ReadConsoleW(in, buf, 127, &read, nullptr)) return std::nullopt;
    if (read == 0 || GetLastError() == ERROR_OPERATION_ABORTED || buf[0] == L'\x1a') return std::nullopt;
    std::wstring line(buf, read);
    while (!line.empty() && std::iswspace(line.back())) line.pop_back();
    return line;
}

bool ask_yes_no(std::wstring_view question) {
    console_write(std::wstring(question) + L" [y/N] ");
    const auto answer = read_console_line();
    return answer && !answer->empty() && ((*answer)[0] == L'y' || (*answer)[0] == L'Y');
}

void pause_if_own_console() {
    DWORD pids[4]{};
    if (GetConsoleProcessList(pids, 4) == 1 && stdin_is_console()) {
        console_write(L"\r\nPress Enter to close this window...");
        (void)read_console_line();
    }
}

// ---------------------------------------------------------------------------------------------
// Scope: which user hives / UserData SIDs we touch.
// ---------------------------------------------------------------------------------------------

struct Scope {
    std::wstring current_sid;
    bool all_users = false;

    bool includes(std::wstring_view sid) const {
        return all_users || iequals(sid, current_sid) || iequals(sid, kMachineSid);
    }
};

std::vector<std::wstring> loaded_user_sids(const Scope& scope) {
    std::vector<std::wstring> sids;
    for (auto& name : reg_subkeys(HKEY_USERS, L"")) {
        if (name.ends_with(L"_Classes") || iequals(name, L".DEFAULT") || !scope.includes(name)) continue;
        sids.push_back(name);
    }
    return sids;
}

struct InstallerRoot {
    HKEY hive;
    std::wstring base;  // contains Products / Features / UpgradeCodes
};

std::vector<InstallerRoot> installer_roots(const Scope& scope) {
    std::vector<InstallerRoot> roots;
    for (auto& sid : loaded_user_sids(scope)) roots.push_back({HKEY_USERS, join_key(sid, kUserInstallerKey)});
    roots.push_back({HKEY_LOCAL_MACHINE, kMachineInstallerKey});
    for (auto& sid : reg_subkeys(HKEY_LOCAL_MACHINE, kManagedKey)) {
        if (scope.includes(sid)) roots.push_back({HKEY_LOCAL_MACHINE, join_key(join_key(kManagedKey, sid), L"Installer")});
    }
    return roots;
}

std::vector<std::wstring> userdata_sids(const Scope& scope) {
    std::vector<std::wstring> sids;
    for (auto& sid : reg_subkeys(HKEY_LOCAL_MACHINE, kUserDataKey)) {
        if (scope.includes(sid)) sids.push_back(sid);
    }
    return sids;
}

struct ArpRoot {
    HKEY hive;
    std::wstring base;
    REGSAM view;
};

std::vector<ArpRoot> arp_roots(const Scope& scope) {
    std::vector<ArpRoot> roots;
    for (auto& sid : loaded_user_sids(scope)) roots.push_back({HKEY_USERS, join_key(sid, kUninstallKey), KEY_WOW64_64KEY});
    roots.push_back({HKEY_LOCAL_MACHINE, kUninstallKey, KEY_WOW64_64KEY});
    roots.push_back({HKEY_LOCAL_MACHINE, kUninstallKey, KEY_WOW64_32KEY});
    return roots;
}

// ---------------------------------------------------------------------------------------------
// Discovery
// ---------------------------------------------------------------------------------------------

struct Product {
    std::wstring code;  // canonical {GUID}
    std::wstring packed;
    std::wstring name;
    std::wstring version;
    std::wstring local_package;
    std::set<std::wstring> sources;
};

using ProductMap = std::map<std::wstring, Product>;

Product& note_product(ProductMap& products, const std::wstring& code, const std::wstring& source) {
    auto& p = products[code];
    if (p.code.empty()) {
        p.code = code;
        p.packed = pack_guid(code);
    }
    p.sources.insert(source);
    return p;
}

bool is_our_product(std::wstring_view name, std::wstring_view publisher) {
    return istarts_with(name, kProductNamePrefix) && iequals(publisher, kManufacturer);
}

std::wstring msi_product_info(const wchar_t* code, const wchar_t* sid, MSIINSTALLCONTEXT ctx, const wchar_t* prop) {
    const wchar_t* user = ctx == MSIINSTALLCONTEXT_MACHINE || !sid || !*sid ? nullptr : sid;
    DWORD cch = 0;
    UINT r = MsiGetProductInfoExW(code, user, ctx, prop, nullptr, &cch);
    if (r != ERROR_SUCCESS && r != ERROR_MORE_DATA) return {};
    std::wstring value(cch + 1, L'\0');
    ++cch;
    r = MsiGetProductInfoExW(code, user, ctx, prop, value.data(), &cch);
    if (r != ERROR_SUCCESS) return {};
    value.resize(cch);
    return value;
}

void discover_via_msi_api(const Scope& scope, ProductMap& products) {
    for (DWORD i = 0;; ++i) {
        wchar_t code[39]{};
        if (MsiEnumRelatedProductsW(kMsiUpgradeCode, 0, i, code) != ERROR_SUCCESS) break;
        note_product(products, upper(code), L"Windows Installer API (UpgradeCode)");
    }

    std::wstring sid(256, L'\0');
    for (DWORD i = 0;; ++i) {
        wchar_t code[39]{};
        MSIINSTALLCONTEXT ctx = MSIINSTALLCONTEXT_NONE;
        DWORD cch = static_cast<DWORD>(sid.size());
        const UINT r = MsiEnumProductsExW(nullptr, scope.all_users ? L"s-1-1-0" : nullptr, MSIINSTALLCONTEXT_ALL, i, code, &ctx,
                                          sid.data(), &cch);
        if (r == ERROR_MORE_DATA) {
            sid.resize(cch + 1);
            --i;
            continue;
        }
        if (r == ERROR_NO_MORE_ITEMS) break;
        if (r != ERROR_SUCCESS) {
            g_log.warn(L"Windows Installer product enumeration stopped early: " + win32_message(r));
            break;
        }
        const wchar_t* user = sid.c_str();
        std::wstring name = msi_product_info(code, user, ctx, INSTALLPROPERTY_PRODUCTNAME);
        if (name.empty()) name = msi_product_info(code, user, ctx, INSTALLPROPERTY_INSTALLEDPRODUCTNAME);
        const std::wstring publisher = msi_product_info(code, user, ctx, INSTALLPROPERTY_PUBLISHER);
        if (!is_our_product(name, publisher)) continue;
        auto& p = note_product(products, upper(code), L"Windows Installer API (name + publisher)");
        p.name = name;
        if (p.version.empty()) p.version = msi_product_info(code, user, ctx, INSTALLPROPERTY_VERSIONSTRING);
    }
}

void discover_via_registry(const Scope& scope, ProductMap& products) {
    const std::wstring uc_packed = pack_guid(kMsiUpgradeCode);
    for (auto& root : installer_roots(scope)) {
        const std::wstring uc_path = join_key(root.base, L"UpgradeCodes\\" + uc_packed);
        RegKey uc;
        if (uc.open(root.hive, uc_path, KEY_QUERY_VALUE) == ERROR_SUCCESS) {
            for (auto& value : reg_value_names(uc.get())) {
                if (auto code = unpack_guid(value)) note_product(products, *code, reg_display(root.hive, uc_path));
            }
        }
        const std::wstring products_path = join_key(root.base, L"Products");
        for (auto& packed : reg_subkeys(root.hive, products_path)) {
            const auto code = unpack_guid(packed);
            if (!code) continue;
            const auto name = reg_string(root.hive, join_key(products_path, packed), L"ProductName");
            if (!name || !istarts_with(*name, kProductNamePrefix)) continue;
            auto& p = note_product(products, *code, reg_display(root.hive, products_path));
            if (p.name.empty()) p.name = *name;
        }
    }

    for (auto& sid : userdata_sids(scope)) {
        const std::wstring products_path = join_key(join_key(kUserDataKey, sid), L"Products");
        for (auto& packed : reg_subkeys(HKEY_LOCAL_MACHINE, products_path)) {
            const auto code = unpack_guid(packed);
            if (!code) continue;
            const std::wstring props = join_key(join_key(products_path, packed), L"InstallProperties");
            const auto name = reg_string(HKEY_LOCAL_MACHINE, props, L"DisplayName");
            const auto publisher = reg_string(HKEY_LOCAL_MACHINE, props, L"Publisher");
            if (!name || !publisher || !is_our_product(*name, *publisher)) continue;
            auto& p = note_product(products, *code, reg_display(HKEY_LOCAL_MACHINE, products_path));
            if (p.name.empty()) p.name = *name;
            if (p.version.empty()) p.version = reg_string(HKEY_LOCAL_MACHINE, props, L"DisplayVersion").value_or(L"");
            if (p.local_package.empty()) p.local_package = reg_string(HKEY_LOCAL_MACHINE, props, L"LocalPackage").value_or(L"");
        }
    }

    for (auto& root : arp_roots(scope)) {
        for (auto& sub : reg_subkeys(root.hive, root.base, root.view)) {
            const auto code = canonical_guid(sub);
            if (!code) continue;
            const std::wstring path = join_key(root.base, sub);
            if (reg_dword(root.hive, path, L"WindowsInstaller", root.view).value_or(0) != 1) continue;
            const auto name = reg_string(root.hive, path, L"DisplayName", root.view);
            const auto publisher = reg_string(root.hive, path, L"Publisher", root.view);
            if (!name || !publisher || !is_our_product(*name, *publisher)) continue;
            auto& p = note_product(products, *code, reg_display(root.hive, root.base, root.view));
            if (p.name.empty()) p.name = *name;
        }
    }
}

struct Bundle {
    std::wstring id;
    std::wstring name;
    std::wstring cache_path;
    std::vector<ArpRoot> arp_keys;  // base = full key path
};

std::vector<Bundle> discover_bundles(const Scope& scope) {
    std::map<std::wstring, Bundle> bundles;
    for (auto& root : arp_roots(scope)) {
        for (auto& sub : reg_subkeys(root.hive, root.base, root.view)) {
            const std::wstring path = join_key(root.base, sub);
            const auto codes = reg_string(root.hive, path, L"BundleUpgradeCode", root.view);
            if (!codes || !icontains(*codes, kBundleUpgradeCode)) continue;
            auto& b = bundles[upper(sub)];
            b.id = sub;
            if (b.name.empty()) b.name = reg_string(root.hive, path, L"DisplayName", root.view).value_or(L"");
            if (b.cache_path.empty()) b.cache_path = reg_string(root.hive, path, L"BundleCachePath", root.view).value_or(L"");
            b.arp_keys.push_back({root.hive, path, root.view});
        }
    }
    std::vector<Bundle> out;
    for (auto& [_, b] : bundles) out.push_back(std::move(b));
    return out;
}

std::vector<fs::path> candidate_install_dirs(const Scope& scope) {
    std::vector<fs::path> dirs;
    auto add = [&](const fs::path& p) {
        if (p.empty()) return;
        for (auto& d : dirs) {
            if (path_key(d) == path_key(p)) return;
        }
        dirs.push_back(p);
    };
    if (auto programs = known_folder(FOLDERID_UserProgramFiles); !programs.empty()) add(programs / kProductNamePrefix);
    for (auto& sid : loaded_user_sids(scope)) {
        if (auto dir = reg_string(HKEY_USERS, join_key(sid, kPreferencesKey), L"InstallDirectory"); dir && !dir->empty()) {
            add(clean_dir_path(*dir));
        }
    }
    return dirs;
}

struct Shortcut {
    fs::path lnk;
    fs::path folder_to_prune;  // empty for Desktop
};

std::vector<Shortcut> leftover_shortcuts(const std::vector<fs::path>& install_dirs) {
    std::vector<Shortcut> found;
    const std::wstring lnk_name = std::wstring(kProductNamePrefix) + L".lnk";
    const fs::path start_dir = known_folder(FOLDERID_Programs) / kProductNamePrefix;
    const fs::path desktop = known_folder(FOLDERID_Desktop);
    std::error_code ec;
    for (const Shortcut& cand : {Shortcut{start_dir / lnk_name, start_dir}, Shortcut{desktop / lnk_name, {}}}) {
        if (!fs::is_regular_file(cand.lnk, ec)) continue;
        // Keep shortcuts that point at a live 7ZLAF-Studio.exe outside the install folders (e.g. a portable copy).
        const auto target = shortcut_target(cand.lnk);
        bool ours = !target || target->empty() || !fs::exists(*target, ec);
        for (auto& dir : install_dirs) ours = ours || (target && is_under(*target, dir));
        if (ours) found.push_back(cand);
        else g_log.detail(L"keeping shortcut " + cand.lnk.wstring() + L" (target " + target->wstring() + L" still exists)");
    }
    if (fs::is_directory(start_dir, ec) && std::none_of(found.begin(), found.end(), [&](auto& s) { return !s.folder_to_prune.empty(); })) {
        found.push_back({{}, start_dir});
    }
    return found;
}

// ---------------------------------------------------------------------------------------------
// Removal steps
// ---------------------------------------------------------------------------------------------

struct CloseEnumState {
    std::set<DWORD> pids;
    int posted = 0;
};

BOOL CALLBACK enum_windows_close_proc(HWND hwnd, LPARAM lparam) {
    auto* state = reinterpret_cast<CloseEnumState*>(lparam);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != 0 && state->pids.contains(pid)) {
        if (PostMessageW(hwnd, WM_CLOSE, 0, 0) != 0) ++state->posted;
    }
    return TRUE;
}

std::optional<int> close_running_apps(const std::vector<RunningApp>& apps, bool auto_yes) {
    if (apps.empty()) return std::nullopt;
    if (g_dry_run) {
        for (const auto& app : apps) {
            g_log.detail(std::format(L"[dry-run] would ask {} (PID {}) to close gracefully", app.name, app.pid));
        }
        return std::nullopt;
    }

    CloseEnumState state;
    for (const auto& app : apps) state.pids.insert(app.pid);
    EnumWindows(enum_windows_close_proc, reinterpret_cast<LPARAM>(&state));
    if (state.posted > 0) {
        g_log.info(L"  Sent close request to running 7ZLAF Studio window(s); waiting for exit...");
        const ULONGLONG deadline = GetTickCount64() + 3000;
        while (GetTickCount64() < deadline) {
            if (find_running_apps().empty()) break;
            Sleep(100);
        }
    }

    auto remaining = find_running_apps();
    if (state.posted > 0 && remaining.empty()) {
        g_log.info(L"  Closed running 7ZLAF Studio window(s).");
        return std::nullopt;
    }

    while (!remaining.empty()) {
        if (!stdin_is_console() || auto_yes) {
            for (const auto& app : remaining) {
                g_log.error(std::format(L"Cannot continue while {} (PID {}) is running. Close it and run this tool again.", app.name, app.pid));
            }
            return kExitFailure;
        }
        g_log.warn(L"The following 7ZLAF Studio process(es) are still running:");
        for (const auto& app : remaining) {
            g_log.warn(std::format(L"  {} (PID {})", app.name, app.pid));
        }
        console_write(L"Close them and press Enter to re-check (or 'q' + Enter to cancel): ");
        const auto line = read_console_line();
        if (!line) {
            g_log.info(L"Cancelled; nothing was changed.");
            return kExitOk;
        }
        std::wstring trimmed = *line;
        while (!trimmed.empty() && std::iswspace(trimmed.front())) trimmed.erase(trimmed.begin());
        if (!trimmed.empty() && (trimmed[0] == L'q' || trimmed[0] == L'Q')) {
            g_log.info(L"Cancelled; nothing was changed.");
            return kExitOk;
        }
        remaining = find_running_apps();
    }
    return std::nullopt;
}

bool is_success_exit(DWORD code) {
    return code == static_cast<DWORD>(ERROR_SUCCESS) || code == static_cast<DWORD>(ERROR_SUCCESS_REBOOT_REQUIRED) ||
           code == static_cast<DWORD>(ERROR_SUCCESS_REBOOT_INITIATED);
}

void remove_bundle(const Scope& scope, const Bundle& b) {
    std::error_code ec;
    const fs::path cache(b.cache_path);
    if (!b.cache_path.empty() && fs::is_regular_file(cache, ec)) {
        if (g_dry_run) {
            g_log.detail(L"[dry-run] would run " + cache.wstring() + L" /uninstall /quiet /norestart");
        } else {
            const fs::path log = temp_dir() / kBundleLogFileName;
            const auto code = run_and_wait(cache, L"/uninstall /quiet /norestart /log " + quote_arg(log.wstring()), 15 * 60 * 1000);
            if (code && is_success_exit(*code)) {
                g_log.info(L"  Setup.exe bundle uninstalled (" + b.id + L")");
            } else if (code) {
                g_log.warn(std::format(L"Setup.exe bundle uninstall returned {}; removing its registration anyway. See {}", win32_message(*code),
                                       log.wstring()));
            }
        }
    }
    for (auto& key : b.arp_keys) delete_key_tree(key.hive, key.base, key.view);
    for (auto& sid : loaded_user_sids(scope)) delete_key_tree(HKEY_USERS, join_key(join_key(sid, kUserDependenciesKey), b.id));
    delete_key_tree(HKEY_LOCAL_MACHINE, join_key(kMachineDependenciesKey, b.id));

    // %LOCALAPPDATA%\Package Cache\{bundle-id}\*.exe
    const fs::path cache_dir = cache.parent_path();
    if (!b.cache_path.empty() && iequals(cache_dir.filename().wstring(), b.id) && iequals(cache_dir.parent_path().filename().wstring(), L"Package Cache") &&
        fs::exists(cache_dir, ec)) {
        ++g_tally.files;
        if (g_dry_run) {
            g_log.detail(L"[dry-run] would delete folder " + cache_dir.wstring());
        } else if (fs::remove_all(cache_dir, ec); ec) {
            g_log.warn(L"Could not delete " + cache_dir.wstring() + L": " + win32_message(static_cast<DWORD>(ec.value())));
        } else {
            g_log.detail(L"deleted folder " + cache_dir.wstring());
        }
    }
}

struct UninstallResult {
    bool reboot = false;
    bool skip_scrub = false;
};

UninstallResult msi_uninstall(const Product& p) {
    UninstallResult result;
    if (g_dry_run) {
        g_log.detail(L"[dry-run] would run Windows Installer uninstall for " + p.code);
        return result;
    }
    const UINT r = MsiConfigureProductExW(p.code.c_str(), INSTALLLEVEL_DEFAULT, INSTALLSTATE_ABSENT,
                                          L"REBOOT=ReallySuppress MSIRESTARTMANAGERCONTROL=Disable");
    switch (r) {
    case ERROR_SUCCESS:
        g_log.info(L"  Uninstalled " + p.code);
        break;
    case ERROR_SUCCESS_REBOOT_REQUIRED:
    case ERROR_SUCCESS_REBOOT_INITIATED:
        g_log.info(L"  Uninstalled " + p.code + L" (restart required to finish removing files)");
        result.reboot = true;
        break;
    case ERROR_UNKNOWN_PRODUCT:
        g_log.info(L"  " + p.code + L" is not registered with Windows Installer for this account; removing leftover registration");
        break;
    case ERROR_INSTALL_ALREADY_RUNNING:
        g_log.error(L"Another installation is in progress. Let it finish, then run this tool again.");
        result.skip_scrub = true;
        break;
    default:
        g_log.warn(std::format(L"Windows Installer could not uninstall {}: {}. Removing its leftover registration instead.", p.code,
                               win32_message(r)));
        break;
    }
    return result;
}

void remove_cached_package(const std::wstring& local_package) {
    if (local_package.empty()) return;
    const fs::path pkg(local_package);
    std::error_code ec;
    if (!is_under(pkg, windows_installer_cache_dir()) || !iequals(pkg.extension().wstring(), L".msi") || !fs::exists(pkg, ec)) return;
    ++g_tally.files;
    if (g_dry_run) {
        g_log.detail(L"[dry-run] would delete cached package " + pkg.wstring());
    } else if (DeleteFileW(pkg.c_str())) {
        g_log.detail(L"deleted cached package " + pkg.wstring());
    } else {
        --g_tally.files;
        g_log.warn(L"Could not delete cached package " + pkg.wstring() + L": " + win32_message(GetLastError()));
    }
}

void scrub_product(const Scope& scope, const Product& p) {
    for (auto& root : installer_roots(scope)) {
        delete_key_tree(root.hive, join_key(root.base, L"Products\\" + p.packed));
        delete_key_tree(root.hive, join_key(root.base, L"Features\\" + p.packed));
        const std::wstring upgrade_codes = join_key(root.base, L"UpgradeCodes");
        for (auto& uc : reg_subkeys(root.hive, upgrade_codes)) {
            const std::wstring path = join_key(upgrade_codes, uc);
            if (delete_value(root.hive, path, p.packed)) delete_key_if_empty(root.hive, path);
        }
    }
    std::set<std::wstring> packages;
    if (!p.local_package.empty()) packages.insert(upper(p.local_package));
    for (auto& sid : userdata_sids(scope)) {
        const std::wstring product_path = join_key(kUserDataKey, sid + L"\\Products\\" + p.packed);
        if (auto pkg = reg_string(HKEY_LOCAL_MACHINE, join_key(product_path, L"InstallProperties"), L"LocalPackage"); pkg && !pkg->empty()) {
            packages.insert(upper(*pkg));
        }
        delete_key_tree(HKEY_LOCAL_MACHINE, product_path);
    }
    for (auto& pkg : packages) remove_cached_package(pkg);
    for (auto& root : arp_roots(scope)) delete_key_tree(root.hive, join_key(root.base, p.code), root.view);
    for (auto& sid : loaded_user_sids(scope)) delete_key_tree(HKEY_USERS, join_key(join_key(sid, kUserDependenciesKey), p.code));
    delete_key_tree(HKEY_LOCAL_MACHINE, join_key(kMachineDependenciesKey, p.code));
}

// One pass over every UserData\<SID>\Components key; values are named by packed ProductCode.
void scrub_component_refs(const Scope& scope, const ProductMap& products) {
    for (auto& sid : userdata_sids(scope)) {
        const std::wstring components = join_key(join_key(kUserDataKey, sid), L"Components");
        for (auto& comp : reg_subkeys(HKEY_LOCAL_MACHINE, components)) {
            const std::wstring path = join_key(components, comp);
            bool removed = false;
            for (auto& [_, p] : products) removed = delete_value(HKEY_LOCAL_MACHINE, path, p.packed) || removed;
            if (removed) delete_key_if_empty(HKEY_LOCAL_MACHINE, path);
        }
    }
}

void scrub_upgrade_code(const Scope& scope) {
    const std::wstring uc_packed = pack_guid(kMsiUpgradeCode);
    for (auto& root : installer_roots(scope)) delete_key_tree(root.hive, join_key(root.base, L"UpgradeCodes\\" + uc_packed));
}

void prune_empty_dirs(const fs::path& root, const fs::path& skip_under = {}) {
    std::error_code ec;
    if (!fs::is_directory(root, ec)) return;
    std::vector<fs::path> dirs;
    for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (it->is_directory(ec) && !it->is_symlink(ec)) dirs.push_back(it->path());
    }
    std::sort(dirs.begin(), dirs.end(), [](auto& a, auto& b) { return a.native().size() > b.native().size(); });
    dirs.push_back(root);
    for (auto& d : dirs) {
        if (!skip_under.empty() && is_under(skip_under, d)) continue;
        if (!fs::is_empty(d, ec)) continue;
        ++g_tally.files;
        if (g_dry_run) g_log.detail(L"[dry-run] would remove empty folder " + d.wstring());
        else if (fs::remove(d, ec)) g_log.detail(L"removed empty folder " + d.wstring());
        else --g_tally.files;
    }
}

void purge_dir_except_self(const fs::path& dir, const fs::path& self) {
    std::error_code ec;
    const std::wstring self_key = path_key(self);
    for (auto it = fs::directory_iterator(dir, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::directory_iterator(); it.increment(ec)) {
        const fs::path entry = it->path();
        if (path_key(entry) == self_key) continue;
        if (it->is_directory(ec) && !it->is_symlink(ec) && is_under(self, entry)) {
            purge_dir_except_self(entry, self);
            continue;
        }
        ++g_tally.files;
        if (g_dry_run) {
            g_log.detail(L"[dry-run] would delete " + entry.wstring());
            continue;
        }
        if (it->is_directory(ec) && !it->is_symlink(ec)) {
            fs::remove_all(entry, ec);
        } else {
            fs::remove(entry, ec);
        }
        if (ec) {
            --g_tally.files;
            g_log.warn(L"Could not delete " + entry.wstring() + L": " + win32_message(static_cast<DWORD>(ec.value())));
        } else {
            g_log.detail(L"deleted " + entry.wstring());
        }
    }
}

bool safe_to_purge(const fs::path& dir) {
    const fs::path clean = clean_dir_path(dir.wstring());
    return clean.has_filename() && clean != clean.root_path() && icontains(clean.filename().wstring(), L"7ZLAF");
}

void clean_install_dir(const fs::path& dir, bool purge, const fs::path& self) {
    std::error_code ec;
    if (!fs::exists(dir, ec)) return;
    const bool self_inside = is_under(self, dir);
    if (purge && safe_to_purge(dir)) {
        if (self_inside) {
            purge_dir_except_self(dir, self);
        } else {
            ++g_tally.files;
            if (g_dry_run) {
                g_log.detail(L"[dry-run] would delete folder " + dir.wstring());
                return;
            }
            fs::remove_all(dir, ec);
            if (!ec) {
                g_log.info(L"  Deleted " + dir.wstring());
                return;
            }
            --g_tally.files;
            g_log.warn(L"Could not fully delete " + dir.wstring() + L": " + win32_message(static_cast<DWORD>(ec.value())));
        }
    } else if (purge) {
        g_log.warn(L"Not deleting " + dir.wstring() + L" recursively because its name does not contain \"7ZLAF\"; removing empty folders only.");
    }
    prune_empty_dirs(dir, self_inside ? self : fs::path{});
    if (fs::exists(dir, ec)) {
        if (!g_dry_run) {
            const std::wstring self_key = path_key(self);
            size_t remaining_other = 0;
            for (auto it = fs::recursive_directory_iterator(dir, fs::directory_options::skip_permission_denied, ec);
                 !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
                if (!it->is_directory(ec) && (!self_inside || path_key(it->path()) != self_key)) ++remaining_other;
            }
            if (remaining_other > 0) {
                g_log.info(std::format(L"  Kept {} leftover file(s) in {}{}", remaining_other, dir.wstring(),
                                       purge ? L"" : L" (use --purge to delete them)"));
            }
        }
        if (self_inside) {
            g_log.info(L"  Kept " + self.wstring() +
                       L" (and its folder) because it was started from inside the install directory; run it from outside the install folder "
                       L"(e.g. Downloads) if you want --purge to delete the folder itself.");
        }
    }
}

void remove_shortcuts(const std::vector<Shortcut>& shortcuts) {
    std::error_code ec;
    for (auto& s : shortcuts) {
        if (!s.lnk.empty() && fs::exists(s.lnk, ec)) {
            ++g_tally.files;
            if (g_dry_run) g_log.detail(L"[dry-run] would delete shortcut " + s.lnk.wstring());
            else if (fs::remove(s.lnk, ec)) g_log.detail(L"deleted shortcut " + s.lnk.wstring());
            else {
                --g_tally.files;
                g_log.warn(L"Could not delete shortcut " + s.lnk.wstring());
            }
        }
        if (!s.folder_to_prune.empty()) prune_empty_dirs(s.folder_to_prune);
    }
}

void purge_preferences(const Scope& scope) {
    for (auto& sid : loaded_user_sids(scope)) {
        delete_key_tree(HKEY_USERS, join_key(sid, kPreferencesKey));
        delete_key_if_empty(HKEY_USERS, join_key(sid, kPreferencesParentKey));
    }
}

// ---------------------------------------------------------------------------------------------
// Command line
// ---------------------------------------------------------------------------------------------

struct Options {
    bool dry_run = false;
    bool yes = false;
    bool purge = false;
    bool all_users = false;
    bool help = false;
    bool version = false;
};

constexpr wchar_t kUsage[] =
    L"Usage: 7ZLAF-Studio-Uninstall.exe [options]\r\n"
    L"\r\n"
    L"Removes every installed 7ZLAF Studio MSI and the Windows Installer registration it\r\n"
    L"leaves behind, so any 7ZLAF Studio MSI (including an older one) installs cleanly.\r\n"
    L"Requires administrator rights. Settings in HKCU\\Software\\TenPandaBNM\\7ZLAFStudio and\r\n"
    L"your music files are kept unless --purge is given.\r\n"
    L"\r\n"
    L"Options:\r\n"
    L"  --dry-run     Show what would be removed without changing anything.\r\n"
    L"  -y, --yes     Do not ask for confirmation (for scripts and unattended use).\r\n"
    L"  --purge       Also delete leftover files in the install folder and saved\r\n"
    L"                installer preferences.\r\n"
    L"  --all-users   Also clean 7ZLAF Studio registrations of other accounts on this PC.\r\n"
    L"  --version     Print the tool version.\r\n"
    L"  -h, --help    Show this help.\r\n"
    L"\r\n"
    L"Exit codes: 0 success, 1 failure, 2 bad arguments, 3010 success but restart required.\r\n"
    L"Log file: %TEMP%\\7zlaf-uninstall.log\r\n";

std::optional<Options> parse_args(int argc, wchar_t** argv) {
    Options o;
    for (int i = 1; i < argc; ++i) {
        const std::wstring_view a = argv[i];
        if (a == L"--dry-run") o.dry_run = true;
        else if (a == L"-y" || a == L"--yes" || a == L"/quiet" || a == L"/q") o.yes = true;
        else if (a == L"--purge") o.purge = true;
        else if (a == L"--all-users") o.all_users = true;
        else if (a == L"--version") o.version = true;
        else if (a == L"-h" || a == L"--help" || a == L"/?") o.help = true;
        else {
            console_write(L"Unknown option: " + std::wstring(a) + L"\r\n\r\n" + kUsage);
            return std::nullopt;
        }
    }
    return o;
}

// ---------------------------------------------------------------------------------------------

int run(int argc, wchar_t** argv) {
    const auto parsed = parse_args(argc, argv);
    if (!parsed) return kExitUsage;
    const Options opts = *parsed;
    if (opts.help) {
        console_write(kUsage);
        return kExitOk;
    }
    if (opts.version) {
        console_write(std::format(L"7ZLAF-Studio-Uninstall {}\r\n", kToolVersion));
        return kExitOk;
    }
    g_dry_run = opts.dry_run;

    const fs::path self = module_path();
    g_log.open(temp_dir() / kLogFileName);
    g_log.detail(L"==================================================================");
    g_log.detail(std::format(L"7ZLAF-Studio-Uninstall {} ({})", kToolVersion, self.wstring()));
    std::wstring cmdline;
    for (int i = 1; i < argc; ++i) cmdline += L" " + std::wstring(argv[i]);
    g_log.detail(L"arguments:" + (cmdline.empty() ? std::wstring(L" (none)") : cmdline));

    console_write(std::format(L"7ZLAF Studio cleanup utility {}\r\nLog: {}\r\n\r\n", kToolVersion, g_log.path().wstring()));

    if (!is_elevated()) {
        g_log.error(L"Administrator rights are required. Right-click 7ZLAF-Studio-Uninstall.exe and choose \"Run as administrator\".");
        return kExitFailure;
    }

    const Scope scope{current_user_sid(), opts.all_users};
    g_log.detail(std::format(L"user {} ({}), all-users={}, dry-run={}, purge={}", current_user_name(), scope.current_sid, opts.all_users,
                             opts.dry_run, opts.purge));
    g_log.detail(std::format(L"targets: MSI UpgradeCode {}, bundle UpgradeCode {}, products \"{}*\" published by {}", kMsiUpgradeCode,
                             kBundleUpgradeCode, kProductNamePrefix, kManufacturer));
    if (scope.current_sid.empty()) {
        g_log.error(L"Could not determine the current user's SID.");
        return kExitFailure;
    }

    const auto install_dirs = candidate_install_dirs(scope);
    SetCurrentDirectoryW(temp_dir().c_str());

    // ---- Discover -------------------------------------------------------------------------
    ProductMap products;
    discover_via_msi_api(scope, products);
    discover_via_registry(scope, products);
    const auto bundles = discover_bundles(scope);
    const auto running = find_running_apps();
    const auto shortcuts = leftover_shortcuts(install_dirs);
    std::vector<fs::path> leftover_dirs;
    std::error_code ec;
    for (auto& d : install_dirs) {
        if (fs::exists(d, ec)) leftover_dirs.push_back(d);
    }
    const std::wstring uc_packed = pack_guid(kMsiUpgradeCode);
    bool upgrade_code_key = false;
    for (auto& root : installer_roots(scope)) {
        upgrade_code_key = upgrade_code_key || reg_key_exists(root.hive, join_key(root.base, L"UpgradeCodes\\" + uc_packed));
    }
    const auto user_sids = loaded_user_sids(scope);
    const bool has_prefs = std::any_of(user_sids.begin(), user_sids.end(), [](auto& sid) {
        return reg_key_exists(HKEY_USERS, join_key(sid, kPreferencesKey));
    });

    if (products.empty() && bundles.empty()) {
        g_log.info(L"No 7ZLAF Studio Windows Installer registrations found.");
    } else {
        g_log.info(std::format(L"Found {} 7ZLAF Studio installer registration(s):", products.size() + bundles.size()));
        for (auto& [_, p] : products) {
            g_log.info(std::format(L"  MSI    {}  {}{}", p.code, p.name.empty() ? L"(name unknown)" : p.name,
                                   p.version.empty() ? L"" : L" (" + p.version + L")"));
            for (auto& s : p.sources) g_log.detail(L"         seen in " + s);
        }
        for (auto& b : bundles) g_log.info(std::format(L"  Setup  {}  {}", b.id, b.name));
    }
    if (upgrade_code_key && products.empty()) g_log.info(L"  Empty UpgradeCode registration " + std::wstring(kMsiUpgradeCode));
    for (auto& app : running) {
        g_log.info(std::format(L"  Running: {} (PID {}) {}", app.name, app.pid,
                               opts.dry_run ? L"would be asked to close gracefully" : L"will be asked to close gracefully"));
    }
    for (auto& d : leftover_dirs) g_log.info(L"  Folder: " + d.wstring());
    for (auto& s : shortcuts) {
        if (!s.lnk.empty()) g_log.info(L"  Shortcut: " + s.lnk.wstring());
    }
    if (opts.purge && has_prefs) g_log.info(L"  Saved preferences: HKCU\\" + std::wstring(kPreferencesKey));

    const bool any_shortcut_file = std::any_of(shortcuts.begin(), shortcuts.end(), [](auto& s) { return !s.lnk.empty(); });
    if (products.empty() && bundles.empty() && !upgrade_code_key && leftover_dirs.empty() && !any_shortcut_file &&
        !(opts.purge && has_prefs)) {
        console_write(L"\r\n");
        g_log.info(L"Nothing to clean up. A fresh install or downgrade of 7ZLAF Studio should succeed.");
        g_log.detail(std::format(L"exit code {}", kExitOk));
        if (!opts.yes) pause_if_own_console();
        return kExitOk;
    }

    if (!opts.dry_run && !opts.yes) {
        if (!stdin_is_console()) {
            g_log.error(L"No console to confirm on. Re-run with --yes for unattended use.");
            return kExitUsage;
        }
        console_write(L"\r\n");
        if (!ask_yes_no(L"Uninstall 7ZLAF Studio and remove the registrations listed above?")) {
            g_log.info(L"Cancelled; nothing was changed.");
            pause_if_own_console();
            return kExitOk;
        }
    }
    console_write(L"\r\n");

    // ---- Remove ---------------------------------------------------------------------------
    bool reboot = false;
    if (const auto abort_code = close_running_apps(running, opts.yes)) {
        g_log.detail(std::format(L"exit code {}", *abort_code));
        if (!opts.yes) pause_if_own_console();
        return *abort_code;
    }

    if (!bundles.empty()) g_log.info(opts.dry_run ? L"Setup.exe bundles (dry run):" : L"Removing Setup.exe bundles...");
    for (auto& b : bundles) remove_bundle(scope, b);

    if (!products.empty()) g_log.info(opts.dry_run ? L"Windows Installer products (dry run):" : L"Uninstalling Windows Installer products...");
    if (!opts.dry_run) {
        MsiSetInternalUI(INSTALLUILEVEL_NONE, nullptr);
        const fs::path msi_log = temp_dir() / kMsiLogFileName;
        MsiEnableLogW(INSTALLLOGMODE_FATALEXIT | INSTALLLOGMODE_ERROR | INSTALLLOGMODE_WARNING | INSTALLLOGMODE_USER | INSTALLLOGMODE_INFO |
                          INSTALLLOGMODE_RESOLVESOURCE | INSTALLLOGMODE_OUTOFDISKSPACE | INSTALLLOGMODE_ACTIONSTART |
                          INSTALLLOGMODE_ACTIONDATA | INSTALLLOGMODE_COMMONDATA | INSTALLLOGMODE_PROPERTYDUMP | INSTALLLOGMODE_VERBOSE,
                      msi_log.c_str(), INSTALLLOGATTRIBUTES_APPEND | INSTALLLOGATTRIBUTES_FLUSHEACHLINE);
        g_log.detail(L"Windows Installer verbose log: " + msi_log.wstring());
    }
    ProductMap to_scrub;
    for (auto& [code, p] : products) {
        const auto result = msi_uninstall(p);
        reboot = reboot || result.reboot;
        if (!result.skip_scrub) to_scrub.emplace(code, p);
    }

    const Tally before = g_tally;
    for (auto& [_, p] : to_scrub) scrub_product(scope, p);
    scrub_component_refs(scope, to_scrub);
    if (g_log.errors() == 0) scrub_upgrade_code(scope);
    if (opts.purge) purge_preferences(scope);
    g_log.info(std::format(L"{} {} registry key(s) and {} value(s).", opts.dry_run ? L"Would remove" : L"Removed", g_tally.keys - before.keys,
                           g_tally.values - before.values));

    const Tally before_files = g_tally;
    remove_shortcuts(shortcuts);
    for (auto& d : install_dirs) clean_install_dir(d, opts.purge, self);
    if (g_tally.files != before_files.files) {
        g_log.info(std::format(L"{} {} leftover file/folder item(s).", opts.dry_run ? L"Would remove" : L"Removed", g_tally.files - before_files.files));
    }

    // ---- Verify ---------------------------------------------------------------------------
    if (!opts.dry_run) {
        ProductMap residual;
        discover_via_msi_api(scope, residual);
        discover_via_registry(scope, residual);
        const auto residual_bundles = discover_bundles(scope);
        bool residual_uc = false;
        for (auto& root : installer_roots(scope)) {
            residual_uc = residual_uc || reg_key_exists(root.hive, join_key(root.base, L"UpgradeCodes\\" + uc_packed));
        }
        for (auto& [code, p] : residual) {
            g_log.error(L"Still registered: " + code + L" " + p.name);
            for (auto& s : p.sources) g_log.detail(L"         seen in " + s);
        }
        for (auto& b : residual_bundles) g_log.error(L"Still registered: Setup.exe bundle " + b.id);
        if (residual_uc) g_log.error(L"UpgradeCode " + std::wstring(kMsiUpgradeCode) + L" is still registered.");
    }

    int exit_code = kExitOk;
    console_write(L"\r\n");
    if (g_log.errors() > 0) {
        g_log.error(std::format(L"Cleanup finished with {} error(s). See {}", g_log.errors(), g_log.path().wstring()));
        exit_code = kExitFailure;
    } else if (opts.dry_run) {
        g_log.info(L"Dry run complete; nothing was changed. Details: " + g_log.path().wstring());
    } else if (reboot) {
        g_log.info(L"7ZLAF Studio was removed. Restart Windows to finish, then install the MSI you want.");
        exit_code = kExitRebootRequired;
    } else {
        g_log.info(L"7ZLAF Studio was removed. You can now install any 7ZLAF Studio MSI, including an older version.");
    }
    g_log.detail(std::format(L"exit code {}", exit_code));
    if (!opts.yes) pause_if_own_console();
    return exit_code;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const int code = run(argc, argv);
    if (SUCCEEDED(com)) CoUninitialize();
    return code;
}
