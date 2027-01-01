/* cli_theme.h - PandaCo CLI theme: the 7ZLAF CLI DOS theme.
 *
 * Benjamin's instruction (30 Dec 2026): the PandaCo CLI is themed the
 * same way 7ZLAF's is. Palette, box glyphs and gating rules are taken
 * from 7ZLAF's own CLI (apps/cli/zlaf_cli.cpp, also Benjamin's project,
 * MIT) so the two tools feel like one family:
 *   - full-screen DOS shell: white text on blue (37;44), double-line
 *     box borders, yellow headings on blue, cyan selection bar
 *     (black on cyan, 1;30;46), grey status bar (1;30;47)
 *   - help text: bold yellow headings, bold cyan group labels,
 *     white-on-red error label, black-on-yellow warning label
 *   - colour only on a TTY, never when NO_COLOR is set or TERM=dumb;
 *     UTF-8 box glyphs fall back to ASCII (+, =, |) in other locales
 *   - shell window is 78 columns wide on terminals >= 80, centred
 */
#ifndef PANDACO_CLI_THEME_H
#define PANDACO_CLI_THEME_H

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <io.h>
#define PANDACO_ISATTY(fd) _isatty(fd)
#else
#include <unistd.h>
#define PANDACO_ISATTY(fd) isatty(fd)
#endif

typedef struct {
    bool colour;
    bool utf8;
    /* plain-text (help) styles */
    const char *reset, *bold, *dim, *red, *green, *yellow, *cyan, *body;
    const char *heading, *group, *panel, *panel_accent;
    const char *error_label, *warning_label, *status_bar;
    /* shell styles (on blue) */
    const char *blue, *blue_bold, *blue_yellow, *blue_cyan, *blue_dim;
    const char *blue_green, *blue_red, *sel, *status, *field;
    /* box glyphs */
    const char *tl, *tr, *bl, *br, *hline, *vline, *pointer, *check;
} pandaco_theme;

static inline pandaco_theme pandaco_theme_detect(void)
{
    pandaco_theme t;
    memset(&t, 0, sizeof t);
    const char *no_color = getenv("NO_COLOR");
    const char *term = getenv("TERM");
    t.colour = PANDACO_ISATTY(1) && !(no_color && *no_color) &&
               term && *term && strcmp(term, "dumb") != 0;
    const char *lang = getenv("LANG");
    t.utf8 = lang && (strstr(lang, "UTF-8") || strstr(lang, "utf8"));
    t.reset = t.bold = t.dim = t.red = t.green = t.yellow = t.cyan = t.body = "";
    t.heading = t.group = t.panel = t.panel_accent = "";
    t.error_label = t.warning_label = t.status_bar = "";
    t.blue = t.blue_bold = t.blue_yellow = t.blue_cyan = t.blue_dim = "";
    t.blue_green = t.blue_red = t.sel = t.status = t.field = "";
    if (t.colour) {
        t.reset = "\033[0m";  t.bold = "\033[1m";   t.dim = "\033[2m";
        t.red = "\033[1;31m"; t.green = "\033[1;32m";
        t.yellow = "\033[1;33m"; t.cyan = "\033[1;36m"; t.body = "\033[37m";
        t.heading = "\033[1;33m"; t.group = "\033[1;36m";
        t.panel = "\033[1;37;44m"; t.panel_accent = "\033[1;33;44m";
        t.error_label = "\033[1;37;41m"; t.warning_label = "\033[1;30;43m";
        t.status_bar = "\033[1;30;47m";
        t.blue = "\033[37;44m"; t.blue_bold = "\033[1;37;44m";
        t.blue_yellow = "\033[1;33;44m"; t.blue_cyan = "\033[1;36;44m";
        t.blue_dim = "\033[2;37;44m"; t.blue_green = "\033[1;32;44m";
        t.blue_red = "\033[1;31;44m"; t.sel = "\033[1;30;46m";
        t.status = "\033[1;30;47m"; t.field = "\033[30;47m";
    }
    if (t.utf8) {
        t.tl = "\xE2\x95\x94"; t.tr = "\xE2\x95\x97";
        t.bl = "\xE2\x95\x9A"; t.br = "\xE2\x95\x9D";
        t.hline = "\xE2\x95\x90"; t.vline = "\xE2\x95\x91";
        t.pointer = "\xE2\x96\xBA"; t.check = "\xE2\x88\x9A";
    } else {
        t.tl = t.tr = t.bl = t.br = "+";
        t.hline = "="; t.vline = "|"; t.pointer = ">"; t.check = "v";
    }
    return t;
}

#endif /* PANDACO_CLI_THEME_H */
