// Environment changes made by the starter (stub.c) and view_init_renderer.
// Keep each original value under BUNDLE_ENV_SAVED<name> so that desktop
// programs started from here get their own environment back.
#pragma once
#define BUNDLE_ENV_SAVED "BUNKER_WINDOW_HOST_"
#define WEBKIT_SHM "WEBKIT_DMABUF_RENDERER_FORCE_SHM"
#define WEBKIT_NO_DMABUF "WEBKIT_DISABLE_DMABUF_RENDERER"
static const char *const bundle_env[] = {
    "LD_LIBRARY_PATH", "GDK_BACKEND", WEBKIT_SHM, WEBKIT_NO_DMABUF, "GIO_MODULE_DIR", "GSETTINGS_SCHEMA_DIR", "GSETTINGS_BACKEND",
    "GDK_PIXBUF_MODULE_FILE", "GTK_MODULES", "GST_PLUGIN_SYSTEM_PATH_1_0", "GST_PLUGIN_PATH_1_0",
    "GST_REGISTRY_FORK", "GST_REGISTRY_1_0", 0};
