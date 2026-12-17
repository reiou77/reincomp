#include "view.h"
#include "bundle-env.h"
#include "json.h"
#include <dlfcn.h>
#include <libsoup/soup.h>
#include <stdio.h>

// Ctrl+B reaches the window before the page. A page that is handed the key
// some other way still closes through the link the app around it takes.
static const char toggle_script[] =
    "addEventListener('keydown', e => {"
    "  if (e.isTrusted && e.ctrlKey && !e.altKey && !e.shiftKey && e.code === 'KeyB') {"
    "    e.preventDefault(); e.stopImmediatePropagation();"
    "    if (!e.repeat) location.href = '/bunker/desktop-toggle';"
    "  }"
    "}, true);";
// Keep mouse Back on the same close path as B/Circle. WebKit would otherwise
// navigate its own history after the side-button release.
static const char back_script[] =
    "if (window === top) {"
    "  let backPressed = false;"
    "  for (const kind of ['mousedown','mouseup','auxclick']) {"
    "    addEventListener(kind, e => {"
    "      if (!e.isTrusted || e.button !== 3) return;"
    "      e.preventDefault(); e.stopImmediatePropagation();"
    "      if (kind === 'mousedown') backPressed = true;"
    "      if (kind === 'mouseup' && backPressed) {"
    "        backPressed = false;"
    "        location.href = '/bunker/desktop-toggle';"
    "      }"
    "    }, true);"
    "  }"
    "  addEventListener('blur', () => { backPressed = false; });"
    "}";

gboolean ctrl_b(const GdkEventKey *event) {
    // Keycode 56 is the B position, for layouts where that key types another letter.
    return (event->state & GDK_CONTROL_MASK) &&
           (gdk_keyval_to_lower(event->keyval) == GDK_KEY_b || event->hardware_keycode == 56);
}

void open_external(const char *uri) {
    char **env = g_get_environ();
    for (const char *const *name = bundle_env; *name; ++name) {
        char *saved = g_strconcat(BUNDLE_ENV_SAVED, *name, NULL);
        const char *value = g_environ_getenv(env, saved);
        env = value ? g_environ_setenv(env, *name, value, TRUE) : g_environ_unsetenv(env, *name);
        env = g_environ_unsetenv(env, saved);
        g_free(saved);
    }
    char *argv[] = {"xdg-open", (char *)uri, NULL};
    GError *error = NULL;
    if (!g_spawn_async("/", argv, env, G_SPAWN_SEARCH_PATH_FROM_ENVP | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL,
                       NULL, NULL, NULL, &error)) {
        fprintf(stderr, "Bunker view: could not open %s in a browser (%s).\n", uri, error->message);
        g_error_free(error);
    }
    g_strfreev(env);
}

