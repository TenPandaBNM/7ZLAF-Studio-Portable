#include "platform/linux_platform_bridge.hpp"
#include "logic/studio_json.hpp"
#include "logic/studio_types.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <system_error>

#if defined(__linux__) && !defined(__ANDROID__)
#include <atomic>
#include <dlfcn.h>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(ZLAF_HAS_GIO)
#include <gio/gio.h>
#endif
#endif

namespace zlaf::studio::platform {

namespace {

std::string getenv_str(const char *name) {
#ifdef _WIN32
    char *buf = nullptr;
    size_t sz = 0;
    if (_dupenv_s(&buf, &sz, name) == 0 && buf) {
        std::string out(buf);
        std::free(buf);
        return out;
    }
    return {};
#else
    const char *v = std::getenv(name);
    return v ? std::string(v) : std::string{};
#endif
}

bool path_is_usable_executable(const std::filesystem::path &p) {
    if (p.empty()) return false;
    std::error_code ec;
    if (!std::filesystem::exists(p, ec) || ec) return false;
    const auto st = std::filesystem::status(p, ec);
    if (ec) return false;
    if (!std::filesystem::is_regular_file(st) && !std::filesystem::is_symlink(st)) {
        return false;
    }
#ifndef _WIN32
    using std::filesystem::perms;
    const auto pr = st.permissions();
    const bool exec =
        (pr & perms::owner_exec) != perms::none ||
        (pr & perms::group_exec) != perms::none ||
        (pr & perms::others_exec) != perms::none;
    if (!exec) return false;
#endif
    return true;
}

std::string quote_desktop_exec(std::string_view raw) {
    std::string escaped;
    escaped.reserve(raw.size() + 4);
    for (char c : raw) {
        if (c == '"') escaped += "\\\"";
        else escaped.push_back(c);
    }
    return "\"" + escaped + "\"";
}

#if defined(__linux__) && !defined(__ANDROID__)

bool on_path(const std::string &name) {
    const std::string path = getenv_str("PATH");
    std::stringstream ss(path.empty() ? std::string("/usr/local/bin:/usr/bin:/bin") : path);
    std::string dir;
    while (std::getline(ss, dir, ':')) {
        if (dir.empty()) continue;
        if (::access((dir + "/" + name).c_str(), X_OK) == 0) return true;
    }
    return false;
}

bool desktop_is(std::string_view needle) {
    std::string desk = getenv_str("XDG_CURRENT_DESKTOP");
    std::transform(desk.begin(), desk.end(), desk.begin(), [](unsigned char c) {
        return static_cast<char>(std::toupper(c));
    });
    return desk.find(needle) != std::string::npos;
}

/*
 * EWMH: a compositing manager owns the _NET_WM_CM_S<screen> selection. libX11 is loaded at
 * runtime so the binary keeps no hard X11 link dependency. 1 = owned, 0 = unowned,
 * -1 = no X display or libX11 unavailable.
 */
int x11_compositing_manager_present() {
    const std::string display_name = trim_ascii(getenv_str("DISPLAY"));
    if (display_name.empty()) return -1;
    void *lib = ::dlopen("libX11.so.6", RTLD_LAZY | RTLD_LOCAL);
    if (!lib) return -1;
    using OpenFn = void *(*)(const char *);
    using CloseFn = int (*)(void *);
    using ScreenFn = int (*)(void *);
    using AtomFn = unsigned long (*)(void *, const char *, int);
    using OwnerFn = unsigned long (*)(void *, unsigned long);
    auto open_display = reinterpret_cast<OpenFn>(::dlsym(lib, "XOpenDisplay"));
    auto close_display = reinterpret_cast<CloseFn>(::dlsym(lib, "XCloseDisplay"));
    auto default_screen = reinterpret_cast<ScreenFn>(::dlsym(lib, "XDefaultScreen"));
    auto intern_atom = reinterpret_cast<AtomFn>(::dlsym(lib, "XInternAtom"));
    auto selection_owner = reinterpret_cast<OwnerFn>(::dlsym(lib, "XGetSelectionOwner"));
    int result = -1;
    if (open_display && close_display && default_screen && intern_atom && selection_owner) {
        if (void *dpy = open_display(display_name.c_str())) {
            const std::string atom_name = "_NET_WM_CM_S" + std::to_string(default_screen(dpy));
            const unsigned long atom = intern_atom(dpy, atom_name.c_str(), 0);
            result = (atom != 0 && selection_owner(dpy, atom) != 0) ? 1 : 0;
            close_display(dpy);
        }
    }
    ::dlclose(lib);
    return result;
}

/* Runs argv with stdout captured and stderr discarded. Returns the exit status, -1 on spawn failure. */
int run_capture(const std::vector<std::string> &args, std::string &out) {
    out.clear();
    if (args.empty()) return -1;
    std::vector<char *> argv;
    argv.reserve(args.size() + 1);
    for (const auto &a : args) argv.push_back(const_cast<char *>(a.c_str()));
    argv.push_back(nullptr);

    int fds[2];
    if (::pipe(fds) != 0) return -1;
    const pid_t pid = ::fork();
    if (pid < 0) {
        ::close(fds[0]);
        ::close(fds[1]);
        return -1;
    }
    if (pid == 0) {
        ::dup2(fds[1], STDOUT_FILENO);
        ::close(fds[0]);
        ::close(fds[1]);
        const int devnull = ::open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            ::dup2(devnull, STDERR_FILENO);
            ::close(devnull);
        }
        for (int fd = 3; fd < 1024; ++fd) {
            ::close(fd);
        }
        ::execvp(argv[0], argv.data());
        ::_exit(127);
    }
    ::close(fds[1]);
    char buf[4096];
    for (;;) {
        const ssize_t n = ::read(fds[0], buf, sizeof(buf));
        if (n > 0) {
            out.append(buf, static_cast<size_t>(n));
        } else if (n == 0 || errno != EINTR) {
            break;
        }
    }
    ::close(fds[0]);
    int status = 0;
    while (::waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) return -1;
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

std::vector<std::string> split_lines(const std::string &text) {
    std::vector<std::string> lines;
    std::stringstream ss(text);
    std::string line;
    while (std::getline(ss, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
        if (!line.empty()) lines.push_back(line);
    }
    return lines;
}

std::string globs_space_separated(std::string_view pattern) {
    std::string out(pattern);
    std::replace(out.begin(), out.end(), ';', ' ');
    return out;
}

std::string start_location(std::string_view initial_dir, std::string_view filename = {}) {
    std::string dir = trim_ascii(initial_dir);
    if (dir.empty()) dir = trim_ascii(getenv_str("HOME"));
    if (dir.empty()) return std::string(filename);
    std::error_code ec;
    const auto p = u8_to_path(dir);
    if (std::filesystem::is_regular_file(p, ec)) {
        return dir;
    }
    if (!dir.empty() && dir.back() != '/') dir.push_back('/');
    return dir + std::string(filename);
}

enum class DialogMode { Open, OpenMany, Folder, Save };

constexpr const char *kPortalHelper = "xdg-desktop-portal";

#if defined(ZLAF_HAS_GIO)

constexpr const char *kPortalBusName = "org.freedesktop.portal.Desktop";
constexpr const char *kPortalObjectPath = "/org/freedesktop/portal/desktop";

bool portal_available() {
    GError *err = nullptr;
    GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &err);
    if (!bus) {
        g_clear_error(&err);
        return false;
    }
    bool found = false;
    for (const char *method : {"NameHasOwner", "ListActivatableNames"}) {
        const bool has_owner = std::string_view(method) == "NameHasOwner";
        GVariant *reply = g_dbus_connection_call_sync(
            bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", method,
            has_owner ? g_variant_new("(s)", kPortalBusName) : nullptr,
            has_owner ? G_VARIANT_TYPE("(b)") : G_VARIANT_TYPE("(as)"), G_DBUS_CALL_FLAGS_NONE, 2000, nullptr, &err
        );
        if (!reply) {
            g_clear_error(&err);
            continue;
        }
        if (has_owner) {
            gboolean owned = FALSE;
            g_variant_get(reply, "(b)", &owned);
            found = owned;
        } else {
            GVariantIter *iter = nullptr;
            const char *name = nullptr;
            g_variant_get(reply, "(as)", &iter);
            while (!found && g_variant_iter_next(iter, "&s", &name)) {
                found = std::string_view(name) == kPortalBusName;
            }
            g_variant_iter_free(iter);
        }
        g_variant_unref(reply);
        if (found) break;
    }
    g_object_unref(bus);
    return found;
}

struct PortalResponse {
    GMainLoop *loop = nullptr;
    guint32 code = 2;
    std::vector<std::string> paths;
};

void on_portal_response(
    GDBusConnection *, const gchar *, const gchar *, const gchar *, const gchar *, GVariant *params, gpointer user
) {
    auto *resp = static_cast<PortalResponse *>(user);
    GVariant *results = nullptr;
    g_variant_get(params, "(u@a{sv})", &resp->code, &results);
    const gchar **uris = nullptr;
    if (resp->code == 0 && results && g_variant_lookup(results, "uris", "^a&s", &uris) && uris) {
        for (const gchar **u = uris; *u; ++u) {
            GFile *file = g_file_new_for_uri(*u);
            if (gchar *path = g_file_get_path(file)) {
                resp->paths.emplace_back(path);
                g_free(path);
            }
            g_object_unref(file);
        }
        g_free(uris);
    }
    if (results) g_variant_unref(results);
    g_main_loop_quit(resp->loop);
}

GVariant *portal_filters(const std::vector<FileDialogFilter> &filters) {
    GVariantBuilder all;
    g_variant_builder_init(&all, G_VARIANT_TYPE("a(sa(us))"));
    for (const auto &f : filters) {
        GVariantBuilder globs;
        g_variant_builder_init(&globs, G_VARIANT_TYPE("a(us)"));
        std::stringstream ss(globs_space_separated(f.pattern));
        std::string glob;
        while (ss >> glob) {
            g_variant_builder_add(&globs, "(us)", 0u, glob == "*.*" ? "*" : glob.c_str());
        }
        g_variant_builder_add(&all, "(sa(us))", f.label.c_str(), &globs);
    }
    return g_variant_builder_end(&all);
}

/* org.freedesktop.portal.FileChooser on a private main context; blocks until the user answers. */
std::vector<std::string> run_portal_dialog(
    DialogMode mode,
    std::string_view title,
    std::string_view initial_dir,
    std::string_view default_filename,
    const std::vector<FileDialogFilter> &filters
) {
    GError *err = nullptr;
    GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &err);
    if (!bus) {
        g_clear_error(&err);
        return {};
    }
    GMainContext *ctx = g_main_context_new();
    g_main_context_push_thread_default(ctx);

