// The Bunker pane and the game's own pages, shown over the running game.
// As on Windows, they are in the game's window: they share one window, made a
// child of the game's X11 window (XReparentWindow) at its top left and kept at
// its size, cut to the shape of what is showing so that the rest of the game
// stays visible and clickable. Being the game's child, it moves, hides and
// stacks with the game, under a window manager, XWayland or gamescope alike.
// The pane and a page take the keyboard when they show or are clicked, as
// WebView2 does on Windows; Escape in a page hands it back to the game, which
// takes it as Back (an `escape` line), and a click on the game beside a page
// hands it back too.
#include "game.h"
#include "json.h"
#include "pad.h"
#include "../../native_player/desktop-cursor.h"
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <errno.h>
#include <fcntl.h>
#include <gdk/gdkx.h>
#include <glib-unix.h>
#include <signal.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

typedef struct {
    char *id;
    View *view;
    int x, y, w, h, vw, vh;  // the frame, in the Unity screen size it was given for
    gboolean shown, opaque;
} Page;

typedef struct {
    int fd;
    guint watch;
    GString *input;
} Client;

static struct {
    const char *data, *state, *home;
    void (*attached)(void);
    Display *x;
    Window root, window;
    int gx, gy, gw, gh;  // the game's client area on the screen, in pixels
    gboolean viewable;
    pid_t pid;
    guint finder, tracker, release;
    gint64 since;
    GtkWidget *overlay, *fixed, *ring;
    View *pane;
    GHashTable *pages;
    int screen_w, screen_h;
    GPtrArray *clients;
    guint held_key;
    gboolean play_ring;  // the game's controller ring is showing (a `ring` line)
    Window parent;       // the game window the overlay is a child of
    gboolean trapped;    // X errors on windows the game's took with it are not this program's end
    guint pointer;       // watching for a click on the game while a page has the keyboard
    gboolean hide_ring, keep_ring, remote_profile, cursor_loaded;
    unsigned cursor_revision;
    GdkCursor *cursor;
    gboolean pressed;    // the button was down at the last look
} g;

static void update(void);
static void toggle(void);
static void pads_open(void);
static void pads_close(void);

static void send_line(const char *format, ...) G_GNUC_PRINTF(1, 2);
static void send_line(const char *format, ...) {
    va_list args;
    va_start(args, format);
    char *line = g_strdup_vprintf(format, args);
    va_end(args);
    g_strdelimit(line, "\r\n", ' ');
    const size_t length = strlen(line);
    line[length] = '\n';  // over the terminator: the length is sent, not a string
    for (guint i = 0; g.clients && i < g.clients->len; ++i) {
        Client *c = g.clients->pdata[i];
        // A game that stopped reading loses the line, not this program.
        if (send(c->fd, line, length + 1, MSG_NOSIGNAL | MSG_DONTWAIT) < 0 && errno != EAGAIN)
            fprintf(stderr, "Bunker view: the game did not take a message (%s).\n", g_strerror(errno));
    }
    g_free(line);
}

// --- the game's X11 window ---

static Atom atom(const char *name) { return XInternAtom(g.x, name, False); }

static void *property(Window w, Atom name, Atom type, unsigned long *count) {
    Atom actual;
    int format;
    unsigned long after, items = 0;
    unsigned char *data = NULL;
    GdkDisplay *display = gdk_display_get_default();
    gdk_x11_display_error_trap_push(display);
    const int result = XGetWindowProperty(g.x, w, name, 0, 4096, False, type, &actual, &format, &items, &after, &data);
    if (gdk_x11_display_error_trap_pop(display) || result != Success || !items) {
        if (data) XFree(data);
        return NULL;
    }
    if (count) *count = items;
    return data;
}

static pid_t window_pid(Window w) {
    long *value = property(w, atom("_NET_WM_PID"), XA_CARDINAL, NULL);
    const pid_t pid = value ? (pid_t)*value : 0;
    if (value) XFree(value);
    return pid;
}

// The game may be started through a script or a wrapper of the desktop.
static gboolean descends(pid_t pid, pid_t ancestor) {
    for (int depth = 0; pid > 1 && depth < 16; ++depth) {
        if (pid == ancestor) return TRUE;
        char path[64], *stat = NULL;
        g_snprintf(path, sizeof path, "/proc/%d/stat", (int)pid);
        if (!g_file_get_contents(path, &stat, NULL, NULL)) return FALSE;
        const char *after = strrchr(stat, ')');
        int parent = 0;
        if (!after || sscanf(after + 1, " %*c %d", &parent) != 1) parent = 0;
        g_free(stat);
        pid = parent;
    }
    return FALSE;
}

static gboolean mentions_game(const char *text) {
    char *lower = g_ascii_strdown(text ? text : "", -1);
    const gboolean match = strstr(lower, "reincarnation") != NULL;
    g_free(lower);
    return match;
}

static gboolean named(Window w) {
    XClassHint hint = {0};
    GdkDisplay *display = gdk_display_get_default();
    gdk_x11_display_error_trap_push(display);
    const Status known = XGetClassHint(g.x, w, &hint);
    gdk_x11_display_error_trap_pop_ignored(display);
    gboolean match = known && (mentions_game(hint.res_name) || mentions_game(hint.res_class));
    if (hint.res_name) XFree(hint.res_name);
    if (hint.res_class) XFree(hint.res_class);
    const char *const names[] = {"_NET_WM_NAME", "WM_NAME"};
    for (int i = 0; i < 2 && !match; ++i) {
        char *text = property(w, atom(names[i]), AnyPropertyType, NULL);
        match = mentions_game(text);
        if (text) XFree(text);
    }
    return match;
}

// A window manager wraps each window in a frame of its own. The window the
// program made is the one that carries WM_STATE.
static Window client_of(Window w, int depth) {
    void *state = property(w, atom("WM_STATE"), AnyPropertyType, NULL);
    if (state) {
        XFree(state);
        return w;
    }
    Window root, parent, *children = NULL, found = None;
    unsigned count = 0;
    GdkDisplay *display = gdk_display_get_default();
    gdk_x11_display_error_trap_push(display);
    const Status listed = depth ? XQueryTree(g.x, w, &root, &parent, &children, &count) : 0;
    gdk_x11_display_error_trap_pop_ignored(display);
    for (unsigned i = count; listed && i-- && !found;) found = client_of(children[i], depth - 1);
    if (children) XFree(children);
    return found;
}

