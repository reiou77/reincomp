// Starts bunker-window with the WebKitGTK bundled beside it. This program is
// linked statically: it must run where the bundle's libraries are not installed.
//
// WebKit looks for its helper programs in a folder fixed when it was built.
// bundle_webkit.py rewrites that to a path of the same length under the
// current folder, so the window runs with the bundle as its current folder.
#include "bundle-env.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void set(const char *name, const char *value) {
    char saved[128];
    const char *old = getenv(name);
    snprintf(saved, sizeof saved, BUNDLE_ENV_SAVED "%s", name);
    if (old) setenv(saved, old, 1);
    if (value) setenv(name, value, 1);
    else unsetenv(name);
}

static char *absolute(char *path) {
    static char cwd[PATH_MAX];
    if (*path == '/' || (!*cwd && !getcwd(cwd, sizeof cwd))) return path;
    char *full = malloc(strlen(cwd) + strlen(path) + 2);
    sprintf(full, "%s/%s", cwd, path);
    return full;
}

int main(int argc, char **argv) {
    char self[PATH_MAX], path[PATH_MAX + 64], libraries[2 * PATH_MAX + 64];
    const ssize_t length = readlink("/proc/self/exe", self, sizeof self - 1);
    if (length <= 0) {
        fprintf(stderr, "Bunker window: could not find its own folder.\n");
        return 1;
    }
    self[length] = 0;
    *strrchr(self, '/') = 0;
    // The folder changes below, so the paths given are made whole first.
    if (argc > 1 && strncmp(argv[1], "--", 2)) argv[1] = absolute(argv[1]);
    for (int i = 1; i + 1 < argc; ++i)
        if (!strcmp(argv[i], "--data") || !strcmp(argv[i], "--state") || !strcmp(argv[i], "--socket")) argv[i + 1] = absolute(argv[i + 1]);
    const char *old = getenv("LD_LIBRARY_PATH");
    snprintf(libraries, sizeof libraries, "%s/webkit/lib%s%s", self, old && *old ? ":" : "", old && *old ? old : "");
    set("LD_LIBRARY_PATH", libraries);
    // The game runs on X11 (XWayland on a Wayland desktop), and the view sits over its window.
    set("GDK_BACKEND", "x11");
    // WebKit can see a DRM node but fail to allocate a GBM buffer on it.
    // The page then loads behind a blank window. Share the rendered frames
    // through memory, keeping WebGL and compositing available in both views.
    const char *shm = getenv(WEBKIT_SHM);
    set(WEBKIT_SHM, shm ? shm : "1");
    snprintf(path, sizeof path, "%s/webkit/lib/gio/modules", self);
    set("GIO_MODULE_DIR", path);
    snprintf(path, sizeof path, "%s/webkit/share/glib-2.0/schemas", self);
    set("GSETTINGS_SCHEMA_DIR", path);
    set("GSETTINGS_BACKEND", "memory");
    snprintf(path, sizeof path, "%s/webkit/lib/gdk-pixbuf/loaders.cache", self);
    set("GDK_PIXBUF_MODULE_FILE", path);
    // The desktop's GTK modules and GStreamer plugins were built for its own libraries.
    set("GTK_MODULES", NULL);
    snprintf(path, sizeof path, "%s/webkit/lib/gstreamer-1.0", self);
    set("GST_PLUGIN_SYSTEM_PATH_1_0", path);
    set("GST_PLUGIN_PATH_1_0", NULL);
    // Discover this small curated set in process. A scanner from the
    // desktop may be absent or may use an incompatible GStreamer ABI.
    set("GST_REGISTRY_FORK", "no");
    // Do not rewrite the desktop's plugin registry with our shorter list.
    const char *cache = getenv("XDG_CACHE_HOME"), *home = getenv("HOME");
    if (cache && *cache == '/')
        snprintf(path, sizeof path, "%s/bunker/gstreamer-1.0.bin", cache);
    else if (home && *home == '/')
        snprintf(path, sizeof path, "%s/.cache/bunker/gstreamer-1.0.bin", home);
    else
        path[0] = 0;
    if (*path) set("GST_REGISTRY_1_0", path);
    snprintf(path, sizeof path, "%s/webkit", self);
    if (chdir(path)) {
        fprintf(stderr, "Bunker window: its web view folder is missing: %s\n", path);
        return 1;
    }
    argv[0] = "bin/bunker-window";
    execv(argv[0], argv);
    perror("Bunker window: could not start its web view");
    return 1;
}
