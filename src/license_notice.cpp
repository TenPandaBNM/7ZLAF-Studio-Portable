#include "zlaf/zlaf_core.h"

extern "C" {

ZLAF_API const char *zlaf_license_notice(void) {
    return
        "Licences and third-party notices\n"
        "\n"
        "7ZLAF Studio first-party source code, scripts, documentation and original artwork: MIT License\n"
        "(Copyright (c) 2026 TenPandaBNM, AceHercules1196 and 7ZLAF Studio contributors; see LICENSE / licenses/LICENSE.txt).\n"
        "Caveat: the project MIT License covers first-party files only; bundled or dynamically linked\n"
        "third-party libraries (including Slint 1.x under Royalty-Free Desktop 2.0, and Qt 6 under GNU LGPL v3.0\n"
        "for optional -DZLAF_STUDIO_UI=qt builds only), operating-system/platform runtimes, and third-party\n"
        "online metadata or cover art remain governed by their own terms listed below.\n"
        "\n"
        "Third-party components:\n"
        "- Slint 1.x (Royalty-Free Desktop, Mobile, and Web Applications License 2.0; default Studio UI with\n"
        "  AboutSlint attribution; first-party code stays MIT).\n"
        "- XZ Utils liblzma 5.8.5 (statically linked) - 0BSD (Zero-Clause BSD).\n"
        "- lfreist/hwinfo 2.0.0 (statically linked) - MIT License.\n"
        "- PCI ID database (embedded data) - BSD-3-Clause option.\n"
        "- Qt 6 (optional -DZLAF_STUDIO_UI=qt builds only: Core, Gui, Widgets, Network, Svg and standard plugins;\n"
        "  dynamically linked, unmodified) - GNU LGPL version 3. Default Slint packages do not ship Qt libraries.\n"
        "  Where Qt 6 is bundled, you may replace the Qt shared libraries shipped with this program with your own\n"
        "  compatible builds. Qt includes further permissive third-party components (FreeType, HarfBuzz, PCRE2, zlib,\n"
        "  libpng, libjpeg-turbo, libwebp, libtiff and others) listed in the bundled Qt SPDX attribution files.\n"
        "  Qt 6 source: https://download.qt.io/official_releases/qt/\n"
        "- Operating-system and platform components (Windows APIs and Microsoft Visual C++ runtime, or Linux "
        "Wayland, ALSA and libcurl) are used under their own platform terms. The optional Windows Setup.exe may "
        "redistribute Microsoft's Visual C++ 2015-2022 Redistributable (x64) unmodified under Microsoft REDIST "
        "terms; that runtime is not MIT-licensed.\n"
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