static Window find_game(gboolean by_name) {
    unsigned long count = 0;
    Window *list = property(g.root, atom("_NET_CLIENT_LIST"), XA_WINDOW, &count), *tree = NULL;
    if (!list) {
        Window root, parent;
        unsigned children = 0;
        if (XQueryTree(g.x, g.root, &root, &parent, &tree, &children)) count = children;
    }
    Window best = None;
    long best_area = 0;
    GdkDisplay *display = gdk_display_get_default();
    for (unsigned long i = 0; i < count; ++i) {
        Window w = list ? list[i] : tree[i];
        if (!list) {
            Window client = client_of(w, 2);
            if (client) w = client;
        }
        XWindowAttributes a;
        gdk_x11_display_error_trap_push(display);
        const Status known = XGetWindowAttributes(g.x, w, &a);
        if (gdk_x11_display_error_trap_pop(display) || !known || a.map_state != IsViewable || a.class != InputOutput) continue;
        const pid_t pid = window_pid(w);
        if (pid == getpid()) continue;
        if (!(pid && descends(pid, g.pid)) && !(by_name && named(w))) continue;
        const long area = (long)a.width * a.height;
        if (area > best_area) {best = w; best_area = area;}
    }
    if (list) XFree(list);
    if (tree) XFree(tree);
    return best;
}

// False when the window is gone.
static gboolean measure(void) {
    XWindowAttributes a;
    Window child;
    int x = 0, y = 0;
    GdkDisplay *display = gdk_display_get_default();
    gdk_x11_display_error_trap_push(display);
    const gboolean known = XGetWindowAttributes(g.x, g.window, &a) && XTranslateCoordinates(g.x, g.window, g.root, 0, 0, &x, &y, &child);
    if (gdk_x11_display_error_trap_pop(display) || !known) return FALSE;
    g.gx = x; g.gy = y; g.gw = a.width; g.gh = a.height;
    g.viewable = a.map_state == IsViewable;
    return TRUE;
}

static void focus_game(void) {
    if (!g.window) return;
    XEvent e = {0};
    e.xclient.type = ClientMessage;
    e.xclient.window = g.window;
    e.xclient.message_type = atom("_NET_ACTIVE_WINDOW");
    e.xclient.format = 32;
    e.xclient.data.l[0] = 2;  // as a pager: the request is not weighed against the user's last input
    e.xclient.data.l[1] = g.overlay && gtk_widget_get_window(g.overlay) ? gdk_x11_get_server_time(gtk_widget_get_window(g.overlay)) : CurrentTime;
    GdkDisplay *display = gdk_display_get_default();
    gdk_x11_display_error_trap_push(display);
    XSendEvent(g.x, g.root, False, SubstructureNotifyMask | SubstructureRedirectMask, &e);
    XFlush(g.x);
    gdk_x11_display_error_trap_pop_ignored(display);
}

// --- the window over the game ---

static int scale(void) { return g.overlay ? MAX(1, gtk_widget_get_scale_factor(g.overlay)) : 1; }

static Window overlay_xid(void) {
    return g.overlay && gtk_widget_get_realized(g.overlay) ? GDK_WINDOW_XID(gtk_widget_get_window(g.overlay)) : None;
}

// Put the overlay in the game's window, at its top left. A window manager
// leaves it alone: it is no longer a window of the screen's but the game's.
static void embed(void) {
    const Window xid = overlay_xid();
    if (!xid || !g.window || g.parent == g.window) return;
    GdkDisplay *display = gdk_display_get_default();
    gdk_x11_display_error_trap_push(display);
    XReparentWindow(g.x, xid, g.window, 0, 0);
    XSync(g.x, False);
    if (gdk_x11_display_error_trap_pop(display)) return;
    g.parent = g.window;
    // The game's window can go at any moment, and the overlay with it, while
    // GTK or WebKit still asks things of it (a cursor, a focus): an X error
    // that would end the program. While embedded, errors no one else traps
    // are let go; lose_overlay ends this.
    if (!g.trapped) gdk_x11_display_error_trap_push(display);
    g.trapped = TRUE;
}

// The overlay takes key events only while it has the keyboard. X gives a key
// to the window under the pointer when it lies in the window that has the
// keyboard: with the game's, a key over a page must pass on to the game.
static void select_keys(gboolean on) {
    if (!g.overlay || !gtk_widget_get_realized(g.overlay)) return;
    GdkWindow *window = gtk_widget_get_window(g.overlay);
    const GdkEventMask keys = GDK_KEY_PRESS_MASK | GDK_KEY_RELEASE_MASK, now = gdk_window_get_events(window);
    gdk_window_set_events(window, on ? now | keys : now & ~keys);
}

// Whether the X keyboard focus is in WINDOW or a window in it.
static gboolean focus_in(Window window) {
    if (!window) return FALSE;
    Window focus = None;
    int revert;
    GdkDisplay *display = gdk_display_get_default();
    gdk_x11_display_error_trap_push(display);
    XGetInputFocus(g.x, &focus, &revert);
    for (int depth = 0; focus > PointerRoot && focus != window && depth < 8; ++depth) {
        Window root, parent = None, *children = NULL;
        unsigned count = 0;
        if (!XQueryTree(g.x, focus, &root, &parent, &children, &count)) parent = None;
        if (children) XFree(children);
        focus = parent;
    }
    gdk_x11_display_error_trap_pop_ignored(display);
    return focus == window;
}
// The overlay has the keyboard (GTK gives it to the window or to a child of its own).
static gboolean has_keys(void) { return focus_in(overlay_xid()); }

