// The Bunker's window on Linux: the launcher's page before play, and the
// view over the running game. The launcher drives it over stdin and stdout
// with the lines of build/native_player/resource-window.cpp.
//
//   bunker-window <root> <launcher-url> [--data <dir>] [--state <file>]
//                 [--socket <path>] [--home <url>] [--game-only]
#include "game.h"
#include <errno.h>
#include <gdk/gdkx.h>
#include <glib-unix.h>
#include <glib/gstdio.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static struct {
    char *root, *url, *data, *state, *socket, *home;
    gboolean game_only, native;
    GtkWidget *window, *box;
    View *page, *dashboard;
    int width, height;
    gboolean maximized, playing;
    guint held_key;
    GtkWidget *setup, *archive, *folder, *deploy, *port, *preview, *save, *status;
    guint setup_timer;
    GString *input;
} l;

static void say(const char *format, ...) G_GNUC_PRINTF(1, 2);
static void say(const char *format, ...) {
    va_list args;
    va_start(args, format);
    vprintf(format, args);
    va_end(args);
    putchar('\n');
    fflush(stdout);
}

// --- the window's size, kept as the Windows player keeps it ---

static void read_size(void) {
    char *path = g_build_filename(l.data, "window-size", NULL), *text = NULL;
    int width = 0, height = 0, maximized = 0;
    if (g_file_get_contents(path, &text, NULL, NULL) && sscanf(text, "%d %d %d", &width, &height, &maximized) == 3 &&
        width >= 1 && width <= 32767 && height >= 1 && height <= 32767 && (maximized == 0 || maximized == 1)) {
        l.width = width; l.height = height; l.maximized = maximized;
    }
    g_free(text);
    g_free(path);
}

static void save_size(void) {
    if (!l.window || !gtk_widget_get_visible(l.window) || l.width < 1 || l.height < 1) return;
    char *path = g_build_filename(l.data, "window-size", NULL);
    char *text = g_strdup_printf("%d %d %d\n", l.width, l.height, l.maximized ? 1 : 0);
    g_file_set_contents(path, text, -1, NULL);  // written beside the file and renamed over it
    g_free(text);
    g_free(path);
}

static gboolean resized(GtkWidget *window, GdkEventConfigure *event, gpointer unused) {
    GdkWindow *native = gtk_widget_get_window(window);
    const GdkWindowState state = native ? gdk_window_get_state(native) : 0;
    l.maximized = (state & GDK_WINDOW_STATE_MAXIMIZED) != 0;
    if (!(state & (GDK_WINDOW_STATE_MAXIMIZED | GDK_WINDOW_STATE_FULLSCREEN | GDK_WINDOW_STATE_ICONIFIED)))
        gtk_window_get_size(GTK_WINDOW(window), &l.width, &l.height);
    return FALSE;
}

static void finish(void) {
    save_size();
    if (l.socket) unlink(l.socket);
    exit(0);
}

// --- the setup shown when the web view cannot start ---

static gboolean setup_tick(gpointer unused) {
    say("setup-state");
    return G_SOURCE_CONTINUE;
}

static void preview_ports(GtkWidget *entry, gpointer unused) {
    const char *text = gtk_entry_get_text(GTK_ENTRY(l.port));
    char *end = NULL;
    const long port = strtol(text, &end, 10);
    const gboolean valid = *text && !*end && port >= 8080 && port <= 65535;
    char *label = valid ? g_strdup_printf("Game %ld   Accounts %ld", port - 77, port - 5080) : g_strdup("Enter a port from 8080 to 65535.");
    gtk_label_set_text(GTK_LABEL(l.preview), label);
    gtk_widget_set_sensitive(l.save, valid);
    g_free(label);
}

static void setup_clicked(GtkWidget *button, gpointer answer) {
    if (button == l.save) say("setup-save-port\t%s", gtk_entry_get_text(GTK_ENTRY(l.port)));
    else if (answer) say("%s", (const char *)answer);
    else gtk_entry_set_text(GTK_ENTRY(l.port), "38080");
}

