// Run on a private X server. Exercise the same GTK and X11 code the helper
// uses, including unloading the pointer when the setting is cleared.
#include "../game.c"
#include <X11/extensions/Xfixes.h>
#include <assert.h>

int main(int argc, char **argv) {
    gtk_init(&argc, &argv);
    char *dir = g_dir_make_tmp("cursor-test-XXXXXX", NULL);
    assert(dir && game_start(dir, "", "", NULL, NULL));
    char *pods = g_build_filename(dir, "pods", NULL);
    char *path = g_build_filename(pods, "controller.conf", NULL);
    assert(!g_mkdir_with_parents(pods, 0700));
    FILE *file = fopen(path, "wb");
    assert(file);
    fputs("ring_fade=hidden\npointer=custom,48,12,24,", file);
    for (int i=0; i<POINTER_SIDE*POINTER_SIDE; ++i) fputs("ff800080", file);
    assert(!fclose(file));
    g.window = XCreateSimpleWindow(g.x, g.root, 10, 10, 300, 300, 0, 0, 0);
    XMapRaised(g.x, g.window);
    XWarpPointer(g.x, None, g.window, 0, 0, 0, 0, 50, 50);
    XFixesCursorImage *before = XFixesGetCursorImage(g.x);
    game_line("cursor 1 local hidden");
    assert(g.cursor && g.hide_ring);
    XFixesCursorImage *image = XFixesGetCursorImage(g.x);
    int factor = gdk_window_get_scale_factor(gdk_get_default_root_window());
    assert(image->width == 48*factor && image->height == 48*factor);
    assert(image->xhot == 6*factor && image->yhot == 12*factor);
    unsigned long center = image->pixels[(image->width * image->height + image->width)/2];
    assert((center & 0xffffffffUL) == 0x80804000UL);
    game_line("cursor 2 remote auto");
    assert(!g.cursor && !g.hide_ring);
    XFixesCursorImage *after = XFixesGetCursorImage(g.x);
    assert(after->cursor_serial == before->cursor_serial);
    XFree(before);
    XFree(image);
    XFree(after);
    XDestroyWindow(g.x, g.window);
    unlink(path);
    rmdir(pods);
    rmdir(dir);
    g_free(path);
    g_free(pods);
    g_free(dir);
    puts("X11 cursor pixels, hotspot and system restore passed");
}