// The web view asks where a download goes: logs.zip, a save export.
static gboolean download_destination(WebKitDownload *download, const char *suggested, gpointer unused) {
    WebKitWebView *web = webkit_download_get_web_view(download);
    GtkWidget *top = web ? gtk_widget_get_toplevel(GTK_WIDGET(web)) : NULL;
    GtkFileChooserNative *dialog = gtk_file_chooser_native_new("Save As", GTK_IS_WINDOW(top) ? GTK_WINDOW(top) : NULL,
                                                                GTK_FILE_CHOOSER_ACTION_SAVE, NULL, NULL);
    GtkFileChooser *chooser = GTK_FILE_CHOOSER(dialog);
    const char *folder = g_get_user_special_dir(G_USER_DIRECTORY_DOWNLOAD);
    gtk_file_chooser_set_current_folder(chooser, folder && g_file_test(folder, G_FILE_TEST_IS_DIR) ? folder : g_get_home_dir());
    gtk_file_chooser_set_current_name(chooser, suggested && *suggested ? suggested : "download");
    gtk_file_chooser_set_do_overwrite_confirmation(chooser, TRUE);
    char *path = gtk_native_dialog_run(GTK_NATIVE_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT ? gtk_file_chooser_get_filename(chooser) : NULL;
    g_object_unref(dialog);
    if (path) {
        webkit_download_set_allow_overwrite(download, TRUE);
        webkit_download_set_destination(download, path);
        g_free(path);
    } else webkit_download_cancel(download);
    return TRUE;
}
static void download_failed(WebKitDownload *download, GError *error, gpointer unused) {
    if (!g_error_matches(error, WEBKIT_DOWNLOAD_ERROR, WEBKIT_DOWNLOAD_ERROR_CANCELLED_BY_USER))
        fprintf(stderr, "Bunker view: download failed (%s).\n", error->message);
}
static void download_started(WebKitWebContext *context, WebKitDownload *download, gpointer unused) {
    g_signal_connect(download, "decide-destination", G_CALLBACK(download_destination), NULL);
    g_signal_connect(download, "failed", G_CALLBACK(download_failed), NULL);
}

Profile *profile_open(const char *folder) {
    static GHashTable *open;
    if (!open) open = g_hash_table_new(g_str_hash, g_str_equal);
    Profile *p = g_hash_table_lookup(open, folder);
    if (p) return p;
    p = g_new0(Profile, 1);
    p->folder = g_strdup(folder);
    g_mkdir_with_parents(folder, 0700);
    char *cache = g_build_filename(folder, "cache", NULL), *cookies = g_build_filename(folder, "cookies.sqlite", NULL);
    p->data = webkit_website_data_manager_new("base-data-directory", folder, "base-cache-directory", cache, NULL);
    p->context = webkit_web_context_new_with_website_data_manager(p->data);
    webkit_cookie_manager_set_persistent_storage(webkit_website_data_manager_get_cookie_manager(p->data), cookies,
                                                 WEBKIT_COOKIE_PERSISTENT_STORAGE_SQLITE);
    g_signal_connect(p->context, "download-started", G_CALLBACK(download_started), NULL);
    g_free(cache);
    g_free(cookies);
    g_hash_table_insert(open, p->folder, p);
    return p;
}

static gboolean web_address(const char *uri) { return g_str_has_prefix(uri, "https://") || g_str_has_prefix(uri, "http://"); }

// http://127.0.0.1:<port>/…, the only kind of address a page is given. Its end is returned.
static const char *loopback_origin(const char *uri) {
    static const char local[] = "http://127.0.0.1:";
    if (!g_str_has_prefix(uri, local)) return NULL;
    const char *p = uri + sizeof local - 1, *digits = p;
    while (g_ascii_isdigit(*p)) ++p;
    return p > digits && *p == '/' ? p + 1 : NULL;
}

// What the pane itself may show: the launcher and Pod Programs on this
// computer, and the notices it writes itself.
static gboolean local_address(const char *uri) {
    if (g_str_has_prefix(uri, "about:")) return TRUE;
    for (const char *const *host = (const char *const[]){"http://127.0.0.1", "http://localhost", "http://[::1]", NULL}; *host; ++host) {
        const size_t n = strlen(*host);
        if (!strncmp(uri, *host, n) && (uri[n] == ':' || uri[n] == '/' || !uri[n])) return TRUE;
    }
    return FALSE;
}

static void notify(View *v, const char *event, const char *data) {
    if (v->event) v->event(v, event, data ? data : "", v->user);
}

static void stop_timer(View *v) {
    if (v->timer) g_source_remove(v->timer);
    v->timer = 0;
}

static void load_address(View *v, const char *uri) {
    WebKitURIRequest *request = webkit_uri_request_new(uri);
    SoupMessageHeaders *headers = webkit_uri_request_get_http_headers(request);
    GHashTableIter each;
    gpointer name, value;
    g_hash_table_iter_init(&each, v->headers);
    while (headers && g_hash_table_iter_next(&each, &name, &value)) soup_message_headers_replace(headers, name, value);
    webkit_web_view_load_request(v->web, request);
    g_object_unref(request);
}

static void notice(View *v, const char *text) {
    char *escaped = g_markup_escape_text(text, -1);
    char *html = g_strconcat(
        "<!doctype html><meta charset=utf-8><body style=\"margin:0;height:100vh;display:flex;align-items:center;justify-content:center;"
        "background:#1b1a17;color:#dad4bb;font:18px sans-serif;text-align:center\"><div><p>", escaped,
        "</p><p style=\"opacity:.6\">Ctrl+B closes this.</p></div>", NULL);
    webkit_web_view_load_html(v->web, html, NULL);
    g_free(html);
    g_free(escaped);
}

typedef struct { WebKitWebView *web; char *uri; int left; } Opening;
static void cookie_added(GObject *manager, GAsyncResult *result, gpointer data) {
    Opening *o = data;
    webkit_cookie_manager_add_cookie_finish(WEBKIT_COOKIE_MANAGER(manager), result, NULL);
    if (--o->left) return;
    // The view may have been closed, or sent elsewhere, while the cookies were stored.
    View *v = g_object_get_data(G_OBJECT(o->web), "bunker-view");
    if (v && v->loaded && v->visible) webkit_web_view_load_uri(o->web, o->uri);
    g_object_unref(o->web);
    g_free(o->uri);
    g_free(o);
}

static gboolean load_again(gpointer data);
// Open the pages once the launcher says where they are; until then, say so and look again.
static void load(View *v) {
    if (v->loaded) return;
    if (!v->pane) {
        if (v->address) {
            v->loaded = TRUE;
            load_address(v, v->address);
        }
        return;
    }
    if (!v->visible) return;
    if (v->home && !*v->path) {
        char *uri = g_strconcat(v->home, "?game", NULL);
        v->loaded = TRUE;
        webkit_web_view_load_uri(v->web, uri);
        g_free(uri);
        return;
    }
    char *json = NULL;
    g_file_get_contents(v->state, &json, NULL, NULL);
    char *url = json_string(json, "url"), *token = json_string(json, "token"), *error = json_string(json, "error");
    if (*error) {
        stop_timer(v);
        notice(v, error);
    } else if (!*url || !*token) {
        if (!v->waiting) {
            v->waiting = TRUE;
            notice(v, "The Bunker is starting…");
        }
        if (!v->timer) v->timer = g_timeout_add(500, load_again, v);
    } else {
        stop_timer(v);
        const char *host = strstr(url, "//");
        host = host ? host + 2 : url;
        char *domain = g_strndup(host, strcspn(host, ":/")), *theme = json_string(json, "theme");
        Opening *o = g_new0(Opening, 1);
        o->web = g_object_ref(v->web);
        o->uri = g_strconcat(url, v->path, NULL);
        o->left = 2;
        WebKitCookieManager *cookies = webkit_website_data_manager_get_cookie_manager(v->profile->data);
        const struct { const char *name, *value; gboolean http_only; } wanted[] = {{"lunar_tools", token, TRUE}, {"lunar_theme", theme, FALSE}};
        for (int i = 0; i < 2; ++i) {
            SoupCookie *cookie = soup_cookie_new(wanted[i].name, wanted[i].value, domain, "/", -1);
            soup_cookie_set_http_only(cookie, wanted[i].http_only);
            soup_cookie_set_same_site_policy(cookie, SOUP_SAME_SITE_POLICY_STRICT);
            webkit_cookie_manager_add_cookie(cookies, cookie, NULL, cookie_added, o);
            soup_cookie_free(cookie);
        }
        v->loaded = TRUE;
        fprintf(stderr, "Bunker view: pages opened\n");
        g_free(domain);
        g_free(theme);
    }
    g_free(json);
    g_free(url);
    g_free(token);
    g_free(error);
}
static gboolean load_again(gpointer data) {
    View *v = data;
    v->timer = 0;
    load(v);
    return G_SOURCE_REMOVE;
}

// WebKit does not always ask for a redraw when a view that was hidden shows
// a new document: the part of the window that was already on screen kept the
// window's background until the X server asked for it again. So ask.
static gboolean redraw(gpointer data) {
    View *v = data;
    gtk_widget_queue_draw(v->widget);
    if (++v->redraws < 6) return G_SOURCE_CONTINUE;
    v->redraw = 0;
    return G_SOURCE_REMOVE;
}
static void redraw_soon(View *v) {
    v->redraws = 0;
    if (!v->redraw) v->redraw = g_timeout_add(200, redraw, v);
}

void view_show(View *v, gboolean on) {
    if (!on) {
        view_pointer(v, VIEW_CANCEL, 0, 0, 0);
        // The pane of a running game starts from the launcher's page each time.
        if (v->pane && v->home) {
            g_free(v->path);
            v->path = g_strdup("");
            v->loaded = v->waiting = FALSE;
        }
    }
    v->visible = on;
    gtk_widget_set_visible(v->widget, on);
    if (on) redraw_soon(v);
    if (on) load(v);
    else if (v->pane) stop_timer(v);
    if (!v->pane) return;
    if (v->shown) v->shown(v, on, v->user);
    fprintf(stderr, "Bunker view: %s\n", on ? "shown" : "hidden");
}

void view_toggle(View *v) { view_show(v, !v->visible); }

void view_navigate(View *v, const char *url) {
    const char *end = loopback_origin(url);
    if (!end) return;
    g_free(v->origin);
    g_free(v->address);
    v->origin = g_strndup(url, (gsize)(end - url));
    v->address = g_strdup(url);
    v->loaded = FALSE;
    load(v);
}

gboolean view_open_dashboard(View *v, const char *path) {
    if (*path != '/' || strstr(path, "//") || path[strspn(path, "/abcdefghijklmnopqrstuvwxyz")]) return FALSE;
    g_free(v->path);
    v->path = g_strdup(path);
    v->loaded = v->waiting = FALSE;
    view_show(v, TRUE);
    return TRUE;
}

void view_background(View *v, int red, int green, int blue, int alpha) {
    const GdkRGBA colour = {red / 255.0, green / 255.0, blue / 255.0, alpha ? 1 : 0};
    webkit_web_view_set_background_color(v->web, &colour);
}

void view_header(View *v, const char *name, const char *value) {
    if (!*name) return;
    if (*value) g_hash_table_replace(v->headers, g_strdup(name), g_strdup(value));
    else g_hash_table_remove(v->headers, name);
}

void view_clear_cache(View *v) {
    webkit_website_data_manager_clear(v->profile->data, WEBKIT_WEBSITE_DATA_DISK_CACHE | WEBKIT_WEBSITE_DATA_MEMORY_CACHE, 0, NULL, NULL, NULL);
}

gboolean view_history(View *v, gboolean forward, gboolean move) {
    const gboolean available = forward ? webkit_web_view_can_go_forward(v->web) : webkit_web_view_can_go_back(v->web);
    if (move && available) {
        if (forward) webkit_web_view_go_forward(v->web);
        else webkit_web_view_go_back(v->web);
    }
    return available;
}

// WebKitGTK has no input injection of its own. The controller acts as a
// mouse: the page sees a left button and a wheel where Windows sends a touch.
void view_pointer(View *v, int action, double x, double y, int scroll) {
    static View *held;
    static double held_x, held_y;
    const gboolean was = held == v;
    if (!was && (action == VIEW_CANCEL || action == VIEW_RELEASE || action == VIEW_MOVE)) return;
    if (action == VIEW_CANCEL) {x = held_x; y = held_y;}
    if (action == VIEW_CANCEL || action == VIEW_RELEASE) held = NULL;
    GdkWindow *window = gtk_widget_get_window(v->widget);
    if (!window || !gtk_widget_get_mapped(v->widget)) return;
    GdkDevice *pointer = gdk_seat_get_pointer(gdk_display_get_default_seat(gtk_widget_get_display(v->widget)));
    const guint32 time = (guint32)(g_get_monotonic_time() / 1000);
    const guint state = was ? GDK_BUTTON1_MASK : 0;
    int left = 0, top = 0;
    gdk_window_get_root_coords(window, 0, 0, &left, &top);
    // The pointer is taken to the point first, as a hand would move it.
    const GdkEventType kinds[] = {GDK_MOTION_NOTIFY, action == VIEW_PRESS ? GDK_BUTTON_PRESS : action == VIEW_SCROLL ? GDK_SCROLL :
                                  action == VIEW_MOVE ? GDK_NOTHING : GDK_BUTTON_RELEASE};
    for (int i = 0; i < 2; ++i) {
        if (kinds[i] == GDK_NOTHING) continue;
        GdkEvent *e = gdk_event_new(kinds[i]);
        e->any.window = g_object_ref(window);
        e->any.send_event = TRUE;
        gdk_event_set_device(e, pointer);
        if (kinds[i] == GDK_MOTION_NOTIFY) {
            e->motion.x = x; e->motion.y = y; e->motion.x_root = left + x; e->motion.y_root = top + y;
            e->motion.time = time; e->motion.state = state;
        } else if (kinds[i] == GDK_SCROLL) {
            e->scroll.x = x; e->scroll.y = y; e->scroll.x_root = left + x; e->scroll.y_root = top + y;
            e->scroll.time = time; e->scroll.state = state; e->scroll.direction = GDK_SCROLL_SMOOTH;
            e->scroll.delta_y = scroll / 40.0;  // WebKit scrolls 40 pixels for one step of a wheel
        } else {
            e->button.x = x; e->button.y = y; e->button.x_root = left + x; e->button.y_root = top + y;
            e->button.time = time; e->button.state = state; e->button.button = 1;
        }
        gtk_widget_event(v->widget, e);
        gdk_event_free(e);
    }
    if (action == VIEW_PRESS) held = v;
    if (held == v) {held_x = x; held_y = y;}
}

static void new_window(View *v, const char *uri, gboolean user) {
    // Windows opens a second browser window. Here a page of this computer
    // stays in the view, and anything else goes to the desktop's browser.
    if (v->pane ? local_address(uri) : v->origin && g_str_has_prefix(uri, v->origin)) webkit_web_view_load_uri(v->web, uri);
    else if (user && web_address(uri) && (v->pane || v->external)) open_external(uri);
}

static gboolean decide(WebKitWebView *web, WebKitPolicyDecision *decision, WebKitPolicyDecisionType type, gpointer data) {
    View *v = data;
    if (type == WEBKIT_POLICY_DECISION_TYPE_RESPONSE) {
        WebKitResponsePolicyDecision *answer = WEBKIT_RESPONSE_POLICY_DECISION(decision);
        WebKitURIResponse *response = webkit_response_policy_decision_get_response(answer);
        if (webkit_response_policy_decision_is_main_frame_main_resource(answer)) v->status = webkit_uri_response_get_status_code(response);
        SoupMessageHeaders *headers = webkit_uri_response_get_http_headers(response);
        char *disposition = NULL;
        if (headers) soup_message_headers_get_content_disposition(headers, &disposition, NULL);
        const gboolean attachment = disposition && !g_ascii_strcasecmp(disposition, "attachment");
        g_free(disposition);
        if (!attachment && webkit_response_policy_decision_is_mime_type_supported(answer)) return FALSE;
        webkit_policy_decision_download(decision);
        return TRUE;
    }
    WebKitNavigationAction *action = webkit_navigation_policy_decision_get_navigation_action(WEBKIT_NAVIGATION_POLICY_DECISION(decision));
    WebKitURIRequest *request = webkit_navigation_action_get_request(action);
    const char *uri = webkit_uri_request_get_uri(request);
    const gboolean user = webkit_navigation_action_is_user_gesture(action);
    if (type == WEBKIT_POLICY_DECISION_TYPE_NEW_WINDOW_ACTION) {
        webkit_policy_decision_ignore(decision);
        new_window(v, uri, user);
        return TRUE;
    }
    if (v->pane && v->home) {
        char *open = g_strconcat(v->home, "open/", NULL);
        const gboolean program = g_str_has_prefix(uri, open);
        g_free(open);
        if (program) {
            webkit_policy_decision_ignore(decision);
            char *path = g_strdup(uri + strlen(v->home) + 4);
            g_free(v->path);
            v->path = path;
            v->loaded = FALSE;
            load(v);
            return TRUE;
        }
    }
    if (g_str_has_suffix(uri, "/bunker/desktop-toggle")) {
        webkit_policy_decision_ignore(decision);
        if (!v->pane) {
            if (v->toggle) v->toggle(v, v->user);
        } else if (v->visible) view_show(v, FALSE);
        return TRUE;
    }
    if (!v->pane) {
        // The game pages use UniWebView links for actions such as Back and
        // Close. The Android bridge sends the complete URI to Unity.
        if (g_str_has_prefix(uri, "uniwebview://")) {
            webkit_policy_decision_ignore(decision);
            const char *source = webkit_web_view_get_uri(web);
            if (source && v->origin && g_str_has_prefix(source, v->origin)) notify(v, "MessageReceived", uri);
            return TRUE;
        }
        if (!v->origin || !g_str_has_prefix(uri, v->origin)) {
            webkit_policy_decision_ignore(decision);
            if (user && v->external && web_address(uri)) open_external(uri);
            return TRUE;
        }
        // The game's header fields go with every document of the origin. A
        // followed link is the one request this program does not start itself.
        if (g_hash_table_size(v->headers) && !g_strcmp0(webkit_uri_request_get_http_method(request), "GET") &&
            webkit_navigation_action_get_navigation_type(action) == WEBKIT_NAVIGATION_TYPE_LINK_CLICKED) {
            webkit_policy_decision_ignore(decision);
            load_address(v, uri);
            return TRUE;
        }
        return FALSE;
    }
    if (g_str_has_suffix(uri, "/bunker/close")) {
        // The pages' own Close is a link the app around them takes.
        webkit_policy_decision_ignore(decision);
        if (v->home && *v->path) {
            g_free(v->path);
            v->path = g_strdup("");
            v->loaded = FALSE;
            load(v);
        } else view_show(v, FALSE);
        return TRUE;
    }
    if (!local_address(uri)) {
        webkit_policy_decision_ignore(decision);
        if (user && web_address(uri)) open_external(uri);
        return TRUE;
    }
    return FALSE;
}

// alert(), confirm() and prompt(). WebKit's own dialog is titled with the
// page's address, which for the launcher's pages carries its access token.
static gboolean script_dialog(WebKitWebView *web, WebKitScriptDialog *asked, gpointer data) {
    const WebKitScriptDialogType type = webkit_script_dialog_get_dialog_type(asked);
    const gboolean alert = type == WEBKIT_SCRIPT_DIALOG_ALERT;
    GtkWidget *top = gtk_widget_get_toplevel(GTK_WIDGET(web));
    GtkWidget *dialog = gtk_message_dialog_new(GTK_IS_WINDOW(top) ? GTK_WINDOW(top) : NULL, GTK_DIALOG_MODAL,
                                               alert ? GTK_MESSAGE_INFO : GTK_MESSAGE_QUESTION, alert ? GTK_BUTTONS_OK : GTK_BUTTONS_OK_CANCEL,
                                               "%s", webkit_script_dialog_get_message(asked));
    gtk_window_set_title(GTK_WINDOW(dialog), "Bunker");
    gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_OK);
    GtkWidget *entry = NULL;
    if (type == WEBKIT_SCRIPT_DIALOG_PROMPT) {
        entry = gtk_entry_new();
        gtk_entry_set_text(GTK_ENTRY(entry), webkit_script_dialog_prompt_get_default_text(asked));
        gtk_entry_set_activates_default(GTK_ENTRY(entry), TRUE);
        gtk_container_add(GTK_CONTAINER(gtk_message_dialog_get_message_area(GTK_MESSAGE_DIALOG(dialog))), entry);
        gtk_widget_show(entry);
    }
    const gboolean accepted = gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_OK;
    if (type == WEBKIT_SCRIPT_DIALOG_PROMPT) {
        if (accepted) webkit_script_dialog_prompt_set_text(asked, gtk_entry_get_text(GTK_ENTRY(entry)));
    } else if (!alert) webkit_script_dialog_confirm_set_confirmed(asked, accepted);
    gtk_widget_destroy(dialog);
    return TRUE;
}

