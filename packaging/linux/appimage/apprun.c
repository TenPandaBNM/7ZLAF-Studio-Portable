/* Native C11 AppRun launcher for 7ZLAF Studio x86_64 AppImage (MIT License).
 * Mirrors packaging/linux/appimage/AppRun without shipping a root shell script.
 */
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <libgen.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int is_dir(const char *path) {
    struct stat st;
    return path && stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static int is_sock(const char *path) {
    struct stat st;
    return path && stat(path, &st) == 0 && S_ISSOCK(st.st_mode);
}

static int is_nonempty_env(const char *name) {
    const char *val = getenv(name);
    return val && val[0] != '\0';
}

static int is_allowed_flag(const char *arg) {
    static const char *const kAllowed[] = {
        "--self-test",
        "--first-run-setup",
        "--no-glass",
        "--software-render",
        "--dump-screenshots",
        "--demo-track",
        "--test-library-folder",
    };
    for (size_t i = 0; i < sizeof(kAllowed) / sizeof(kAllowed[0]); ++i) {
        if (strcmp(arg, kAllowed[i]) == 0) {
            return 1;
        }
    }
    return 0;
}

int main(int argc, char **argv) {
    char self_buf[PATH_MAX];
    ssize_t n = readlink("/proc/self/exe", self_buf, sizeof(self_buf) - 1);
    if (n > 0) {
        self_buf[n] = '\0';
    } else if (argc > 0 && argv[0] && realpath(argv[0], self_buf) != NULL) {
        /* resolved via argv[0] */
    } else {
        fprintf(stderr, "Unable to resolve AppImage executable path.\n");
        return 1;
    }

    char dir_buf[PATH_MAX];
    if (strlen(self_buf) >= sizeof(dir_buf)) {
        fprintf(stderr, "AppImage executable path too long.\n");
        return 1;
    }
    strcpy(dir_buf, self_buf);
    char *app_dir = dirname(dir_buf);

    if (argc >= 2 && strcmp(argv[1], "--uninstall") == 0) {
        char uninstall_path[PATH_MAX];
        int written = snprintf(uninstall_path, sizeof(uninstall_path), "%s/usr/bin/7zlaf-studio-uninstall", app_dir);
        if (written < 0 || (size_t)written >= sizeof(uninstall_path)) {
            fprintf(stderr, "Uninstaller path too long.\n");
            return 1;
        }
        char **u_argv = calloc((size_t)argc, sizeof(char *));
        if (!u_argv) {
            fprintf(stderr, "Out of memory.\n");
            return 1;
        }
        u_argv[0] = uninstall_path;
        for (int i = 2; i < argc; ++i) {
            u_argv[i - 1] = argv[i];
        }
        u_argv[argc - 1] = NULL;
        execv(uninstall_path, u_argv);
        fprintf(stderr, "Failed to launch %s: %s\n", uninstall_path, strerror(errno));
        free(u_argv);
        return 127;
    }

    if (argc >= 2 && strcmp(argv[1], "--gamescope") == 0) {
        char **g_argv = calloc((size_t)argc + 4, sizeof(char *));
        if (!g_argv) {
            fprintf(stderr, "Out of memory.\n");
            return 1;
        }
        int k = 0;
        g_argv[k++] = (char *)"gamescope";
        g_argv[k++] = (char *)"--backend";
        g_argv[k++] = (char *)"wayland";
        g_argv[k++] = (char *)"--expose-wayland";
        g_argv[k++] = (char *)"--";
        g_argv[k++] = self_buf;
        for (int i = 2; i < argc; ++i) {
            g_argv[k++] = argv[i];
        }
        g_argv[k] = NULL;
        execvp("gamescope", g_argv);
        fprintf(stderr, "gamescope is not installed; install it or launch normally on a Wayland or X11 desktop.\n");
        free(g_argv);
        return 1;
    }

    char studio_path[PATH_MAX];
    int written = snprintf(studio_path, sizeof(studio_path), "%s/usr/bin/7zlaf-studio", app_dir);
    if (written < 0 || (size_t)written >= sizeof(studio_path)) {
        fprintf(stderr, "Studio executable path too long.\n");
        return 1;
    }

    char **s_argv = calloc((size_t)argc + 1, sizeof(char *));
    if (!s_argv) {
        fprintf(stderr, "Out of memory.\n");
        return 1;
    }
    int out_argc = 0;
    s_argv[out_argc++] = studio_path;
    for (int i = 1; i < argc; ++i) {
        const char *arg = argv[i];
        if (strcmp(arg, "--qt-preview") == 0) {
            continue;
        }
        if (strcmp(arg, "--classic") == 0) {
            fprintf(stderr, "This native C++23 Slint build does not support the retired Python/Tk classic UI.\n");
            free(s_argv);
            return 2;
        }
        if (arg[0] == '-') {
            if (!is_allowed_flag(arg)) {
                fprintf(stderr, "Unsupported launch option: %s\n", arg);
                free(s_argv);
                return 2;
            }
        }
        s_argv[out_argc++] = argv[i];
    }
    s_argv[out_argc] = NULL;

    int has_display = is_nonempty_env("WAYLAND_DISPLAY") ||
                      is_nonempty_env("WAYLAND_SOCKET") ||
                      is_nonempty_env("DISPLAY");
    if (!has_display) {
        const char *xdg = getenv("XDG_RUNTIME_DIR");
        if (xdg && xdg[0] != '\0') {
            char sock_path[PATH_MAX];
            int sw = snprintf(sock_path, sizeof(sock_path), "%s/wayland-0", xdg);
            if (sw > 0 && (size_t)sw < sizeof(sock_path) && is_sock(sock_path)) {
                has_display = 1;
            }
        }
    }
    if (!has_display) {
        fprintf(stderr, "7ZLAF Studio requires an active Wayland or X11 graphical session (WAYLAND_DISPLAY and DISPLAY are unset).\n");
        free(s_argv);
        return 1;
    }

    char lib_dir[PATH_MAX];
    int lw = snprintf(lib_dir, sizeof(lib_dir), "%s/usr/lib", app_dir);
    if (lw > 0 && (size_t)lw < sizeof(lib_dir) && is_dir(lib_dir)) {
        const char *old_ld = getenv("LD_LIBRARY_PATH");
        if (old_ld && old_ld[0] != '\0') {
            size_t len = strlen(lib_dir) + 1 + strlen(old_ld) + 1;
            char *new_ld = malloc(len);
            if (new_ld) {
                snprintf(new_ld, len, "%s:%s", lib_dir, old_ld);
                setenv("LD_LIBRARY_PATH", new_ld, 1);
                free(new_ld);
            }
        } else {
            setenv("LD_LIBRARY_PATH", lib_dir, 1);
        }
    }

    if (!is_nonempty_env("GDK_BACKEND")) {
        setenv("GDK_BACKEND", "wayland,x11", 1);
    }

    execv(studio_path, s_argv);
    fprintf(stderr, "Failed to launch %s: %s\n", studio_path, strerror(errno));
    free(s_argv);
    return 127;
}