    static std::atomic<unsigned> counter{0};
    const std::string token = "zlaf" + std::to_string(::getpid()) + "_" + std::to_string(++counter);
    std::string sender = g_dbus_connection_get_unique_name(bus) + 1;
    std::replace(sender.begin(), sender.end(), '.', '_');
    std::string request_path = std::string(kPortalObjectPath) + "/request/" + sender + "/" + token;

    PortalResponse resp;
    resp.loop = g_main_loop_new(ctx, FALSE);
    auto subscribe = [&](const std::string &path) {
        return g_dbus_connection_signal_subscribe(
            bus, kPortalBusName, "org.freedesktop.portal.Request", "Response", path.c_str(), nullptr,
            G_DBUS_SIGNAL_FLAGS_NO_MATCH_RULE, on_portal_response, &resp, nullptr
        );
    };
    /* NO_MATCH_RULE skips the bus filter; add one explicitly so the broker forwards the signal. */
    const std::string match = "type='signal',sender='" + std::string(kPortalBusName) +
                              "',interface='org.freedesktop.portal.Request',member='Response'";
    GVariant *match_reply = g_dbus_connection_call_sync(
        bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "AddMatch",
        g_variant_new("(s)", match.c_str()), nullptr, G_DBUS_CALL_FLAGS_NONE, 2000, nullptr, &err
    );
    if (match_reply) g_variant_unref(match_reply);
    g_clear_error(&err);
    guint sub = subscribe(request_path);