static gboolean watch_pointer(gpointer unused);
// The keyboard to the overlay, and to WIDGET in it (a page, the pane).
static void give_keys(GtkWidget *widget) {
    const Window xid = overlay_xid();
    if (!xid || !gtk_widget_get_visible(g.overlay)) return;
    select_keys(TRUE);
    GdkDisplay *display = gdk_display_get_default();
    gdk_x11_display_error_trap_push(display);
    XSetInputFocus(g.x, xid, RevertToParent, CurrentTime);
    XSync(g.x, False);
    gdk_x11_display_error_trap_pop_ignored(display);
    if (widget) gtk_widget_grab_focus(widget);
    g.pressed = TRUE;  // the click that gave it is not a click beside the page
    if (!g.pointer) g.pointer = g_timeout_add(30, watch_pointer, NULL);
}

// The keyboard back to the game, when the overlay has it.
static void return_keys(void) {
    select_keys(FALSE);
    if (!g.window || !has_keys()) return;
    GdkDisplay *display = gdk_display_get_default();
    gdk_x11_display_error_trap_push(display);
    XSetInputFocus(g.x, g.window, RevertToParent, CurrentTime);
    XSync(g.x, False);
    gdk_x11_display_error_trap_pop_ignored(display);
}

// A page's frame in the overlay: the game gives it in Unity screen pixels.
static GdkRectangle frame(const Page *p) {
    const int s = scale(), width = MAX(1, g.gw / s), height = MAX(1, g.gh / s);
    const double fx = (double)g.gw / s / p->vw, fy = (double)g.gh / s / p->vh;
    int left = (int)(p->x * fx + .5), top = (int)(p->y * fy + .5);
    int right = (int)((p->x + p->w) * fx + .5), bottom = (int)((p->y + p->h) * fy + .5);
    left = CLAMP(left, 0, width - 1); top = CLAMP(top, 0, height - 1);
    right = CLAMP(right, left + 1, width); bottom = CLAMP(bottom, top + 1, height);
    return (GdkRectangle){left, top, right - left, bottom - top};
}

static void place_page(Page *p) {
    const GdkRectangle r = frame(p);
    gtk_widget_set_size_request(p->view->widget, r.width, r.height);
    gtk_fixed_move(GTK_FIXED(g.fixed), p->view->widget, r.x, r.y);
}

// While a page has the keyboard, a click on the game beside it is the game's
// keyboard again: the game's window gets the click, and nothing tells this
// program of it, so the pointer is looked at.
static gboolean watch_pointer(gpointer unused) {
    if (!has_keys() || (g.pane && g.pane->visible)) {
        g.pointer = 0;
        return G_SOURCE_REMOVE;
    }
    Window root, child;
    int rx, ry, x, y;
    unsigned mask = 0;
    GdkDisplay *display = gdk_display_get_default();
    gdk_x11_display_error_trap_push(display);
    const Bool same = XQueryPointer(g.x, g.window, &root, &child, &rx, &ry, &x, &y, &mask);
    gdk_x11_display_error_trap_pop_ignored(display);
    const gboolean down = (mask & (Button1Mask | Button2Mask | Button3Mask)) != 0;
    if (same && down && !g.pressed && x >= 0 && y >= 0 && x < g.gw && y < g.gh) {
        const int s = scale();
        gboolean on_page = FALSE;
        GHashTableIter each;
        gpointer value;
        g_hash_table_iter_init(&each, g.pages);
        while (g_hash_table_iter_next(&each, NULL, &value) && !on_page) {
            const Page *p = value;
            const GdkRectangle r = frame(p);
            on_page = p->view->visible && x / s >= r.x && x / s < r.x + r.width && y / s >= r.y && y / s < r.y + r.height;
        }
        if (!on_page) return_keys();
    }
    g.pressed = down;
    return G_SOURCE_CONTINUE;
}


static gboolean key_released(gpointer unused) {
    char keys[32];
    XQueryKeymap(g.x, keys);
    if (g.held_key && (keys[g.held_key / 8] & (1 << (g.held_key % 8)))) return G_SOURCE_CONTINUE;
    g.held_key = 0;
    g.release = 0;
    return G_SOURCE_REMOVE;
}
// Ctrl+B closes the pane on the first press only. The press that opened it
// in the game is still down when the keyboard arrives here, and repeats.
static void hold_key(guint code) {
    g.held_key = code;
    if (!g.release) g.release = g_timeout_add(50, key_released, NULL);
}
static gboolean overlay_key(GtkWidget *overlay, GdkEventKey *event, gpointer unused) {
    // Escape is the game's Back. A page of the game's has no Back of its own:
    // the keyboard goes back to the game, which is told of the press.
    if (event->keyval == GDK_KEY_Escape && !(g.pane && g.pane->visible)) {
        if (event->type == GDK_KEY_PRESS && g.held_key != event->hardware_keycode) {
            hold_key(event->hardware_keycode);
            return_keys();
            send_line("escape");
        }
        return TRUE;
    }
    if (!ctrl_b(event)) return FALSE;
    if (event->type == GDK_KEY_PRESS && g.held_key != event->hardware_keycode) {
        hold_key(event->hardware_keycode);
        // From a page of the game's the shortcut opens the pane, as it does from the game.
        if (g.pane && g.pane->visible) view_show(g.pane, FALSE);
        else toggle();
    }
    return TRUE;
}

static gboolean pages_keys(GtkWidget *overlay, GdkEventFocus *event, gpointer unused) {
    // While the overlay has the keyboard the game is still the window in use: it is told, as Unity is not.
    send_line("keys %d", event->in ? 1 : 0);
    if (!event->in) select_keys(FALSE);
    return FALSE;
}
static gboolean page_pressed(GtkWidget *widget, GdkEventButton *event, gpointer unused) {
    if (!has_keys() || !gtk_widget_has_focus(widget)) give_keys(widget);
    return FALSE;
}

