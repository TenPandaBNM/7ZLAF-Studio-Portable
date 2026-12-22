#include "platform/linux_mpris.hpp"

#include "logic/studio_album.hpp"
#include "logic/studio_json.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <utility>

#if defined(__linux__) && defined(ZLAF_HAS_GIO)
  #include <gio/gio.h>
  #include <sys/stat.h>
  #include <sys/types.h>
  #include <unistd.h>
#endif

namespace zlaf::studio::platform {

namespace {

uint64_t fnv1a_64_str(std::string_view sv, uint64_t seed = 14695981039346656037ULL) noexcept {
    uint64_t h = seed;
    for (unsigned char c : sv) {
        h ^= static_cast<uint64_t>(c);
        h *= 1099511628211ULL;
    }
    return h;
}

uint64_t fnv1a_64_bytes(const std::vector<uint8_t> &bytes) noexcept {
    uint64_t h = 14695981039346656037ULL;
    for (uint8_t b : bytes) {
        h ^= static_cast<uint64_t>(b);
        h *= 1099511628211ULL;
    }
    return h;
}

std::string ext_for_mime_or_magic(std::string_view mime_hint, const std::vector<uint8_t> *bytes = nullptr) {
    const std::string m = ascii_to_lower(trim_ascii(mime_hint));
    if (m == "image/png" || m.ends_with("/png")) return ".png";
    if (m == "image/jpeg" || m == "image/jpg" || m.ends_with("/jpeg")) return ".jpg";
    if (m == "image/webp" || m.ends_with("/webp")) return ".webp";
    if (m == "image/bmp" || m.ends_with("/bmp")) return ".bmp";
    if (bytes && !bytes->empty()) {
        char sniff[64]{};
        uint32_t w = 0, h = 0;
        if (zlaf_sniff_image_info(bytes->data(), bytes->size(), sniff, sizeof(sniff), &w, &h) == ZLAF_OK && sniff[0]) {
            return ext_for_mime_or_magic(sniff, nullptr);
        }
        if (bytes->size() >= 2 && (*bytes)[0] == 'B' && (*bytes)[1] == 'M') return ".bmp";
    }
    return ".img";
}

} // namespace

std::string mpris_staged_artwork_filename(
    std::string_view container_or_track_path,
    std::string_view art_id,
    std::string_view mime_hint
) {
    const std::string canon = canonical_container_key(container_or_track_path);
    uint64_t h = fnv1a_64_str(canon.empty() ? container_or_track_path : std::string_view(canon));
    h = fnv1a_64_str("#", h);
    h = fnv1a_64_str(art_id, h);
    char hex[24]{};
    std::snprintf(hex, sizeof(hex), "cover_%016llx", static_cast<unsigned long long>(h));
    return std::string(hex) + ext_for_mime_or_magic(mime_hint, nullptr);
}

#if defined(__linux__) && defined(ZLAF_HAS_GIO)

namespace {

constexpr const char *kMprisBusName = "org.mpris.MediaPlayer2.zlaf_studio";
constexpr const char *kMprisObjectPath = "/org/mpris/MediaPlayer2";
constexpr const char *kMprisRootIface = "org.mpris.MediaPlayer2";
constexpr const char *kMprisPlayerIface = "org.mpris.MediaPlayer2.Player";

constexpr const char *kMprisIntrospectionXml =
    "<node>"
    "  <interface name='org.mpris.MediaPlayer2'>"
    "    <method name='Raise'/>"
    "    <method name='Quit'/>"
    "    <property name='CanQuit' type='b' access='read'/>"
    "    <property name='CanRaise' type='b' access='read'/>"
    "    <property name='HasTrackList' type='b' access='read'/>"
    "    <property name='Identity' type='s' access='read'/>"
    "    <property name='DesktopEntry' type='s' access='read'/>"
    "    <property name='SupportedUriSchemes' type='as' access='read'/>"
    "    <property name='SupportedMimeTypes' type='as' access='read'/>"
    "  </interface>"
    "  <interface name='org.mpris.MediaPlayer2.Player'>"
    "    <method name='Next'/>"
    "    <method name='Previous'/>"
    "    <method name='Pause'/>"
    "    <method name='PlayPause'/>"
    "    <method name='Stop'/>"
    "    <method name='Play'/>"
    "    <method name='Seek'>"
    "      <arg direction='in' name='Offset' type='x'/>"
    "    </method>"
    "    <method name='SetPosition'>"
    "      <arg direction='in' name='TrackId' type='o'/>"
    "      <arg direction='in' name='Position' type='x'/>"
    "    </method>"
    "    <method name='OpenUri'>"
    "      <arg direction='in' name='Uri' type='s'/>"
    "    </method>"
    "    <signal name='Seeked'>"
    "      <arg name='Position' type='x'/>"
    "    </signal>"
    "    <property name='PlaybackStatus' type='s' access='read'/>"
    "    <property name='LoopStatus' type='s' access='readwrite'/>"
    "    <property name='Rate' type='d' access='read'/>"
    "    <property name='Shuffle' type='b' access='readwrite'/>"
    "    <property name='Metadata' type='a{sv}' access='read'/>"
    "    <property name='Volume' type='d' access='readwrite'/>"
    "    <property name='Position' type='x' access='read'/>"
    "    <property name='MinimumRate' type='d' access='read'/>"
    "    <property name='MaximumRate' type='d' access='read'/>"
    "    <property name='CanGoNext' type='b' access='read'/>"
    "    <property name='CanGoPrevious' type='b' access='read'/>"
    "    <property name='CanPlay' type='b' access='read'/>"
    "    <property name='CanPause' type='b' access='read'/>"
    "    <property name='CanSeek' type='b' access='read'/>"
    "    <property name='CanControl' type='b' access='read'/>"
    "  </interface>"
    "</node>";

struct MprisSnapshot {
    bool queued = false;
    bool present = false;
    bool playing = false;
    bool paused = false;
    bool shuffle = false;
    std::string loop_mode = "off"; /* off | all | one */
    double volume = 0.70;
    int64_t position_us = 0;
    int64_t duration_us = 0;
    int queue_index = -1;
    int track_number = 0;
    std::string track_object_path = "/org/mpris/MediaPlayer2/TrackList/NoTrack";
    std::string title;
    std::string artist;
    std::string album;
    std::string file_url;
    std::string art_url;
    std::string metadata_fingerprint;
};

std::filesystem::path resolve_mpris_runtime_dir() {
    const char *xdg = std::getenv("XDG_RUNTIME_DIR");
    const pid_t pid = ::getpid();
    std::filesystem::path base;
    if (xdg && xdg[0] == '/') {
        base = u8_to_path(xdg) / ("7zlaf-studio-" + std::to_string(static_cast<long long>(pid)));
    } else {
        const uid_t uid = ::getuid();
        base = std::filesystem::path("/tmp") /
               ("7zlaf-studio-" + std::to_string(static_cast<long long>(uid)) + "-" +
                std::to_string(static_cast<long long>(pid)));
    }
    std::error_code ec;
    std::filesystem::create_directories(base, ec);
    ::chmod(base.c_str(), 0700);
    return base;
}

std::string file_path_to_uri(const std::filesystem::path &p) {
    const std::string u8 = path_to_u8(p);
    if (u8.empty()) return {};
    if (gchar *uri = g_filename_to_uri(u8.c_str(), nullptr, nullptr)) {
        std::string out(uri);
        g_free(uri);
        return out;
    }
    return {};
}

GVariant *build_metadata_variant(const MprisSnapshot &snap) {
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    const char *track_path = snap.present && g_variant_is_object_path(snap.track_object_path.c_str())
                                 ? snap.track_object_path.c_str()
                                 : "/org/mpris/MediaPlayer2/TrackList/NoTrack";
    g_variant_builder_add(&b, "{sv}", "mpris:trackid", g_variant_new_object_path(track_path));
    if (snap.present) {
        g_variant_builder_add(&b, "{sv}", "mpris:length", g_variant_new_int64(std::max<int64_t>(0, snap.duration_us)));
        if (!snap.title.empty()) {
            g_variant_builder_add(&b, "{sv}", "xesam:title", g_variant_new_string(snap.title.c_str()));
        }
        if (!snap.artist.empty()) {
            GVariantBuilder ab;
            g_variant_builder_init(&ab, G_VARIANT_TYPE("as"));
            g_variant_builder_add(&ab, "s", snap.artist.c_str());
            g_variant_builder_add(&b, "{sv}", "xesam:artist", g_variant_builder_end(&ab));
        }
        if (!snap.album.empty()) {
            g_variant_builder_add(&b, "{sv}", "xesam:album", g_variant_new_string(snap.album.c_str()));
        }
        if (snap.track_number > 0) {
            g_variant_builder_add(&b, "{sv}", "xesam:trackNumber", g_variant_new_int32(snap.track_number));
        }
        if (!snap.file_url.empty()) {
            g_variant_builder_add(&b, "{sv}", "xesam:url", g_variant_new_string(snap.file_url.c_str()));
        }
        if (!snap.art_url.empty()) {
            g_variant_builder_add(&b, "{sv}", "mpris:artUrl", g_variant_new_string(snap.art_url.c_str()));
        }
    }
    return g_variant_builder_end(&b);
}

const char *playback_status_str(const MprisSnapshot &snap) noexcept {
    if (snap.playing) return "Playing";
    if (snap.present && snap.paused) return "Paused";
    return "Stopped";
}

const char *loop_status_str(const MprisSnapshot &snap) noexcept {
    if (snap.loop_mode == "one") return "Track";
    if (snap.loop_mode == "all") return "Playlist";
    return "None";
}

} // namespace

#endif // defined(__linux__) && defined(ZLAF_HAS_GIO)

struct LinuxMprisBridge::Impl {
    PlayerController *player = nullptr;
    UiDispatcher *dispatcher = nullptr;
    std::function<void(const std::string &)> status_reporter;
    std::function<void()> on_raise;
    std::function<void()> on_quit;
    std::vector<uint8_t> default_artwork_png;
    UiLifetimeToken lifetime;
    std::atomic<bool> running{false};
    std::atomic<bool> closed{false};

#if defined(__linux__) && defined(ZLAF_HAS_GIO)
    mutable std::mutex state_mu;
    MprisSnapshot snapshot;
    MprisSnapshot last_emitted;
    bool has_emitted = false;
    std::filesystem::path runtime_dir;
    std::map<std::string, std::string> staged_art_urls; /* (container_key + "\n" + art_id) -> file:// URL */
    std::set<std::string> reported_messages;