    GVariantBuilder opts;
    g_variant_builder_init(&opts, G_VARIANT_TYPE_VARDICT);
    g_variant_builder_add(&opts, "{sv}", "handle_token", g_variant_new_string(token.c_str()));
    g_variant_builder_add(&opts, "{sv}", "modal", g_variant_new_boolean(TRUE));
    if (mode == DialogMode::OpenMany) {
        g_variant_builder_add(&opts, "{sv}", "multiple", g_variant_new_boolean(TRUE));
    }
    if (mode == DialogMode::Folder) {
        g_variant_builder_add(&opts, "{sv}", "directory", g_variant_new_boolean(TRUE));
    } else if (!filters.empty()) {
        g_variant_builder_add(&opts, "{sv}", "filters", portal_filters(filters));
    }
    std::string folder = trim_ascii(initial_dir);
    std::error_code ec;
    if (!folder.empty() && std::filesystem::is_regular_file(u8_to_path(folder), ec)) {
        folder = path_to_u8(u8_to_path(folder).parent_path());
    }
    if (!folder.empty() && std::filesystem::is_directory(u8_to_path(folder), ec)) {
        g_variant_builder_add(&opts, "{sv}", "current_folder", g_variant_new_bytestring(folder.c_str()));
    }
    if (mode == DialogMode::Save && !default_filename.empty()) {
        g_variant_builder_add(
            &opts, "{sv}", "current_name", g_variant_new_string(std::string(default_filename).c_str())
        );
    }

