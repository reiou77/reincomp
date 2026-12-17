// One web view with the behaviour of host/bunker_view.cpp. It is either the
// Bunker pane (Pod Programs, located by the state file the launcher writes)
// or a page: the launcher's own page, or one of the game's UniWebView pages.
#pragma once
#include <gtk/gtk.h>
#include <webkit2/webkit2.h>

// Cookies and cache of the views that share one folder.
typedef struct {
    char *folder;
    WebKitWebsiteDataManager *data;
    WebKitWebContext *context;
} Profile;

typedef struct View View;
typedef void (*ViewEvent)(View *view, const char *event, const char *data, gpointer user);
typedef void (*ViewShown)(View *view, gboolean shown, gpointer user);
typedef void (*ViewToggle)(View *view, gpointer user);

struct View {
    WebKitWebView *web;
    GtkWidget *widget;
    Profile *profile;
    gboolean pane, visible, loaded, waiting, failed, external;
    gboolean software;          // this view already has compositing and WebGL disabled
    gboolean plain_errors;      // page: a failed load leaves the view as it is, for the game to answer
    guint timer, redraw, redraws;
    guint status;               // HTTP status of the document being loaded
    char *address, *origin;     // page: what to load, and the only origin it may show
    char *home, *path, *state;  // pane: launcher page, Pod Programs path, state file
    GHashTable *headers;
    ViewEvent event;            // page
    ViewShown shown;            // pane
    ViewToggle toggle;          // page: Ctrl+B or the toggle link
    gpointer user;
};

void view_init_renderer(void);
Profile *profile_open(const char *folder);

View *view_new_page(Profile *profile, ViewEvent event, ViewToggle toggle, gpointer user);
// HOME is the launcher's page for the running game, or NULL in the launcher's own window.
View *view_new_pane(Profile *profile, const char *state, const char *home, ViewShown shown, gpointer user);
void view_free(View *view);

void view_show(View *view, gboolean on);
void view_toggle(View *view);
void view_navigate(View *view, const char *url);
gboolean view_open_dashboard(View *view, const char *path);
void view_background(View *view, int red, int green, int blue, int alpha);
void view_header(View *view, const char *name, const char *value);
void view_clear_cache(View *view);
gboolean view_history(View *view, gboolean forward, gboolean move);
// Controller input at a point of the widget: see web_controller in host/.
enum { VIEW_PRESS, VIEW_MOVE, VIEW_RELEASE, VIEW_CANCEL, VIEW_SCROLL };
void view_pointer(View *view, int action, double x, double y, int scroll);

// Runs a program of the desktop without the bundle's environment.
void open_external(const char *uri);
gboolean ctrl_b(const GdkEventKey *event);