    GMainContext *glib_ctx = nullptr;
    GMainLoop *glib_loop = nullptr;
    GDBusConnection *bus_conn = nullptr;
    GDBusNodeInfo *node_info = nullptr;
    guint reg_root_id = 0;
    guint reg_player_id = 0;
    guint owner_id = 0;
    std::jthread bus_thread;

    void report_once(const std::string &msg) {
        if (msg.empty() || !status_reporter) return;
        bool should_send = false;
        {
            std::lock_guard<std::mutex> lk(state_mu);
            should_send = reported_messages.insert(msg).second;
        }
        if (should_send && dispatcher) {
            auto fn = status_reporter;
            post_guarded(dispatcher, lifetime.weak(), [fn = std::move(fn), msg]() {
                fn(msg);
            });
        }
    }

    std::string stage_artwork_unlocked(
        const QueueItem &item,
        const TrackMetadataInfo &meta
    ) {
        const std::vector<uint8_t> *bytes_ptr = nullptr;
        std::string dedup_key;
        std::string container_or_file = item.file_path;
        std::string art_id_token;
        std::string mime_hint;

        if (item.album_container && !item.art_id.empty()) {
            const auto &cached_bytes = item.album_container->get_artwork_bytes(item.art_id, &mime_hint);
            if (!cached_bytes.empty()) {
                bytes_ptr = &cached_bytes;
                container_or_file = item.album_container->canonical_path;
                art_id_token = item.art_id;
                dedup_key = "v6:" + container_or_file + "\n" + art_id_token;
            }
        }
        if (!bytes_ptr && !meta.art_bytes.empty()) {
            bytes_ptr = &meta.art_bytes;
            art_id_token = "sha_" + std::to_string(fnv1a_64_bytes(meta.art_bytes));
            dedup_key = "meta:" + canonical_container_key(container_or_file) + "\n" + art_id_token;
        }
        if (!bytes_ptr && !default_artwork_png.empty()) {
            bytes_ptr = &default_artwork_png;
            container_or_file = "__default__";
            art_id_token = "default_cover";
            mime_hint = "image/png";
            dedup_key = "default_cover";
        }
        if (!bytes_ptr || bytes_ptr->empty()) {
            return {};
        }

        auto it = staged_art_urls.find(dedup_key);
        if (it != staged_art_urls.end()) {
            return it->second;
        }

        if (runtime_dir.empty()) {
            runtime_dir = resolve_mpris_runtime_dir();
        }
        if (mime_hint.empty()) {
            char sniff[64]{};
            uint32_t w = 0, h = 0;
            if (zlaf_sniff_image_info(bytes_ptr->data(), bytes_ptr->size(), sniff, sizeof(sniff), &w, &h) == ZLAF_OK && sniff[0]) {
                mime_hint = sniff;
            }
        }
        const std::string fname = mpris_staged_artwork_filename(container_or_file, art_id_token, mime_hint);
        const auto dst_path = runtime_dir / u8_to_path(fname);
        const auto tmp_path = runtime_dir / u8_to_path(fname + ".tmp");
        {
            std::ofstream ofs(tmp_path, std::ios::binary | std::ios::trunc);
            if (!ofs) return {};
            ofs.write(reinterpret_cast<const char *>(bytes_ptr->data()), static_cast<std::streamsize>(bytes_ptr->size()));
            ofs.flush();
            if (!ofs) return {};
        }
        std::error_code ec;
        std::filesystem::rename(tmp_path, dst_path, ec);
        if (ec) {
            std::filesystem::remove(tmp_path, ec);
            return {};
        }
        const std::string url = file_path_to_uri(dst_path);
        if (!url.empty()) {
            staged_art_urls[dedup_key] = url;
        }
        return url;
    }