static void ensure_overlay(void) {
    if (g.overlay) {
        embed();
        return;
    }
    g.overlay = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    GtkWindow *window = GTK_WINDOW(g.overlay);
    gtk_window_set_title(window, "Bunker");
    gtk_window_set_decorated(window, FALSE);
    gtk_window_set_skip_taskbar_hint(window, TRUE);
    gtk_window_set_skip_pager_hint(window, TRUE);
    gtk_window_set_gravity(window, GDK_GRAVITY_STATIC);
    gtk_window_set_focus_on_map(window, FALSE);
    // The position is this program's to choose, as a user's would be.
    GdkGeometry least = {.min_width = 1, .min_height = 1};
    gtk_window_set_geometry_hints(window, NULL, &least, GDK_HINT_MIN_SIZE | GDK_HINT_USER_POS | GDK_HINT_USER_SIZE);
    g.fixed = gtk_fixed_new();
    gtk_container_add(GTK_CONTAINER(g.overlay), g.fixed);
    gtk_widget_show(g.fixed);
    g_signal_connect(g.overlay, "key-press-event", G_CALLBACK(overlay_key), NULL);
    g_signal_connect(g.overlay, "key-release-event", G_CALLBACK(overlay_key), NULL);
    g_signal_connect(g.overlay, "focus-in-event", G_CALLBACK(pages_keys), NULL);
    g_signal_connect(g.overlay, "focus-out-event", G_CALLBACK(pages_keys), NULL);
    g_signal_connect(g.overlay, "delete-event", G_CALLBACK(gtk_true), NULL);
    gtk_widget_realize(g.overlay);
    gdk_window_set_override_redirect(gtk_widget_get_window(g.overlay), TRUE);
    select_keys(FALSE);
    // A window made again after the game's went (and took this one with it) takes back the pane and pages.
    if (g.pane) gtk_fixed_put(GTK_FIXED(g.fixed), g.pane->widget, 0, 0);
    GHashTableIter each;
    gpointer value;
    g_hash_table_iter_init(&each, g.pages);
    while (g_hash_table_iter_next(&each, NULL, &value)) {
        Page *p = value;
        gtk_fixed_put(GTK_FIXED(g.fixed), p->view->widget, 0, 0);
        place_page(p);
    }
    embed();
}

// The game's window went, and the overlay, its child, went with it: X destroys
// a window's children with it. Before GTK hears of it, the pane and the pages
// are taken out, so that they live on for the game's next window.
static void lose_overlay(void) {
    GdkDisplay *display = gdk_display_get_default();
    gdk_x11_display_error_trap_push(display);
    if (g.pane && gtk_widget_get_parent(g.pane->widget)) gtk_container_remove(GTK_CONTAINER(g.fixed), g.pane->widget);
    GHashTableIter each;
    gpointer value;
    g_hash_table_iter_init(&each, g.pages);
    while (g_hash_table_iter_next(&each, NULL, &value)) {
        Page *p = value;
        if (gtk_widget_get_parent(p->view->widget)) gtk_container_remove(GTK_CONTAINER(g.fixed), p->view->widget);
    }
    GtkWidget *overlay = g.overlay;
    g.overlay = g.fixed = NULL;
    g.parent = None;
    gtk_widget_destroy(overlay);
    XSync(g.x, False);
    gdk_x11_display_error_trap_pop_ignored(display);
    if (g.trapped) gdk_x11_display_error_trap_pop_ignored(display);
    g.trapped = FALSE;
    fprintf(stderr, "Bunker view: the game's window closed with the view in it.\n");
}

static void layout(void) {
    const int s = scale(), width = MAX(1, g.gw / s), height = MAX(1, g.gh / s);
    if (g.pane) gtk_widget_set_size_request(g.pane->widget, width, height);
    GHashTableIter each;
    gpointer page;
    g_hash_table_iter_init(&each, g.pages);
    while (g_hash_table_iter_next(&each, NULL, &page)) place_page(page);
    gtk_window_move(GTK_WINDOW(g.overlay), 0, 0);
    gtk_window_resize(GTK_WINDOW(g.overlay), width, height);
}

// Show the window when it has something to show, in the shape of that.
static void update(void) {
    if (!g.overlay) return;
    const gboolean pane = g.pane && g.pane->visible;
    cairo_region_t *region = cairo_region_create();
    GHashTableIter each;
    gpointer value;
    g_hash_table_iter_init(&each, g.pages);
    while (g_hash_table_iter_next(&each, NULL, &value)) {
        Page *p = value;
        const GdkRectangle r = frame(p);
        if (p->view->visible) cairo_region_union_rectangle(region, &r);
    }
    if (!g.window || !g.viewable || (!pane && cairo_region_is_empty(region))) {
        gtk_widget_hide(g.overlay);
        if (g.ring && (!g.play_ring || !g.window || !g.viewable)) gtk_widget_hide(g.ring);
    } else {
        embed();
        layout();
        gtk_widget_show(g.overlay);
        gdk_window_shape_combine_region(gtk_widget_get_window(g.overlay), pane ? NULL : region, 0, 0);
        const int s = scale();
        gdk_window_move_resize(gtk_widget_get_window(g.overlay), 0, 0, MAX(1, g.gw / s), MAX(1, g.gh / s));
    }
    cairo_region_destroy(region);
}

static void show_page(Page *p) {
    const gboolean was = p->view->visible;
    view_show(p->view, p->shown && p->opaque && !(g.pane && g.pane->visible));
    // A page takes the keyboard when it shows, as WebView2 does on Windows: from the game, not from another program.
    if (p->view->visible && !was && !(g.pane && g.pane->visible) && focus_in(g.window)) {
        update();
        give_keys(p->view->widget);
    }
}

static void pane_shown(View *pane, gboolean on, gpointer unused) {
    send_line("visible %d", on ? 1 : 0);
    GHashTableIter each;
    gpointer page;
    g_hash_table_iter_init(&each, g.pages);
    while (g_hash_table_iter_next(&each, NULL, &page)) show_page(page);
    update();
    if (on && gtk_widget_get_visible(g.overlay)) {
        char keys[32];
        XQueryKeymap(g.x, keys);
        if (keys[56 / 8] & (1 << (56 % 8))) hold_key(56);
        give_keys(pane->widget);
        pads_open();
    } else if (!on) {
        pads_close();
        return_keys();
        focus_game();
    }
}