static void show_native_setup(void) {
    if (l.setup || l.playing) return;
    if (l.page) gtk_widget_hide(l.page->widget);
    l.setup = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_container_set_border_width(GTK_CONTAINER(l.setup), 16);
    GtkWidget *hint = gtk_label_new("Bunker setup\nChoose your Android game files, then select Deploy.");
    gtk_label_set_xalign(GTK_LABEL(hint), 0);
    gtk_box_pack_start(GTK_BOX(l.setup), hint, FALSE, FALSE, 0);
    const struct { GtkWidget **button; const char *label, *answer; } buttons[] = {
        {&l.archive, "Choose resource archive...", "setup-choose"}, {&l.folder, "Copy extracted folder...", "setup-folder"}, {&l.deploy, "Deploy", "setup-deploy"}};
    for (int i = 0; i < 3; ++i) {
        *buttons[i].button = gtk_button_new_with_label(buttons[i].label);
        gtk_widget_set_halign(*buttons[i].button, GTK_ALIGN_START);
        gtk_widget_set_size_request(*buttons[i].button, 280, -1);
        gtk_widget_set_sensitive(*buttons[i].button, FALSE);
        g_signal_connect(*buttons[i].button, "clicked", G_CALLBACK(setup_clicked), (gpointer)buttons[i].answer);
        gtk_box_pack_start(GTK_BOX(l.setup), *buttons[i].button, FALSE, FALSE, 0);
    }
    GtkWidget *ports = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8), *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_pack_start(GTK_BOX(ports), gtk_label_new("Server ports · Asset"), FALSE, FALSE, 0);
    l.port = gtk_entry_new();
    gtk_entry_set_input_purpose(GTK_ENTRY(l.port), GTK_INPUT_PURPOSE_DIGITS);
    gtk_entry_set_width_chars(GTK_ENTRY(l.port), 6);
    gtk_box_pack_start(GTK_BOX(ports), l.port, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(l.setup), ports, FALSE, FALSE, 0);
    l.preview = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(l.preview), 0);
    gtk_box_pack_start(GTK_BOX(l.setup), l.preview, FALSE, FALSE, 0);
    l.save = gtk_button_new_with_label("Save ports");
    GtkWidget *defaults = gtk_button_new_with_label("Restore defaults");
    g_signal_connect(l.save, "clicked", G_CALLBACK(setup_clicked), NULL);
    g_signal_connect(defaults, "clicked", G_CALLBACK(setup_clicked), NULL);
    gtk_box_pack_start(GTK_BOX(actions), l.save, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(actions), defaults, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(l.setup), actions, FALSE, FALSE, 0);
    l.status = gtk_label_new("Checking game files...");
    gtk_label_set_xalign(GTK_LABEL(l.status), 0);
    gtk_label_set_yalign(GTK_LABEL(l.status), 0);
    gtk_label_set_line_wrap(GTK_LABEL(l.status), TRUE);
    gtk_box_pack_start(GTK_BOX(l.setup), l.status, TRUE, TRUE, 0);
    g_signal_connect(l.port, "changed", G_CALLBACK(preview_ports), NULL);
    const char *saved = g_getenv("REINCOMP_LAUNCHER_ASSET_PORT");
    gtk_entry_set_text(GTK_ENTRY(l.port), saved ? saved : "38080");
    gtk_box_pack_start(GTK_BOX(l.box), l.setup, TRUE, TRUE, 0);
    gtk_widget_show_all(l.setup);
    l.setup_timer = g_timeout_add(700, setup_tick, NULL);
    say("setup-state");
}

static void close_native_setup(void) {
    if (!l.setup) return;
    g_source_remove(l.setup_timer);
    gtk_widget_destroy(l.setup);
    l.setup = NULL;
}

static void update_setup(int flags, const char *status) {
    if (!l.setup) return;
    gtk_widget_set_sensitive(l.archive, flags & 1);
    gtk_widget_set_sensitive(l.folder, flags & 1);
    gtk_widget_set_sensitive(l.deploy, flags & 2);
    gtk_label_set_text(GTK_LABEL(l.status), status);
}