    MprisSnapshot capture_player_snapshot_on_ui(bool force_metadata_bump) {
        MprisSnapshot s;
        if (!player) return s;
        s.queued = player->has_queued_tracks();
        s.present = s.queued && player->has_loaded_track();
        s.playing = s.queued && player->is_playing();
        s.paused = s.queued && player->is_paused();
        s.shuffle = player->shuffle_enabled();
        s.loop_mode = player->loop_mode();
        s.volume = std::clamp(player->volume(), 0.0, 1.0);
        if (s.present) {
            const QueueItem &item = player->current_item();
            const TrackMetadataInfo &meta = player->current_meta();
            s.queue_index = std::max(0, player->current_index());
            s.track_number = item.track_number > 0
                                 ? item.track_number
                                 : std::max(0, std::atoi(meta.tag_value("tracknumber").c_str()));
            s.track_object_path = "/org/zlaf/studio/track/row_" + std::to_string(s.queue_index) +
                                  "_trk_" + std::to_string(std::max(0, s.track_number));
            s.title = trim_ascii(meta.tag_value("title"));
            if (s.title.empty()) {
                s.title = !item.title.empty() ? trim_ascii(item.title) : item.display_name();
            }
            s.artist = trim_ascii(meta.tag_value("artist"));
            if (s.artist.empty()) s.artist = trim_ascii(item.artist);
            s.album = trim_ascii(meta.tag_value("album"));
            if (s.album.empty()) s.album = trim_ascii(item.album);
            const double dur = std::max(0.0, player->duration_seconds());
            const double pos = std::clamp(player->position_seconds(), 0.0, dur);
            s.duration_us = static_cast<int64_t>(std::llround(dur * 1000000.0));
            s.position_us = static_cast<int64_t>(std::llround(pos * 1000000.0));
            if (!item.is_cd_track && !item.file_path.empty()) {
                s.file_url = file_path_to_uri(u8_to_path(item.file_path));
            }
            std::lock_guard<std::mutex> lk(state_mu);
            s.art_url = stage_artwork_unlocked(item, meta);
            if (force_metadata_bump) {
                has_emitted = false;
            }
        }
        s.metadata_fingerprint = s.track_object_path + "|" + s.title + "|" + s.artist + "|" +
                                 s.album + "|" + std::to_string(s.track_number) + "|" +
                                 std::to_string(s.duration_us) + "|" + s.art_url;
        return s;
    }