static void toggle(void) {
    if (!g.window) {
        fprintf(stderr, "Bunker view: the game's window has not been found yet.\n");
        return;
    }
    ensure_overlay();
    if (!g.pane) {
        char *folder = g_build_filename(g.data, "webview", NULL);
        g.pane = view_new_pane(profile_open(folder), g.state, g.home, pane_shown, NULL);
        g_free(folder);
        gtk_fixed_put(GTK_FIXED(g.fixed), g.pane->widget, 0, 0);
        g_signal_connect(g.pane->widget, "button-press-event", G_CALLBACK(page_pressed), NULL);
        view_show(g.pane, TRUE);
    } else view_toggle(g.pane);
}

// --- following the game's window ---

// Only change the Unity client. The WebKit children retain their own text
// and link pointers. Unity may restore its arrow on focus changes.
static void apply_pointer(void) {
    if (!g.window) return;
    GdkDisplay *display = gdk_display_get_default();
    gdk_x11_display_error_trap_push(display);
    if (g.cursor) XDefineCursor(g.x, g.window, gdk_x11_cursor_get_xcursor(g.cursor));
    else XUndefineCursor(g.x, g.window);
    gdk_x11_display_error_trap_pop_ignored(display);
    XFlush(g.x);
}

static void cursor_settings(unsigned revision, gboolean remote, gboolean hidden, gboolean always) {
    g.hide_ring = hidden;
    g.keep_ring = always;
    if (hidden && g.ring) gtk_widget_hide(g.ring);
    if (g.cursor_loaded && revision == g.cursor_revision && remote == g.remote_profile) return;
    g.cursor_loaded = TRUE;
    g.cursor_revision = revision;
    g.remote_profile = remote;
    char *path = g_build_filename(g.data, remote ? "remote/pods" : "pods", "controller.conf", NULL);
    FILE *file = fopen(path, "rb");
    g_free(path);
    GdkCursor *fresh = NULL;
    if (file) {
        DesktopPointer *p = g_new(DesktopPointer, 1);
        if (pointer_read(file, p)) {
            GdkPixbuf *source = gdk_pixbuf_new_from_data(p->rgba, GDK_COLORSPACE_RGB, TRUE, 8,
                POINTER_SIDE, POINTER_SIDE, POINTER_SIDE * 4, NULL, NULL);
            GdkPixbuf *scaled = gdk_pixbuf_scale_simple(source, p->size, p->size, GDK_INTERP_BILINEAR);
            if (scaled) {
                fresh = gdk_cursor_new_from_pixbuf(gdk_display_get_default(), scaled,
                    p->x * p->size / POINTER_SIDE, p->y * p->size / POINTER_SIDE);
                g_object_unref(scaled);
            }
            g_object_unref(source);
        }
        g_free(p);
        fclose(file);
    }
    const gboolean replace = g.cursor || fresh;
    g_clear_object(&g.cursor);
    g.cursor = fresh;
    if (replace) apply_pointer();
}

static gboolean find_tick(gpointer unused);
static void detach(void) {
    if (!g.window) return;
    g.window = None;
    g.viewable = FALSE;
    if (g.pane && g.pane->visible) view_show(g.pane, FALSE);
    update();
    // A game that is still running may open a window again.
    g.since = g_get_monotonic_time();
    if (!g.finder) g.finder = g_timeout_add(250, find_tick, NULL);
}

static void follow(void) {
    if (!g.window) return;
    const int x = g.gx, y = g.gy, w = g.gw, h = g.gh;
    const gboolean viewable = g.viewable;
    if (!measure()) detach();
    else if (x != g.gx || y != g.gy || w != g.gw || h != g.gh || viewable != g.viewable) update();
}

static GdkFilterReturn x_event(GdkXEvent *native, GdkEvent *event, gpointer unused) {
    const XEvent *e = native;
    if (e->type == DestroyNotify && g.overlay && e->xdestroywindow.window == overlay_xid()) {
        lose_overlay();
        return GDK_FILTER_REMOVE;
    }
    if (!g.window || e->xany.window != g.window) return GDK_FILTER_CONTINUE;
    if (e->type == DestroyNotify) detach();
    else if (e->type == ConfigureNotify || e->type == ReparentNotify || e->type == MapNotify || e->type == UnmapNotify || e->type == PropertyNotify) follow();
    return GDK_FILTER_CONTINUE;
}

// A window manager that hides a window by unmapping its frame tells the
// window nothing, so the window is also looked at now and then.
static gboolean track_tick(gpointer unused) {
    if (g.window) follow();
    if (g.cursor) apply_pointer();
    if (g.window) return G_SOURCE_CONTINUE;
    g.tracker = 0;
    return G_SOURCE_REMOVE;
}

static void attach(Window window) {
    g.window = window;
    GdkDisplay *display = gdk_display_get_default();
    gdk_x11_display_error_trap_push(display);
    XSelectInput(g.x, window, StructureNotifyMask | PropertyChangeMask);
    gdk_x11_display_error_trap_pop_ignored(display);
    if (!measure()) {
        g.window = None;
        return;
    }
    fprintf(stderr, "Bunker view: game window 0x%lx, %dx%d at %d,%d\n", (unsigned long)window, g.gw, g.gh, g.gx, g.gy);
    if (g.overlay || g.pane || g_hash_table_size(g.pages)) ensure_overlay();
    if (g.cursor) apply_pointer();
    if (!g.tracker) g.tracker = g_timeout_add(250, track_tick, NULL);
    if (g.attached) g.attached();
    update();
}

static void forget_pages(void) {
    g_hash_table_remove_all(g.pages);
    update();
}

static gboolean find_tick(gpointer unused) {
    if (!g.window && g.pid) {
        if (kill(g.pid, 0) && errno == ESRCH) {
            // The game ended. Its pages end with it.
            g.pid = 0;
            forget_pages();
        } else {
            // Unity's window carries the process id. A name is the fallback for one that does not.
            const Window window = find_game(g_get_monotonic_time() - g.since > 2 * G_USEC_PER_SEC);
            if (window) attach(window);
        }
    }
    if (!g.window && g.pid) return G_SOURCE_CONTINUE;
    g.finder = 0;
    return G_SOURCE_REMOVE;
}

