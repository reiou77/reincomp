// What the starter (stub.c) sets so that the bundled libraries are found.
// It keeps the value a variable had under BUNDLE_ENV_SAVED<name>, and a
// program of the desktop started from here gets those values back.
#pragma once
#define BUNDLE_ENV_SAVED "BUNKER_WINDOW_HOST_"
#define WEBKIT_SHM "WEBKIT_DMABUF_RENDERER_FORCE_SHM"
static const char *const bundle_env[] = {
    "LD_LIBRARY_PATH", "GDK_BACKEND", WEBKIT_SHM, "GIO_MODULE_DIR", "GSETTINGS_SCHEMA_DIR", "GSETTINGS_BACKEND",
    "GDK_PIXBUF_MODULE_FILE", "GTK_MODULES", "GST_PLUGIN_SYSTEM_PATH_1_0", "GST_PLUGIN_PATH_1_0",
    "GST_REGISTRY_FORK", "GST_REGISTRY_1_0", 0};