    void emit_properties_changed_on_glib_thread() {
        if (!bus_conn) return;
        MprisSnapshot cur;
        MprisSnapshot prev;
        bool first = false;
        {
            std::lock_guard<std::mutex> lk(state_mu);
            cur = snapshot;
            prev = last_emitted;
            first = !has_emitted;
            last_emitted = cur;
            has_emitted = true;
        }

        GVariantBuilder changed;
        g_variant_builder_init(&changed, G_VARIANT_TYPE("a{sv}"));
        int count = 0;

        if (first || playback_status_str(cur) != std::string_view(playback_status_str(prev))) {
            g_variant_builder_add(&changed, "{sv}", "PlaybackStatus", g_variant_new_string(playback_status_str(cur)));
            ++count;
        }
        if (first || loop_status_str(cur) != std::string_view(loop_status_str(prev))) {
            g_variant_builder_add(&changed, "{sv}", "LoopStatus", g_variant_new_string(loop_status_str(cur)));
            ++count;
        }
        if (first || cur.shuffle != prev.shuffle) {
            g_variant_builder_add(&changed, "{sv}", "Shuffle", g_variant_new_boolean(cur.shuffle ? TRUE : FALSE));
            ++count;
        }
        if (first || std::fabs(cur.volume - prev.volume) > 1e-4) {
            g_variant_builder_add(&changed, "{sv}", "Volume", g_variant_new_double(cur.volume));
            ++count;
        }
        if (first || cur.metadata_fingerprint != prev.metadata_fingerprint) {
            g_variant_builder_add(&changed, "{sv}", "Metadata", build_metadata_variant(cur));
            ++count;
        }
        if (first || cur.queued != prev.queued || cur.present != prev.present) {
            g_variant_builder_add(&changed, "{sv}", "CanGoNext", g_variant_new_boolean(cur.queued ? TRUE : FALSE));
            g_variant_builder_add(&changed, "{sv}", "CanGoPrevious", g_variant_new_boolean(cur.queued ? TRUE : FALSE));
            g_variant_builder_add(&changed, "{sv}", "CanPlay", g_variant_new_boolean(cur.queued ? TRUE : FALSE));
            g_variant_builder_add(&changed, "{sv}", "CanPause", g_variant_new_boolean(cur.present ? TRUE : FALSE));
            g_variant_builder_add(&changed, "{sv}", "CanSeek", g_variant_new_boolean(cur.present ? TRUE : FALSE));
            ++count;
        }

        if (count == 0) {
            g_variant_builder_clear(&changed);
            return;
        }

        GVariantBuilder invalidated;
        g_variant_builder_init(&invalidated, G_VARIANT_TYPE("as"));
        g_dbus_connection_emit_signal(
            bus_conn,
            nullptr,
            kMprisObjectPath,
            "org.freedesktop.DBus.Properties",
            "PropertiesChanged",
            g_variant_new("(sa{sv}as)", kMprisPlayerIface, &changed, &invalidated),
            nullptr
        );
    }