static GtkWidget *create(WebKitWebView *web, WebKitNavigationAction *action, gpointer data) {
    new_window(data, webkit_uri_request_get_uri(webkit_navigation_action_get_request(action)), webkit_navigation_action_is_user_gesture(action));
    return NULL;
}

static void load_changed(WebKitWebView *web, WebKitLoadEvent event, gpointer data) {
    View *v = data;
    const char *uri = webkit_web_view_get_uri(web);
    switch (event) {
    case WEBKIT_LOAD_STARTED: v->failed = FALSE; v->status = 0;  // fall through
    case WEBKIT_LOAD_REDIRECTED: notify(v, "PageStarted", uri); break;
    case WEBKIT_LOAD_FINISHED:
        if (v->visible) redraw_soon(v);
        notify(v, v->failed || v->status >= 400 ? "PageErrorReceived" : "PageFinished", uri); break;
    default: break;
    }
}
static gboolean load_failed(WebKitWebView *web, WebKitLoadEvent event, const char *uri, GError *error, gpointer data) {
    View *v = data;
    v->failed = TRUE;
    // WebKit's own error page would be reported as one more finished page.
    return v->plain_errors;
}

// The launcher, Pod Programs and the in-game pane can use different web
// processes. After a crash, start later views in 2D for this session too.
static gboolean fallback_2d;