    const std::string title_s(title);
    GVariant *reply = g_dbus_connection_call_sync(
        bus, kPortalBusName, kPortalObjectPath, "org.freedesktop.portal.FileChooser",
        mode == DialogMode::Save ? "SaveFile" : "OpenFile", g_variant_new("(ssa{sv})", "", title_s.c_str(), &opts),
        G_VARIANT_TYPE("(o)"), G_DBUS_CALL_FLAGS_NONE, -1, nullptr, &err
    );
    if (reply) {
        const gchar *handle = nullptr;
        g_variant_get(reply, "(&o)", &handle);
        if (handle && request_path != handle) {
            /* Portals older than 0.9 ignore handle_token and pick their own request path. */
            g_dbus_connection_signal_unsubscribe(bus, sub);
            request_path = handle;
            sub = subscribe(request_path);
        }
        g_variant_unref(reply);
        g_main_loop_run(resp.loop);
    } else {
        g_clear_error(&err);
    }

    g_dbus_connection_signal_unsubscribe(bus, sub);
    g_main_loop_unref(resp.loop);
    g_main_context_pop_thread_default(ctx);
    g_main_context_unref(ctx);
    g_object_unref(bus);
    return resp.paths;
}

#endif

std::vector<std::string> run_dialog(
    DialogMode mode,
    std::string_view title,
    std::string_view initial_dir,
    std::string_view default_filename,
    const std::vector<FileDialogFilter> &filters
) {
    const std::string helper = linux_file_dialog_helper();
    if (helper.empty()) return {};
#if defined(ZLAF_HAS_GIO)
    if (helper == kPortalHelper) {
        return run_portal_dialog(mode, title, initial_dir, default_filename, filters);
    }
#endif
    std::vector<std::string> args{helper};
    const std::string start = start_location(initial_dir, default_filename);

    if (helper == "kdialog") {
        args.push_back("--title");
        args.emplace_back(title);
        std::string filter_text;
        for (const auto &f : filters) {
            if (!filter_text.empty()) filter_text += "\n";
            filter_text += globs_space_separated(f.pattern) + "|" + f.label;
        }
        switch (mode) {
        case DialogMode::Folder:
            args.push_back("--getexistingdirectory");
            args.push_back(start);
            break;
        case DialogMode::Save:
            args.push_back("--getsavefilename");
            args.push_back(start);
            if (!filter_text.empty()) args.push_back(filter_text);
            break;
        case DialogMode::OpenMany:
            args.push_back("--multiple");
            args.push_back("--separate-output");
            [[fallthrough]];
        case DialogMode::Open:
            args.push_back("--getopenfilename");
            args.push_back(start);
            if (!filter_text.empty()) args.push_back(filter_text);
            break;
        }
    } else {
        /* zenity, yad and qarma share the zenity command line. */
        args.push_back(helper == "yad" ? "--file" : "--file-selection");
        args.push_back("--title=" + std::string(title));
        if (!start.empty()) args.push_back("--filename=" + start);
        switch (mode) {
        case DialogMode::Folder: args.push_back("--directory"); break;
        case DialogMode::Save: args.push_back("--save"); break;
        case DialogMode::OpenMany:
            args.push_back("--multiple");
            args.push_back("--separator=\n");
            break;
        case DialogMode::Open: break;
        }
        if (mode != DialogMode::Folder) {
            for (const auto &f : filters) {
                args.push_back("--file-filter=" + f.label + " | " + globs_space_separated(f.pattern));
            }
        }
    }

    std::string out;
    if (run_capture(args, out) != 0) return {};
    return split_lines(out);
}

#endif

} // namespace