    void post_to_ui(std::move_only_function<void()> fn) {
        if (!dispatcher || closed.load()) return;
        post_guarded(dispatcher, lifetime.weak(), std::move(fn));
    }

    static void handle_method_call(
        GDBusConnection *,
        const gchar *,
        const gchar *,
        const gchar *interface_name,
        const gchar *method_name,
        GVariant *parameters,
        GDBusMethodInvocation *invocation,
        gpointer user_data
    ) {
        auto *self = static_cast<Impl *>(user_data);
        const std::string_view iface = interface_name ? interface_name : "";
        const std::string_view method = method_name ? method_name : "";

        if (iface == kMprisRootIface) {
            if (method == "Raise") {
                self->post_to_ui([self]() {
                    if (self->on_raise) self->on_raise();
                });
                g_dbus_method_invocation_return_value(invocation, nullptr);
                return;
            }
            if (method == "Quit") {
                self->post_to_ui([self]() {
                    if (self->on_quit) self->on_quit();
                });
                g_dbus_method_invocation_return_value(invocation, nullptr);
                return;
            }
        } else if (iface == kMprisPlayerIface) {
            if (method == "Play") {
                self->post_to_ui([self]() {
                    if (self->player && !self->player->is_playing()) self->player->toggle_play_pause();
                });
                g_dbus_method_invocation_return_value(invocation, nullptr);
                return;
            }
            if (method == "Pause") {
                self->post_to_ui([self]() {
                    if (self->player && self->player->is_playing()) self->player->toggle_play_pause();
                });
                g_dbus_method_invocation_return_value(invocation, nullptr);
                return;
            }
            if (method == "PlayPause") {
                self->post_to_ui([self]() {
                    if (self->player) self->player->toggle_play_pause();
                });
                g_dbus_method_invocation_return_value(invocation, nullptr);
                return;
            }
            if (method == "Stop") {
                self->post_to_ui([self]() {
                    if (self->player) self->player->stop();
                });
                g_dbus_method_invocation_return_value(invocation, nullptr);
                return;
            }
            if (method == "Next") {
                self->post_to_ui([self]() {
                    if (self->player) self->player->skip(1);
                });
                g_dbus_method_invocation_return_value(invocation, nullptr);
                return;
            }
            if (method == "Previous") {
                self->post_to_ui([self]() {
                    if (self->player) self->player->skip(-1);
                });
                g_dbus_method_invocation_return_value(invocation, nullptr);
                return;
            }
            if (method == "Seek") {
                gint64 offset_us = 0;
                g_variant_get(parameters, "(x)", &offset_us);
                self->post_to_ui([self, offset_us]() {
                    if (!self->player || !self->player->has_loaded_track()) return;
                    const double cur = self->player->position_seconds();
                    const double dur = self->player->duration_seconds();
                    const double target = std::clamp(cur + static_cast<double>(offset_us) / 1000000.0, 0.0, dur);
                    self->player->seek_seconds(static_cast<int>(std::llround(target)));
                });
                g_dbus_method_invocation_return_value(invocation, nullptr);
                return;
            }
            if (method == "SetPosition") {
                const gchar *track_id = nullptr;
                gint64 pos_us = 0;
                g_variant_get(parameters, "(&ox)", &track_id, &pos_us);
                const std::string req_track = track_id ? track_id : "";
                self->post_to_ui([self, req_track, pos_us]() {
                    if (!self->player || !self->player->has_loaded_track()) return;
                    std::string expected_id;
                    {
                        std::lock_guard<std::mutex> lk(self->state_mu);
                        expected_id = self->snapshot.track_object_path;
                    }
                    if (!expected_id.empty() && req_track != expected_id) return;
                    const double dur = self->player->duration_seconds();
                    const double target_sec = static_cast<double>(pos_us) / 1000000.0;
                    if (target_sec < 0.0 || target_sec > dur + 0.5) return;
                    self->player->seek_seconds(static_cast<int>(std::llround(std::clamp(target_sec, 0.0, dur))));
                });
                g_dbus_method_invocation_return_value(invocation, nullptr);
                return;
            }
            if (method == "OpenUri") {
                g_dbus_method_invocation_return_value(invocation, nullptr);
                return;
            }
        }
        g_dbus_method_invocation_return_error(
            invocation, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_METHOD, "Unsupported MPRIS2 method"
        );
    }