// --- the file choosers ---

// "*.zip" as a pattern that also takes "*.ZIP", as a Windows filter does.
static char *any_case(const char *pattern) {
    GString *out = g_string_new(NULL);
    for (const char *c = pattern; *c; ++c) {
        if (g_ascii_isalpha(*c)) g_string_append_printf(out, "[%c%c]", g_ascii_tolower(*c), g_ascii_toupper(*c));
        else g_string_append_c(out, *c);
    }
    return g_string_free(out, FALSE);
}

static gboolean choose(gpointer which) {
    static const struct { const char *answer, *title, *filter, *patterns[3]; } kinds[] = {
        {"picked", "Choose the Android resource dump", "Resource archives (*.7z, *.zip)", {"*.7z", "*.zip"}},
        {"import-save", "Import save backup", "Save backup (*.zip, *.db)", {"*.zip", "*.db"}},
        {"export-save", "Export save backup", "Save backup (*.zip)", {"*.zip"}},
        {"import-master", "Import master data", "Master data (*.bin.e)", {"*.bin.e"}},
        {"picked-folder", "Choose the extracted Android game files", NULL, {NULL}},
        {"picked-in-place", "Choose the extracted Android game files", NULL, {NULL}}};
    const int kind = GPOINTER_TO_INT(which);
    const gboolean saving = kind == 2;
    GtkWindow *parent = gtk_widget_get_visible(l.window) ? GTK_WINDOW(l.window) : game_window();
    GtkFileChooserNative *dialog = gtk_file_chooser_native_new(kinds[kind].title, parent,
        kind >= 4 ? GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER : saving ? GTK_FILE_CHOOSER_ACTION_SAVE : GTK_FILE_CHOOSER_ACTION_OPEN, NULL, NULL);
    GtkFileChooser *chooser = GTK_FILE_CHOOSER(dialog);
    if (kinds[kind].filter) {
        GtkFileFilter *filter = gtk_file_filter_new();
        gtk_file_filter_set_name(filter, kinds[kind].filter);
        for (int i = 0; i < 3 && kinds[kind].patterns[i]; ++i) {
            char *pattern = any_case(kinds[kind].patterns[i]);
            gtk_file_filter_add_pattern(filter, pattern);
            g_free(pattern);
        }
        gtk_file_chooser_add_filter(chooser, filter);
    }
    if (saving) gtk_file_chooser_set_do_overwrite_confirmation(chooser, TRUE);
    // GTK would open on its list of recent files. Start where the last choice was made.
    static char *last;
    gtk_file_chooser_set_current_folder(chooser, last ? last : g_get_home_dir());
    char *path = gtk_native_dialog_run(GTK_NATIVE_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT ? gtk_file_chooser_get_filename(chooser) : NULL;
    if (path) {
        g_free(last);
        last = kind >= 4 ? g_strdup(path) : g_path_get_dirname(path);
    }
    g_object_unref(dialog);
    if (path && saving) {
        // A name typed without an extension is a .zip, and that file was not asked about yet.
        char *name = g_path_get_basename(path);
        if (!strchr(name, '.')) {
            char *zip = g_strconcat(path, ".zip", NULL);
            g_free(path);
            path = zip;
            if (g_file_test(path, G_FILE_TEST_EXISTS)) {
                GtkWidget *ask = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_YES_NO,
                                                        "%s already exists.\nDo you want to replace it?", path);
                if (gtk_dialog_run(GTK_DIALOG(ask)) != GTK_RESPONSE_YES) g_clear_pointer(&path, g_free);
                gtk_widget_destroy(ask);
            }
        }
        g_free(name);
    }
    if (path) say("%s\t%s", kinds[kind].answer, path);
    else say("cancel");
    g_free(path);
    return G_SOURCE_REMOVE;
}

// --- the launcher's page and Pod Programs beside it ---

static void page_event(View *view, const char *event, const char *data, gpointer unused) {
    if (!strcmp(event, "WebViewUnavailable")) show_native_setup();
}