bool has_native_linux_file_dialog() noexcept {
    try {
        return !linux_file_dialog_helper().empty();
    } catch (...) {
        return false;
    }
}

std::string linux_file_dialog_helper() {
#if defined(__linux__) && !defined(__ANDROID__)
    const bool kde = desktop_is("KDE");
    if (kde && on_path("kdialog")) return "kdialog";
    for (const char *name : {"zenity", "kdialog", "yad", "qarma"}) {
        if (on_path(name)) return name;
    }
#if defined(ZLAF_HAS_GIO)
    if (portal_available()) return kPortalHelper;
#endif
#endif
    return {};
}

std::vector<std::string> pick_open_files_linux(
    std::string_view title,
    std::string_view initial_dir,
    const std::vector<FileDialogFilter> &filters,
    bool allow_multiple
) {
#if defined(__linux__) && !defined(__ANDROID__)
    return run_dialog(allow_multiple ? DialogMode::OpenMany : DialogMode::Open, title, initial_dir, {}, filters);
#else
    (void)title;
    (void)initial_dir;
    (void)filters;
    (void)allow_multiple;
    return {};
#endif
}

std::string pick_folder_linux(std::string_view title, std::string_view initial_dir) {
#if defined(__linux__) && !defined(__ANDROID__)
    const auto picked = run_dialog(DialogMode::Folder, title, initial_dir, {}, {});
    return picked.empty() ? std::string{} : picked.front();
#else
    (void)title;
    (void)initial_dir;
    return {};
#endif
}

std::string pick_save_file_linux(
    std::string_view title,
    std::string_view initial_dir,
    std::string_view default_filename,
    const std::vector<FileDialogFilter> &filters
) {
#if defined(__linux__) && !defined(__ANDROID__)
    const auto picked = run_dialog(DialogMode::Save, title, initial_dir, default_filename, filters);
    return picked.empty() ? std::string{} : picked.front();
#else
    (void)title;
    (void)initial_dir;
    (void)default_filename;
    (void)filters;
    return {};
#endif
}

bool is_linux_compositor_active() {
#if defined(__linux__) && !defined(__ANDROID__)
    const std::string force = trim_ascii(getenv_str("ZLAF_FORCE_TRANSLUCENT"));
    if (force == "1") return true;
    if (force == "0") return false;
    if (!trim_ascii(getenv_str("WAYLAND_DISPLAY")).empty()) return true;
    if (trim_ascii(getenv_str("XDG_SESSION_TYPE")) == "wayland") return true;
    if (const int owner = x11_compositing_manager_present(); owner >= 0) return owner == 1;
    for (const char *desk : {"GNOME", "KDE", "CINNAMON", "BUDGIE", "PANTHEON", "DEEPIN", "UNITY", "COSMIC"}) {
        if (desktop_is(desk)) return true;
    }
    return false;
#else
    return false;
#endif
}

std::filesystem::path resolve_linux_xdg_data_home(std::string_view override_dir) {
    const std::string ov = trim_ascii(override_dir);
    if (!ov.empty()) {
        return u8_to_path(ov).lexically_normal();
    }
    const std::string env_xdg = trim_ascii(getenv_str("XDG_DATA_HOME"));
    if (!env_xdg.empty()) {
        const auto p = u8_to_path(env_xdg);
        if (p.is_absolute()) return p.lexically_normal();
    }
    const std::string home = trim_ascii(getenv_str("HOME"));
    if (!home.empty()) {
        return (u8_to_path(home) / ".local" / "share").lexically_normal();
    }
    return std::filesystem::path(".local/share");
}

std::filesystem::path resolve_linux_executable_for_xdg(std::string_view hint_path) {
    // Explicit Exec path: validate only that candidate. Do not substitute
    // $APPIMAGE or /proc/self/exe — callers (and tests) that pass a missing
    // path must get a hard failure instead of silently rewriting Exec=.
    const std::string hint = trim_ascii(hint_path);
    if (!hint.empty()) {
        const auto p = u8_to_path(hint);
        if (path_is_usable_executable(p)) {
            return p.lexically_normal();
        }
        return {};
    }

    const std::string appimage = trim_ascii(getenv_str("APPIMAGE"));
    if (!appimage.empty()) {
        const auto p = u8_to_path(appimage);
        if (path_is_usable_executable(p)) {
            return p.lexically_normal();
        }
    }

#if defined(__linux__) && !defined(__ANDROID__)
    std::error_code sym_ec;
    const auto self = std::filesystem::read_symlink("/proc/self/exe", sym_ec);
    if (!sym_ec && path_is_usable_executable(self)) {
        return self.lexically_normal();
    }
#endif
    return {};
}