    static GVariant *handle_get_property(
        GDBusConnection *,
        const gchar *,
        const gchar *,
        const gchar *interface_name,
        const gchar *property_name,
        GError **,
        gpointer user_data
    ) {
        auto *self = static_cast<Impl *>(user_data);
        const std::string_view iface = interface_name ? interface_name : "";
        const std::string_view prop = property_name ? property_name : "";

        if (iface == kMprisRootIface) {
            if (prop == "CanQuit") return g_variant_new_boolean(TRUE);
            if (prop == "CanRaise") return g_variant_new_boolean(TRUE);
            if (prop == "HasTrackList") return g_variant_new_boolean(FALSE);
            if (prop == "Identity") return g_variant_new_string("7ZLAF Studio");
            if (prop == "DesktopEntry") return g_variant_new_string("com.github.TenPandaBNM.ZLAFStudio");
            if (prop == "SupportedUriSchemes") {
                static const gchar *const kSchemes[] = {"file", nullptr};
                return g_variant_new_strv(kSchemes, -1);
            }
            if (prop == "SupportedMimeTypes") {
                static const gchar *const kMimes[] = {
                    "application/x-7zlaf", "audio/x-7zlaf", "audio/flac",
                    "audio/wav", "audio/x-wav", "audio/mpeg", "audio/ogg", nullptr
                };
                return g_variant_new_strv(kMimes, -1);
            }
            return nullptr;
        }

        if (iface == kMprisPlayerIface) {
            MprisSnapshot snap;
            {
                std::lock_guard<std::mutex> lk(self->state_mu);
                snap = self->snapshot;
            }
            if (prop == "PlaybackStatus") return g_variant_new_string(playback_status_str(snap));
            if (prop == "LoopStatus") return g_variant_new_string(loop_status_str(snap));
            if (prop == "Rate" || prop == "MinimumRate" || prop == "MaximumRate") return g_variant_new_double(1.0);
            if (prop == "Shuffle") return g_variant_new_boolean(snap.shuffle ? TRUE : FALSE);
            if (prop == "Metadata") return build_metadata_variant(snap);
            if (prop == "Volume") return g_variant_new_double(snap.volume);
            if (prop == "Position") return g_variant_new_int64(snap.position_us);
            if (prop == "CanGoNext" || prop == "CanGoPrevious" || prop == "CanPlay") {
                return g_variant_new_boolean(snap.queued ? TRUE : FALSE);
            }
            if (prop == "CanPause" || prop == "CanSeek") {
                return g_variant_new_boolean(snap.present ? TRUE : FALSE);
            }
            if (prop == "CanControl") return g_variant_new_boolean(TRUE);
        }
        return nullptr;
    }