void game_player(unsigned long pid) {
    if (!g.x || !pid) return;
    if ((pid_t)pid != g.pid) {
        forget_pages();
        g_clear_object(&g.cursor);
        g.cursor_loaded = g.hide_ring = g.keep_ring = FALSE;
    }
    g.pid = (pid_t)pid;
    g.window = None;
    g.viewable = FALSE;
    if (g.pane && g.pane->visible) view_show(g.pane, FALSE);
    update();
    g.since = g_get_monotonic_time();
    if (g.finder) g_source_remove(g.finder);
    // Unity may take a moment to open its window.
    g.finder = g_timeout_add(50, find_tick, NULL);
}

// --- the game's pages ---

static void free_page(gpointer data) {
    Page *p = data;
    view_free(p->view);
    g_free(p->id);
    g_free(p);
}

static void page_event(View *view, const char *event, const char *data, gpointer user) {
    Page *p = user;
    const gboolean finished = !strcmp(event, "PageFinished");
    if (finished || !strcmp(event, "PageStarted")) {
        GString *status = g_string_new("{\"id\":");
        json_append(status, p->id);
        g_string_append(status, ",\"url\":");
        json_append(status, data);
        g_string_append_printf(status, ",\"back\":%s,\"forward\":%s,\"finished\":%s}", view_history(view, FALSE, FALSE) ? "true" : "false",
                               view_history(view, TRUE, FALSE) ? "true" : "false", finished ? "true" : "false");
        send_line("status %s", status->str);
        g_string_free(status, TRUE);
    }
    if (finished || !strcmp(event, "PageErrorReceived")) {
        // As UniWebView's Android bridge words a result. Control characters are dropped.
        GString *text = g_string_new(NULL);
        for (const guchar *c = (const guchar *)data; *c; ++c) {
            if (*c == '"' || *c == '\\') g_string_append_c(text, '\\');
            if (*c >= 32) g_string_append_c(text, (char)*c);
        }
        send_line("event %s@%s@{\"identifier\":\"\",\"resultCode\":\"%s\",\"data\":\"%s\"}", p->id, event, finished ? "200" : "-1", text->str);
        g_string_free(text, TRUE);
    } else send_line("event %s@%s@%s", p->id, event, data);
}

static void page_toggle(View *view, gpointer user) { toggle(); }

static void page_command(const char *json) {
    char *action = json_string(json, "action"), *id = json_string(json, "id");
    char *text = json_string(json, "text"), *extra = json_string(json, "extra");
    const int x = (int)json_number(json, "x", 0), y = (int)json_number(json, "y", 0);
    const int w = (int)json_number(json, "w", 0), h = (int)json_number(json, "h", 0);
    Page *p = g_hash_table_lookup(g.pages, id);
    if (!strcmp(action, "destroy")) {
        g_hash_table_remove(g.pages, id);
        update();
    } else if (p || (!strcmp(action, "init") && *id)) {
        if (!p) {
            ensure_overlay();
            char *folder = g_build_filename(g.data, "game-webview", NULL);
            p = g_new0(Page, 1);
            p->id = g_strdup(id);
            p->w = p->h = p->vw = p->vh = 1;
            p->opaque = TRUE;
            p->view = view_new_page(profile_open(folder), page_event, page_toggle, p);
            p->view->plain_errors = TRUE;
            g_free(folder);
            g_hash_table_insert(g.pages, p->id, p);
            gtk_fixed_put(GTK_FIXED(g.fixed), p->view->widget, 0, 0);
            g_signal_connect(p->view->widget, "button-press-event", G_CALLBACK(page_pressed), NULL);
        }
        const gboolean size = !strcmp(action, "size"), position = !strcmp(action, "position");
        if (size || position || !strcmp(action, "init") || !strcmp(action, "frame")) {
            if (!size) {p->x = x; p->y = y;}
            if (!position) {p->w = w; p->h = h;}
            p->vw = MAX(1, g.screen_w ? g.screen_w : g.gw);
            p->vh = MAX(1, g.screen_h ? g.screen_h : g.gh);
            place_page(p);
            update();
        } else if (!strcmp(action, "load")) view_navigate(p->view, text);
        else if (!strcmp(action, "show") || !strcmp(action, "hide")) {
            p->shown = *action == 's';
            show_page(p);
            update();
            page_event(p->view, p->shown ? "ShowTransitionFinished" : "HideTransitionFinished", text, p);
        } else if (!strcmp(action, "alpha")) {
            p->opaque = x > 0;
            show_page(p);
            update();
        } else if (!strcmp(action, "background")) view_background(p->view, x, y, w, h);
        else if (!strcmp(action, "header")) view_header(p->view, text, extra);
        else if (!strcmp(action, "clearcache")) view_clear_cache(p->view);
        else if (!strcmp(action, "externallinks")) p->view->external = x != 0;
        else if (!strcmp(action, "back") || !strcmp(action, "forward")) view_history(p->view, *action == 'f', TRUE);
        else if (!strcmp(action, "reload")) webkit_web_view_reload(p->view->web);
        else if (!strcmp(action, "stop")) webkit_web_view_stop_loading(p->view->web);
    }
    g_free(action); g_free(id); g_free(text); g_free(extra);
}

// --- the controller ---

static gboolean draw_ring(GtkWidget *ring, cairo_t *cr, gpointer unused) {
    const double centre = gtk_widget_get_allocated_width(ring) / 2.0, radius = centre * .72;
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_rgba(cr, 0, 0, 0, 0);
    cairo_paint(cr);
    cairo_arc(cr, centre, centre, radius, 0, 2 * G_PI);
    cairo_set_source_rgb(cr, 20 / 255., 20 / 255., 20 / 255.);
    cairo_set_line_width(cr, centre * .48);
    cairo_stroke_preserve(cr);
    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_set_line_width(cr, centre * .24);
    cairo_stroke(cr);
    return TRUE;
}