static void dashboard_shown(View *dashboard, gboolean on, gpointer unused) {
    if (l.page) view_show(l.page, !on);
    gtk_widget_grab_focus(on ? dashboard->widget : l.page ? l.page->widget : l.window);
}

static void open_program(const char *path) {
    if (!l.page || l.playing) return;
    if (!l.dashboard) {
        char *folder = g_build_filename(l.data, "setup-webview", NULL);
        l.dashboard = view_new_pane(profile_open(folder), l.state, NULL, dashboard_shown, NULL);
        g_free(folder);
        gtk_box_pack_start(GTK_BOX(l.box), l.dashboard->widget, TRUE, TRUE, 0);
    }
    view_open_dashboard(l.dashboard, path);
}

static void reset_program(void) {
    view_free(l.dashboard);
    l.dashboard = NULL;
    if (l.page) view_show(l.page, TRUE);
}

static gboolean window_key(GtkWidget *window, GdkEventKey *event, gpointer unused) {
    if (event->type == GDK_KEY_RELEASE) {
        if (event->hardware_keycode == l.held_key) l.held_key = 0;
        return FALSE;
    }
    if (!ctrl_b(event)) return FALSE;
    if (l.dashboard && l.held_key != event->hardware_keycode) view_toggle(l.dashboard);
    l.held_key = event->hardware_keycode;
    return TRUE;
}

static gboolean window_closed(GtkWidget *window, GdkEvent *event, gpointer unused) {
    finish();
    return TRUE;
}

// The game has a window of its own. This one makes way for it, as the
// Windows one does when Unity moves into it.
static void game_attached(void) {
    l.playing = TRUE;
    save_size();
    gtk_widget_hide(l.window);
    close_native_setup();
    view_free(l.dashboard);
    view_free(l.page);
    l.dashboard = l.page = NULL;
}

// --- the launcher's lines ---

static void command(const char *line) {
    if (strlen(line) >= 8 && !strncmp(line, "setup ", 6) && line[6] >= '0' && line[6] <= '3' && line[7] == '\t') update_setup(line[6] - '0', line + 8);
    else if (!strcmp(line, "choose")) g_idle_add(choose, GINT_TO_POINTER(0));
    else if (!strcmp(line, "choose-folder")) g_idle_add(choose, GINT_TO_POINTER(4));
    else if (!strcmp(line, "choose-in-place")) g_idle_add(choose, GINT_TO_POINTER(5));
    else if (!strcmp(line, "reset-program")) reset_program();
    else if (!strcmp(line, "import-master")) g_idle_add(choose, GINT_TO_POINTER(3));
    else if (!strcmp(line, "import-save")) g_idle_add(choose, GINT_TO_POINTER(1));
    else if (!strcmp(line, "export-save")) g_idle_add(choose, GINT_TO_POINTER(2));
    else if (!strncmp(line, "program ", 8)) open_program(line + 8);
    // The game's window is its own here, and takes its mode from the game's command line.
    else if (!strcmp(line, "borderless") || !strcmp(line, "windowed")) return;
    else if (!strncmp(line, "player ", 7)) game_player(strtoul(line + 7, NULL, 10));
}

static gboolean input_ready(gint fd, GIOCondition condition, gpointer unused) {
    char buffer[4096];
    const ssize_t count = read(fd, buffer, sizeof buffer);
    if (count < 0 && (errno == EAGAIN || errno == EINTR)) return G_SOURCE_CONTINUE;
    if (count <= 0) finish();  // the launcher is done with this window
    g_string_append_len(l.input, buffer, count);
    char *end;
    while ((end = memchr(l.input->str, '\n', l.input->len))) {
        char *line = g_strndup(l.input->str, (gsize)(end - l.input->str));
        g_string_erase(l.input, 0, end - l.input->str + 1);
        const size_t length = strlen(line);
        if (length && line[length - 1] == '\r') line[length - 1] = 0;
        command(line);
        g_free(line);
    }
    return G_SOURCE_CONTINUE;
}