    static gboolean handle_set_property(
        GDBusConnection *,
        const gchar *,
        const gchar *,
        const gchar *interface_name,
        const gchar *property_name,
        GVariant *value,
        GError **,
        gpointer user_data
    ) {
        auto *self = static_cast<Impl *>(user_data);
        const std::string_view iface = interface_name ? interface_name : "";
        const std::string_view prop = property_name ? property_name : "";
        if (iface != kMprisPlayerIface || !value) return FALSE;

        if (prop == "Volume" && g_variant_is_of_type(value, G_VARIANT_TYPE_DOUBLE)) {
            const double v = std::clamp(g_variant_get_double(value), 0.0, 1.0);
            self->post_to_ui([self, v]() {
                if (self->player) self->player->set_volume_percent(static_cast<int>(std::lround(v * 100.0)));
            });
            return TRUE;
        }
        if (prop == "Shuffle" && g_variant_is_of_type(value, G_VARIANT_TYPE_BOOLEAN)) {
            const bool want = g_variant_get_boolean(value) != FALSE;
            self->post_to_ui([self, want]() {
                if (self->player && self->player->shuffle_enabled() != want) {
                    self->player->toggle_shuffle();
                }
            });
            return TRUE;
        }
        if (prop == "LoopStatus" && g_variant_is_of_type(value, G_VARIANT_TYPE_STRING)) {
            const std::string status = g_variant_get_string(value, nullptr);
            std::string target = "off";
            if (status == "Track") target = "one";
            else if (status == "Playlist") target = "all";
            self->post_to_ui([self, target]() {
                if (!self->player) return;
                for (int tries = 0; tries < 3 && self->player->loop_mode() != target; ++tries) {
                    self->player->cycle_loop_mode();
                }
            });
            return TRUE;
        }
        return FALSE;
    }
#endif
};

LinuxMprisBridge::LinuxMprisBridge(
    PlayerController *player,
    UiDispatcher *dispatcher,
    std::function<void(const std::string &)> status_reporter
) : impl_(std::make_unique<Impl>()) {
    impl_->player = player;
    impl_->dispatcher = dispatcher;
    impl_->status_reporter = std::move(status_reporter);
}

LinuxMprisBridge::~LinuxMprisBridge() {
    close();
}

void LinuxMprisBridge::set_default_artwork_bytes(std::vector<uint8_t> png_bytes) {
    if (impl_) impl_->default_artwork_png = std::move(png_bytes);
}

void LinuxMprisBridge::set_raise_callback(std::function<void()> on_raise) {
    if (impl_) impl_->on_raise = std::move(on_raise);
}

void LinuxMprisBridge::set_quit_callback(std::function<void()> on_quit) {
    if (impl_) impl_->on_quit = std::move(on_quit);
}

bool LinuxMprisBridge::start() {
#if defined(__linux__) && defined(ZLAF_HAS_GIO)
    if (!impl_ || impl_->closed.load() || !impl_->player) return false;
    if (impl_->running.exchange(true)) return true;

    {
        MprisSnapshot initial = impl_->capture_player_snapshot_on_ui(true);
        std::lock_guard<std::mutex> lk(impl_->state_mu);
        impl_->snapshot = std::move(initial);
    }

    impl_->glib_ctx = g_main_context_new();
    impl_->glib_loop = g_main_loop_new(impl_->glib_ctx, FALSE);

    Impl *raw_impl = impl_.get();
    impl_->bus_thread = std::jthread([raw_impl]() {
        g_main_context_push_thread_default(raw_impl->glib_ctx);

        GError *err = nullptr;
        raw_impl->node_info = g_dbus_node_info_new_for_xml(kMprisIntrospectionXml, &err);
        if (!raw_impl->node_info) {
            if (err) g_clear_error(&err);
            raw_impl->running.store(false);
            g_main_context_pop_thread_default(raw_impl->glib_ctx);
            return;
        }

        static const GDBusInterfaceVTable kVTable = {
            &Impl::handle_method_call,
            &Impl::handle_get_property,
            &Impl::handle_set_property,
            {nullptr}
        };

        raw_impl->bus_conn = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &err);
        if (!raw_impl->bus_conn) {
            const std::string detail = (err && err->message) ? err->message : "session bus unavailable";
            if (err) g_clear_error(&err);
            raw_impl->report_once("Linux MPRIS2 D-Bus service unavailable: " + detail);
            raw_impl->running.store(false);
            g_main_context_pop_thread_default(raw_impl->glib_ctx);
            return;
        }

        raw_impl->reg_root_id = g_dbus_connection_register_object(
            raw_impl->bus_conn,
            kMprisObjectPath,
            raw_impl->node_info->interfaces[0],
            &kVTable,
            raw_impl,
            nullptr,
            &err
        );
        if (err) g_clear_error(&err);

        raw_impl->reg_player_id = g_dbus_connection_register_object(
            raw_impl->bus_conn,
            kMprisObjectPath,
            raw_impl->node_info->interfaces[1],
            &kVTable,
            raw_impl,
            nullptr,
            &err
        );
        if (err) g_clear_error(&err);

        if (raw_impl->reg_root_id == 0 || raw_impl->reg_player_id == 0) {
            raw_impl->report_once("Linux MPRIS2 D-Bus object registration failed.");
            raw_impl->running.store(false);
            g_main_context_pop_thread_default(raw_impl->glib_ctx);
            return;
        }

        std::string service_name = kMprisBusName;
        GVariant *name_reply = g_dbus_connection_call_sync(
            raw_impl->bus_conn,
            "org.freedesktop.DBus",
            "/org/freedesktop/DBus",
            "org.freedesktop.DBus",
            "RequestName",
            g_variant_new("(su)", service_name.c_str(), 0x4u /* DBUS_NAME_FLAG_DO_NOT_QUEUE */),
            G_VARIANT_TYPE("(u)"),
            G_DBUS_CALL_FLAGS_NONE,
            1500,
            nullptr,
            &err
        );
        uint32_t name_rv = 0;
        if (name_reply) {
            g_variant_get(name_reply, "(u)", &name_rv);
            g_variant_unref(name_reply);
        }
        if (err) g_clear_error(&err);
        if (name_rv != 1u /* PRIMARY_OWNER */ && name_rv != 4u /* ALREADY_OWNER */) {
            /* Per MPRIS2 spec, append .instance<pid> when another instance already owns the base bus name. */
            service_name = std::string(kMprisBusName) + ".instance" + std::to_string(static_cast<long long>(::getpid()));
            GVariant *inst_reply = g_dbus_connection_call_sync(
                raw_impl->bus_conn,
                "org.freedesktop.DBus",
                "/org/freedesktop/DBus",
                "org.freedesktop.DBus",
                "RequestName",
                g_variant_new("(su)", service_name.c_str(), 0x4u),
                G_VARIANT_TYPE("(u)"),
                G_DBUS_CALL_FLAGS_NONE,
                1500,
                nullptr,
                &err
            );
            if (inst_reply) g_variant_unref(inst_reply);
            if (err) g_clear_error(&err);
        }

        raw_impl->emit_properties_changed_on_glib_thread();
        raw_impl->report_once("Linux MPRIS2 D-Bus media controls connected (" + service_name + ").");

        g_main_loop_run(raw_impl->glib_loop);

        if (raw_impl->reg_player_id != 0) {
            g_dbus_connection_unregister_object(raw_impl->bus_conn, raw_impl->reg_player_id);
            raw_impl->reg_player_id = 0;
        }
        if (raw_impl->reg_root_id != 0) {
            g_dbus_connection_unregister_object(raw_impl->bus_conn, raw_impl->reg_root_id);
            raw_impl->reg_root_id = 0;
        }
        GVariant *rel = g_dbus_connection_call_sync(
            raw_impl->bus_conn,
            "org.freedesktop.DBus",
            "/org/freedesktop/DBus",
            "org.freedesktop.DBus",
            "ReleaseName",
            g_variant_new("(s)", service_name.c_str()),
            G_VARIANT_TYPE("(u)"),
            G_DBUS_CALL_FLAGS_NONE,
            500,
            nullptr,
            nullptr
        );
        if (rel) g_variant_unref(rel);
        g_dbus_connection_flush_sync(raw_impl->bus_conn, nullptr, nullptr);
        g_object_unref(raw_impl->bus_conn);
        raw_impl->bus_conn = nullptr;
        if (raw_impl->node_info) {
            g_dbus_node_info_unref(raw_impl->node_info);
            raw_impl->node_info = nullptr;
        }
        g_main_context_pop_thread_default(raw_impl->glib_ctx);
    });
    return true;
#else
    return false;
#endif
}