// The cursor the game draws is under the pane. A ring of its own shows where
// the controller points, and lets every click through.
static void show_ring(int x, int y) {
    enum { side = 33 };
    if (!g.ring) {
        g.ring = gtk_window_new(GTK_WINDOW_POPUP);
        gtk_widget_set_app_paintable(g.ring, TRUE);
        gtk_window_set_default_size(GTK_WINDOW(g.ring), side, side);
        gtk_window_set_accept_focus(GTK_WINDOW(g.ring), FALSE);
        g_signal_connect(g.ring, "draw", G_CALLBACK(draw_ring), NULL);
        cairo_surface_t *mask = cairo_image_surface_create(CAIRO_FORMAT_A1, side, side);
        cairo_t *cr = cairo_create(mask);
        cairo_set_antialias(cr, CAIRO_ANTIALIAS_NONE);
        cairo_arc(cr, side / 2.0, side / 2.0, side / 2.0 * .72, 0, 2 * G_PI);
        cairo_set_line_width(cr, side / 2.0 * .48);
        cairo_stroke(cr);
        cairo_destroy(cr);
        cairo_region_t *shape = gdk_cairo_region_create_from_surface(mask), *nothing = cairo_region_create();
        gtk_widget_shape_combine_region(g.ring, shape);
        gtk_widget_input_shape_combine_region(g.ring, nothing);
        cairo_region_destroy(shape);
        cairo_region_destroy(nothing);
        cairo_surface_destroy(mask);
    }
    const int s = scale();
    gtk_window_move(GTK_WINDOW(g.ring), g.gx / s + x - side / 2, g.gy / s + y - side / 2);
    gtk_widget_show(g.ring);
}

// The controllers are read only while the pane shows: the game has them the
// rest of the time, and opens the pane itself. PAD_DEVICES is at most four
// joystick devices; a pad plugged in later is found on the next look.
enum { PAD_DEVICES = 4 };
static struct {
    int fd[PAD_DEVICES], number[PAD_DEVICES];
    Pad pad[PAD_DEVICES];
    PadCursor cursor;
    guint timer;
    gint64 last, looked;
} pads = {.fd = {-1, -1, -1, -1}};

static void pads_look(void) {
    const char *folder = g_getenv("BUNKER_WINDOW_PAD_DIR");  // for the tests: a folder of pipes
    for (int number = 0; number < 16; ++number) {
        int slot = -1;
        for (int i = 0; i < PAD_DEVICES; ++i) {
            if (pads.fd[i] >= 0 && pads.number[i] == number) slot = -2;
            else if (pads.fd[i] < 0 && slot == -1) slot = i;
        }
        if (slot < 0) continue;
        char path[512], name[128] = "";
        g_snprintf(path, sizeof path, "%s/js%d", folder ? folder : "/dev/input", number);
        const int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        if (ioctl(fd, JSIOCGNAME(sizeof name - 1), name) < 0) name[0] = 0;
        pads.fd[slot] = fd;
        pads.number[slot] = number;
        pad_open(&pads.pad[slot], name);
    }
}

static void pads_close(void) {
    for (int i = 0; i < PAD_DEVICES; ++i) {
        if (pads.fd[i] >= 0) close(pads.fd[i]);
        pads.fd[i] = -1;
    }
    if (pads.timer) g_source_remove(pads.timer);
    pads.timer = 0;
    pads.cursor = (PadCursor){0};
    if (g.ring) gtk_widget_hide(g.ring);
    g.play_ring = FALSE;
}

static gboolean pads_tick(gpointer unused) {
    const gint64 now = g_get_monotonic_time();
    const double dt = (now - pads.last) / 1e6;
    pads.last = now;
    if (now - pads.looked > 2 * G_USEC_PER_SEC) {
        pads.looked = now;
        pads_look();
    }
    const int s = scale();
    const double width = MAX(1, g.gw / s), height = MAX(1, g.gh / s);
    int px = 0, py = 0;
    GdkWindow *window = gtk_widget_get_window(g.overlay);
    gdk_window_get_device_position(window, gdk_seat_get_pointer(gdk_display_get_default_seat(gdk_window_get_display(window))), &px, &py, NULL);
    gboolean ring = FALSE, close_pane = FALSE;
    for (int i = 0; i < PAD_DEVICES && !close_pane; ++i) {
        if (pads.fd[i] < 0) continue;
        struct js_event event;
        ssize_t count;
        while ((count = read(pads.fd[i], &event, sizeof event)) == sizeof event) pad_event(&pads.pad[i], &event);
        if (count < 0 && errno != EAGAIN && errno != EINTR) {
            // Unplugged. What it held is let go.
            close(pads.fd[i]);
            pads.fd[i] = -1;
            if (pads.pad[i].touching) view_pointer(g.pane, VIEW_CANCEL, 0, 0, 0);
            continue;
        }
        const PadStep step = pad_step(&pads.pad[i], &pads.cursor, dt, width, height, px / width, py / height);
        if (step.press) view_pointer(g.pane, VIEW_PRESS, step.x, step.y, 0);
        if (step.move) view_pointer(g.pane, VIEW_MOVE, step.x, step.y, 0);
        if (step.release) view_pointer(g.pane, VIEW_RELEASE, step.x, step.y, 0);
        if (step.scroll) view_pointer(g.pane, VIEW_SCROLL, step.x, step.y, step.scroll);
        const gboolean show = !g.hide_ring && (step.ring || (g.keep_ring && pads.cursor.placed));
        ring |= show;
        close_pane = step.close;
        if (show) show_ring((int)step.x, (int)step.y);
    }
    if (close_pane) {
        view_show(g.pane, FALSE);  // closes the devices and removes this timer
        return G_SOURCE_REMOVE;
    }
    if (!ring && g.ring) gtk_widget_hide(g.ring);
    return G_SOURCE_CONTINUE;
}