bool install_user_xdg_integration(
    const std::filesystem::path &xdg_data_home,
    std::string_view executable_path,
    std::span<const uint8_t> optional_icon_png
) {
    if (xdg_data_home.empty()) return false;

    const auto exec_path = resolve_linux_executable_for_xdg(executable_path);
    if (exec_path.empty()) return false;

    std::error_code ec;
    const auto apps_dir = xdg_data_home / "applications";
    const auto mime_dir = xdg_data_home / "mime" / "packages";
    const auto icons_dir = xdg_data_home / "icons" / "hicolor" / "256x256" / "apps";
    std::filesystem::create_directories(apps_dir, ec);
    std::filesystem::create_directories(mime_dir, ec);
    std::filesystem::create_directories(icons_dir, ec);

    if (!optional_icon_png.empty()) {
        const auto icon_dst = icons_dir / "com.github.TenPandaBNM.ZLAFStudio.png";
        std::ofstream iofs(icon_dst, std::ios::binary | std::ios::trunc);
        if (iofs) {
            iofs.write(
                reinterpret_cast<const char *>(optional_icon_png.data()),
                static_cast<std::streamsize>(optional_icon_png.size())
            );
        }
    }

    const std::string exec_utf8 = path_to_u8(exec_path);
    const std::string quoted_exec = quote_desktop_exec(exec_utf8);

    const auto desktop_path = apps_dir / "com.github.TenPandaBNM.ZLAFStudio.desktop";
    {
        std::ofstream df(desktop_path, std::ios::binary | std::ios::trunc);
        if (!df) return false;
        // Comment stays backend-neutral (not Wayland-/X11-specific).
        const std::string desktop_body =
            "[Desktop Entry]\n"
            "Type=Application\n"
            "Version=1.0\n"
            "Name=7ZLAF Studio\n"
            "GenericName=Lossless Audio Player & CD Ripper\n"
            "Comment=Play, rip and encode lossless .7ZLAF audio\n"
            "Exec=" + quoted_exec + " %F\n"
            "Icon=com.github.TenPandaBNM.ZLAFStudio\n"
            "Terminal=false\n"
            "Categories=AudioVideo;Audio;Player;Recorder;\n"
            "MimeType=application/x-7zlaf;audio/x-7zlaf;audio/flac;audio/wav;audio/mpeg;audio/ogg;\n"
            "StartupWMClass=com.github.TenPandaBNM.ZLAFStudio\n";
        df.write(desktop_body.data(), static_cast<std::streamsize>(desktop_body.size()));
        df.flush();
        if (!df) return false;
    }
    std::filesystem::permissions(
        desktop_path,
        std::filesystem::perms::owner_exec,
        std::filesystem::perm_options::add,
        ec
    );

    const auto mime_xml_path = mime_dir / "com.github.TenPandaBNM.ZLAFStudio.xml";
    {
        std::ofstream mf(mime_xml_path, std::ios::binary | std::ios::trunc);
        if (!mf) return false;
        static constexpr std::string_view kMimeXml =
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<mime-info xmlns=\"http://www.freedesktop.org/standards/shared-mime-info\">\n"
            "  <mime-type type=\"application/x-7zlaf\">\n"
            "    <comment>7ZLAF Lossless Audio</comment>\n"
            "    <magic priority=\"80\">\n"
            "      <match type=\"string\" offset=\"0\" value=\"7ZLAF\"/>\n"
            "    </magic>\n"
            "    <glob pattern=\"*.7zlaf\"/>\n"
            "    <glob pattern=\"*.7ZLAF\"/>\n"
            "    <icon name=\"com.github.TenPandaBNM.ZLAFStudio\"/>\n"
            "  </mime-type>\n"
            "</mime-info>\n";
        mf.write(kMimeXml.data(), static_cast<std::streamsize>(kMimeXml.size()));
        mf.flush();
        if (!mf) return false;
    }

    return true;
}

} // namespace zlaf::studio::platform