bool LinuxMprisBridge::is_running() const noexcept {
    return impl_ && impl_->running.load() && !impl_->closed.load();
}

void LinuxMprisBridge::on_track_loaded() {
#if defined(__linux__) && defined(ZLAF_HAS_GIO)
    if (!impl_ || impl_->closed.load() || !impl_->running.load()) return;
    MprisSnapshot snap = impl_->capture_player_snapshot_on_ui(true);
    {
        std::lock_guard<std::mutex> lk(impl_->state_mu);
        impl_->snapshot = std::move(snap);
    }
    if (impl_->glib_ctx) {
        Impl *raw_impl = impl_.get();
        g_main_context_invoke(
            impl_->glib_ctx,
            [](gpointer data) -> gboolean {
                static_cast<Impl *>(data)->emit_properties_changed_on_glib_thread();
                return G_SOURCE_REMOVE;
            },
            raw_impl
        );
    }
#endif
}

void LinuxMprisBridge::refresh() {
#if defined(__linux__) && defined(ZLAF_HAS_GIO)
    if (!impl_ || impl_->closed.load() || !impl_->running.load()) return;
    MprisSnapshot snap = impl_->capture_player_snapshot_on_ui(false);
    {
        std::lock_guard<std::mutex> lk(impl_->state_mu);
        impl_->snapshot = std::move(snap);
    }
    if (impl_->glib_ctx) {
        Impl *raw_impl = impl_.get();
        g_main_context_invoke(
            impl_->glib_ctx,
            [](gpointer data) -> gboolean {
                static_cast<Impl *>(data)->emit_properties_changed_on_glib_thread();
                return G_SOURCE_REMOVE;
            },
            raw_impl
        );
    }
#endif
}

void LinuxMprisBridge::emit_seeked(int64_t position_us) {
#if defined(__linux__) && defined(ZLAF_HAS_GIO)
    if (!impl_ || impl_->closed.load() || !impl_->running.load() || !impl_->glib_ctx) return;
    {
        std::lock_guard<std::mutex> lk(impl_->state_mu);
        impl_->snapshot.position_us = std::max<int64_t>(0, position_us);
    }
    struct SeekPayload {
        Impl *self;
        int64_t pos_us;
    };
    auto *payload = new SeekPayload{impl_.get(), std::max<int64_t>(0, position_us)};
    g_main_context_invoke_full(
        impl_->glib_ctx,
        G_PRIORITY_DEFAULT,
        [](gpointer data) -> gboolean {
            auto *p = static_cast<SeekPayload *>(data);
            if (p->self && p->self->bus_conn) {
                g_dbus_connection_emit_signal(
                    p->self->bus_conn,
                    nullptr,
                    kMprisObjectPath,
                    kMprisPlayerIface,
                    "Seeked",
                    g_variant_new("(x)", static_cast<gint64>(p->pos_us)),
                    nullptr
                );
            }
            return G_SOURCE_REMOVE;
        },
        payload,
        [](gpointer data) {
            delete static_cast<SeekPayload *>(data);
        }
    );
#else
    (void)position_us;
#endif
}

void LinuxMprisBridge::close() {
    if (!impl_ || impl_->closed.exchange(true)) return;
    impl_->running.store(false);
    impl_->lifetime.invalidate();
#if defined(__linux__) && defined(ZLAF_HAS_GIO)
    if (impl_->glib_loop) {
        g_main_loop_quit(impl_->glib_loop);
    }
    if (impl_->bus_thread.joinable()) {
        impl_->bus_thread.join();
    }
    if (impl_->glib_loop) {
        g_main_loop_unref(impl_->glib_loop);
        impl_->glib_loop = nullptr;
    }
    if (impl_->glib_ctx) {
        g_main_context_unref(impl_->glib_ctx);
        impl_->glib_ctx = nullptr;
    }
    if (!impl_->runtime_dir.empty()) {
        std::error_code ec;
        std::filesystem::remove_all(impl_->runtime_dir, ec);
        impl_->runtime_dir.clear();
    }
    impl_->staged_art_urls.clear();
#endif
}

} // namespace zlaf::studio::platform