void view_init_renderer(void) {
    // WebKit's DMA-BUF renderer can call into GLES in the UI process
    // before a view has settings, even with shared-memory buffers.
    const char *old = g_getenv(WEBKIT_NO_DMABUF);
    if (old) g_setenv(BUNDLE_ENV_SAVED WEBKIT_NO_DMABUF, old, TRUE);
    if (g_strcmp0(g_getenv("BUNKER_WINDOW_GPU"), "0") != 0) {
        void *gles = dlopen("libGLESv2.so.2", RTLD_NOW | RTLD_LOCAL);
        if (gles) {
            dlclose(gles);
            return;
        }
        fprintf(stderr, "Bunker view: using 2D because OpenGL ES is unavailable (%s).\n", dlerror());
    }
    fallback_2d = TRUE;
    g_setenv(WEBKIT_NO_DMABUF, "1", TRUE);
}

static void use_2d(View *v) {
    // Even a plain page can call glViewport through WebKit's compositor.
    // Disable WebGL as well so Archive previews cannot restart GL drawing.
    WebKitSettings *settings = webkit_web_view_get_settings(v->web);
    v->software = TRUE;
    webkit_settings_set_enable_webgl(settings, FALSE);
    webkit_settings_set_hardware_acceleration_policy(settings, WEBKIT_HARDWARE_ACCELERATION_POLICY_NEVER);
}

