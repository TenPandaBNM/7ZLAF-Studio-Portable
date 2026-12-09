#include "zlaf/zlaf_core.h"

extern "C" {

ZLAF_API const char *zlaf_license_notice(void) {
    return
        "Licences and third-party notices\n"
        "\n"
        "7ZLAF Studio's own source code and artwork: a project licence has not been published yet; "
        "the third-party licences below do not grant any rights to 7ZLAF Studio's own code or assets.\n"
        "\n"
        "Third-party components in this build:\n"
        "- XZ Utils liblzma 5.8.1 (statically linked) - 0BSD (Zero-Clause BSD).\n"
        "- lfreist/hwinfo 2.0.0 (statically linked) - MIT License.\n"
        "- PCI ID database (embedded data) - BSD-3-Clause option.\n"
        "- Qt 6 (Core, Gui, Widgets, Network, Svg and standard plugins; dynamically linked, unmodified) - "
        "GNU LGPL version 3. You may replace the Qt shared libraries shipped with this program with your own "
        "compatible builds. Qt includes further permissive third-party components (FreeType, HarfBuzz, PCRE2, zlib, "
        "libpng, libjpeg-turbo, libwebp, libtiff and others) listed in the bundled Qt SPDX attribution files. "
        "Qt 6 source: https://download.qt.io/official_releases/qt/\n"
        "- Operating-system and platform components (Windows APIs and Microsoft Visual C++ runtime, or Linux "
        "Wayland, ALSA and libcurl) are used under their own platform terms.\n"
        "\n"
        "Optional online lookups (disabled unless you enable them) use MusicBrainz (core data CC0; other data "
        "CC BY-NC-SA), Cover Art Archive (images keep their own copyright), the Apple iTunes Search API and the "
        "CUETools database under their respective service terms. Fetched metadata and artwork are not licensed "
        "by 7ZLAF Studio.\n"
        "\n"
        "Full licence texts: the 'licenses' folder next to the program (Windows), "
        "/usr/share/licenses/7zlaf-studio or /app/share/licenses (Linux), or the 'View full licence texts' "
        "button in About.\n";
}

} // extern "C"