static gboolean stopped(gpointer unused) {
    finish();
    return G_SOURCE_REMOVE;
}

int main(int argc, char **argv) {
    signal(SIGPIPE, SIG_IGN);
    g_set_prgname("bunker-window");
    view_init_renderer();
    gtk_init(&argc, &argv);
    for (int i = 1; i < argc; ++i) {
        char **option = !strcmp(argv[i], "--data") ? &l.data : !strcmp(argv[i], "--state") ? &l.state :
                        !strcmp(argv[i], "--socket") ? &l.socket : !strcmp(argv[i], "--home") ? &l.home : NULL;
        if (option && i + 1 < argc) *option = argv[++i];
        else if (!strcmp(argv[i], "--game-only")) l.game_only = TRUE;
        else if (!strcmp(argv[i], "--native-setup")) l.native = TRUE;
        else if (!l.root) l.root = argv[i];
        else if (!l.url) l.url = argv[i];
        else return 2;
    }
    if (!l.root || !l.url) return 2;
    if (!l.data) l.data = g_build_filename(l.root, "data", NULL);
    if (!l.state) l.state = g_build_filename(l.data, "bunker-view.json", NULL);
    if (!l.home) l.home = g_strdup(g_getenv("REINCOMP_LAUNCHER_URL") && *g_getenv("REINCOMP_LAUNCHER_URL") ? g_getenv("REINCOMP_LAUNCHER_URL") : l.url);
    g_mkdir_with_parents(l.data, 0700);

    l.window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    GtkWindow *window = GTK_WINDOW(l.window);
    gtk_window_set_title(window, "Nier Reincarnation");
    l.width = 960; l.height = 520;
    read_size();
    GdkRectangle work = {0, 0, l.width, l.height};
    GdkMonitor *monitor = gdk_display_get_primary_monitor(gdk_display_get_default());
    if (!monitor) monitor = gdk_display_get_monitor(gdk_display_get_default(), 0);
    if (monitor) gdk_monitor_get_workarea(monitor, &work);
    gtk_window_set_default_size(window, MIN(l.width, work.width), MIN(l.height, work.height));
    gtk_window_set_position(window, GTK_WIN_POS_CENTER);
    if (l.maximized) gtk_window_maximize(window);
    l.box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_container_add(GTK_CONTAINER(l.window), l.box);
    gtk_widget_show(l.box);
    g_signal_connect(l.window, "delete-event", G_CALLBACK(window_closed), NULL);
    g_signal_connect(l.window, "configure-event", G_CALLBACK(resized), NULL);
    g_signal_connect(l.window, "key-press-event", G_CALLBACK(window_key), NULL);
    g_signal_connect(l.window, "key-release-event", G_CALLBACK(window_key), NULL);
    gtk_widget_realize(l.window);
    // The launcher waits for this line before it goes on.
    GdkWindow *native = gtk_widget_get_window(l.window);
    say("window\t%lu", GDK_IS_X11_WINDOW(native) ? (unsigned long)GDK_WINDOW_XID(native) : 1ul);

    if (!game_start(l.data, l.state, l.home, l.socket, game_attached)) l.socket = NULL;
    if (!l.game_only) {
        if (l.native) show_native_setup();
        else {
            char *folder = g_build_filename(l.data, "setup-webview", NULL);
            l.page = view_new_page(profile_open(folder), page_event, NULL, NULL);
            g_free(folder);
            l.page->external = TRUE;
            gtk_box_pack_start(GTK_BOX(l.box), l.page->widget, TRUE, TRUE, 0);
            view_navigate(l.page, l.url);
            view_show(l.page, TRUE);
        }
        gtk_widget_show(l.window);
    }
    l.input = g_string_new(NULL);
    g_unix_fd_add(STDIN_FILENO, G_IO_IN | G_IO_HUP | G_IO_ERR, input_ready, NULL);
    g_unix_signal_add(SIGTERM, stopped, NULL);
    g_unix_signal_add(SIGINT, stopped, NULL);
    gtk_main();
    return 0;
}