static void process_ended(WebKitWebView *web, WebKitWebProcessTerminationReason reason, gpointer data) {
    View *v = data;
    fprintf(stderr, "Bunker view: the web process stopped (%d).\n", (int)reason);
    stop_timer(v);
    v->loaded = v->waiting = FALSE;
    if (reason == WEBKIT_WEB_PROCESS_CRASHED && !v->software) {
        fallback_2d = TRUE;
        use_2d(v);
        fprintf(stderr, "Bunker view: retrying in 2D for this session.\n");
        // Let WebKit finish tearing down the process. Reopen our local
        // page with its headers or cookies, without replaying a form.
        v->timer = g_idle_add(load_again, v);
        return;
    }
    if (!v->pane) notify(v, "WebViewUnavailable", v->address);
}

static View *create_view(Profile *profile, gboolean pane) {
    View *v = g_new0(View, 1);
    v->profile = profile;
    v->pane = pane;
    v->headers = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    WebKitUserContentManager *content = webkit_user_content_manager_new();
    for (int i = 0; i < (pane ? 2 : 1); ++i) {
        WebKitUserScript *script = webkit_user_script_new(i ? back_script : toggle_script, WEBKIT_USER_CONTENT_INJECT_ALL_FRAMES,
                                                          WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START, NULL, NULL);
        webkit_user_content_manager_add_script(content, script);
        webkit_user_script_unref(script);
    }
    v->web = g_object_new(WEBKIT_TYPE_WEB_VIEW, "web-context", profile->context, "user-content-manager", content, NULL);
    g_object_unref(content);
    v->widget = GTK_WIDGET(v->web);
    g_object_ref_sink(v->widget);
    g_object_set_data(G_OBJECT(v->web), "bunker-view", v);
    WebKitSettings *settings = webkit_web_view_get_settings(v->web);
    webkit_settings_set_enable_developer_extras(settings, FALSE);
    if (fallback_2d) use_2d(v);
    g_signal_connect(v->web, "decide-policy", G_CALLBACK(decide), v);
    g_signal_connect(v->web, "create", G_CALLBACK(create), v);
    g_signal_connect(v->web, "script-dialog", G_CALLBACK(script_dialog), v);
    g_signal_connect(v->web, "load-changed", G_CALLBACK(load_changed), v);
    g_signal_connect(v->web, "load-failed", G_CALLBACK(load_failed), v);
    g_signal_connect(v->web, "web-process-terminated", G_CALLBACK(process_ended), v);
    return v;
}

View *view_new_page(Profile *profile, ViewEvent event, ViewToggle toggle, gpointer user) {
    View *v = create_view(profile, FALSE);
    v->event = event;
    v->toggle = toggle;
    v->user = user;
    return v;
}

View *view_new_pane(Profile *profile, const char *state, const char *home, ViewShown shown, gpointer user) {
    View *v = create_view(profile, TRUE);
    v->state = g_strdup(state);
    v->home = home && *home ? g_strdup(home) : NULL;
    v->path = g_strdup(v->home ? "" : "/");
    v->shown = shown;
    v->user = user;
    return v;
}

void view_free(View *v) {
    if (!v) return;
    view_pointer(v, VIEW_CANCEL, 0, 0, 0);
    stop_timer(v);
    if (v->redraw) g_source_remove(v->redraw);
    g_signal_handlers_disconnect_by_data(v->web, v);
    g_object_set_data(G_OBJECT(v->web), "bunker-view", NULL);
    gtk_widget_destroy(v->widget);
    g_object_unref(v->widget);
    g_hash_table_unref(v->headers);
    g_free(v->address); g_free(v->origin); g_free(v->home); g_free(v->path); g_free(v->state);
    g_free(v);
}