// During play the game reads the controller and says where its ring is (Unity
// screen pixels from the top left) and how opaque (0 hides it). Under the pane
// the pane's own ring is the one shown.
static void play_ring(int x, int y, int alpha) {
    if (g.pane && g.pane->visible) return;
    g.play_ring = !g.hide_ring && alpha > 0 && g.window && g.viewable;
    if (!g.play_ring) {
        if (g.ring) gtk_widget_hide(g.ring);
        return;
    }
    const int s = scale(), width = MAX(1, g.gw / s), height = MAX(1, g.gh / s);
    const int sw = g.screen_w > 0 ? g.screen_w : width, sh = g.screen_h > 0 ? g.screen_h : height;
    show_ring((int)((double)x * width / sw + .5), (int)((double)y * height / sh + .5));
    // Drawn faded where a compositor blends windows; elsewhere whole until it hides.
    gtk_widget_set_opacity(g.ring, MIN(alpha, 255) / 255.0);
}

static void pads_open(void) {
    // The game's ring gives way to the pane's.
    g.play_ring = FALSE;
    if (g.ring) {
        gtk_widget_hide(g.ring);
        gtk_widget_set_opacity(g.ring, 1);
    }
    if (pads.timer) return;
    pads.last = pads.looked = g_get_monotonic_time();
    pads_look();
    pads.timer = g_timeout_add(16, pads_tick, NULL);
}

// --- the socket the game library talks to ---

static void game_line(const char *line) {
    if (!strcmp(line, "toggle")) toggle();
    else if (g_str_has_prefix(line, "screen ")) {
        int w = 0, h = 0;
        if (sscanf(line + 7, "%d %d", &w, &h) == 2 && w > 0 && h > 0) {g.screen_w = w; g.screen_h = h;}
    } else if (g_str_has_prefix(line, "cursor ")) {
        unsigned revision;
        char profile[8], mode[8];
        if (sscanf(line + 7, "%u %7s %7s", &revision, profile, mode) == 3)
            cursor_settings(revision, !strcmp(profile, "remote"), !strcmp(mode, "hidden"), !strcmp(mode, "always"));
    } else if (g_str_has_prefix(line, "page ")) page_command(line + 5);
    else if (g_str_has_prefix(line, "ring ")) {
        int x = 0, y = 0, alpha = 0;
        if (sscanf(line + 5, "%d %d %d", &x, &y, &alpha) == 3) play_ring(x, y, alpha);
    }
    // "pad …" was the game passing its controller on. The window reads the controller itself.
}

static gboolean client_ready(gint fd, GIOCondition condition, gpointer data) {
    Client *c = data;
    char buffer[4096];
    const ssize_t count = recv(fd, buffer, sizeof buffer, MSG_DONTWAIT);
    if (count < 0 && (errno == EAGAIN || errno == EINTR)) return G_SOURCE_CONTINUE;
    if (count <= 0) {
        g_ptr_array_remove(g.clients, c);
        close(fd);
        g_string_free(c->input, TRUE);
        g_free(c);
        return G_SOURCE_REMOVE;
    }
    g_string_append_len(c->input, buffer, count);
    char *end;
    while ((end = memchr(c->input->str, '\n', c->input->len))) {
        char *line = g_strndup(c->input->str, (gsize)(end - c->input->str));
        g_string_erase(c->input, 0, end - c->input->str + 1);
        g_strchomp(line);
        game_line(line);
        g_free(line);
    }
    return G_SOURCE_CONTINUE;
}

static gboolean client_arrived(gint listener, GIOCondition condition, gpointer unused) {
    const int fd = accept4(listener, NULL, NULL, SOCK_CLOEXEC);
    if (fd < 0) return G_SOURCE_CONTINUE;
    Client *c = g_new0(Client, 1);
    c->fd = fd;
    c->input = g_string_new(NULL);
    g_ptr_array_add(g.clients, c);
    c->watch = g_unix_fd_add(fd, G_IO_IN | G_IO_HUP | G_IO_ERR, client_ready, c);
    // A game the launcher did not announce is known by its end of the socket.
    struct ucred peer;
    socklen_t size = sizeof peer;
    if (!g.pid && !getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &size) && peer.pid > 0 && peer.pid != getpid()) game_player((unsigned long)peer.pid);
    const char *state = g.pane && g.pane->visible ? "visible 1\n" : "visible 0\n";
    send(fd, state, strlen(state), MSG_NOSIGNAL | MSG_DONTWAIT);
    return G_SOURCE_CONTINUE;
}

static gboolean listen_on(const char *path) {
    struct sockaddr_un address = {.sun_family = AF_UNIX};
    if (strlen(path) >= sizeof address.sun_path) {
        fprintf(stderr, "Bunker view: the socket path is too long: %s\n", path);
        return FALSE;
    }
    strcpy(address.sun_path, path);
    const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    unlink(path);  // left by a run that did not end cleanly
    if (fd < 0 || bind(fd, (struct sockaddr *)&address, sizeof address) || listen(fd, 4)) {
        fprintf(stderr, "Bunker view: could not listen on %s (%s).\n", path, g_strerror(errno));
        if (fd >= 0) close(fd);
        return FALSE;
    }
    g_unix_fd_add(fd, G_IO_IN, client_arrived, NULL);
    return TRUE;
}

gboolean game_start(const char *data, const char *state, const char *home, const char *socket_path, void (*attached)(void)) {
    GdkDisplay *display = gdk_display_get_default();
    g.pages = g_hash_table_new_full(g_str_hash, g_str_equal, NULL, free_page);
    g.clients = g_ptr_array_new();
    if (!GDK_IS_X11_DISPLAY(display)) {
        fprintf(stderr, "Bunker view: the in-game view needs X11 (XWayland on a Wayland desktop).\n");
        return FALSE;
    }
    g.data = g_strdup(data);
    g.state = g_strdup(state);
    g.home = g_strdup(home);
    g.attached = attached;
    g.x = gdk_x11_display_get_xdisplay(display);
    g.root = DefaultRootWindow(g.x);
    gdk_window_add_filter(NULL, x_event, NULL);
    return !socket_path || listen_on(socket_path);
}

GtkWindow *game_window(void) { return g.overlay && gtk_widget_get_visible(g.overlay) ? GTK_WINDOW(g.overlay) : NULL; }
